#!/usr/bin/env python3
"""Experimental FTLC native-code build of eepp (Linux x86-64; Python 3.9+)."""
import argparse
import collections
import concurrent.futures
import datetime
import hashlib
import fnmatch
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request

GITHUB = "https://api.github.com"
PREMAKE_URL = "https://cdn.ensoft.dev/eepp-assets/premake-5.0.0-beta6-linux.tar.gz"
SDL_URL = "https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.4.22.tar.gz"
GL_URL = "https://github.com/NVIDIA/libglvnd/archive/refs/tags/v1.7.0.tar.gz"


def request(url):
    return urllib.request.urlopen(urllib.request.Request(url, headers={
        "User-Agent": "eepp-ftlc-build", "Accept": "application/vnd.github+json"
    }), timeout=90)


def download(url, path, digest=None):
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_file() and (digest is None or sha(path) == digest):
        return path
    tmp = path.with_suffix(path.suffix + ".part")
    try:
        subprocess.run(["curl", "--fail", "--location", "--retry", "2", "--connect-timeout",
                        "20", "--max-time", "300", "--silent", "--show-error", "--output",
                        str(tmp), url], check=True)
        if digest and sha(tmp) != digest:
            raise RuntimeError(f"Checksum mismatch: {url}")
        tmp.replace(path)
    finally:
        tmp.unlink(missing_ok=True)
    return path


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def get_ftlc(args, cache):
    if args.ftlc:
        return args.ftlc.resolve()
    version = args.version
    endpoint = "latest" if version == "latest" else f"tags/{version}"
    with request(f"{GITHUB}/repos/rysana-os/ftlc/releases/{endpoint}") as r:
        release = json.load(r)
    tag = release["tag_name"]
    assets = {a["name"]: a for a in release["assets"]}
    asset = assets["ftlc-x64-linux"]
    digest = (asset.get("digest") or "").removeprefix("sha256:")
    if not re.fullmatch(r"[0-9a-f]{64}", digest):
        with request(assets["checksums.txt"]["browser_download_url"]) as r:
            checksums = r.read().decode()
        matches = [line.split()[0] for line in checksums.splitlines()
                   if line.split() and line.split()[-1].lstrip("*") == asset["name"]]
        if len(matches) != 1 or not re.fullmatch(r"[0-9a-f]{64}", matches[0]):
            raise RuntimeError("Could not verify the FTLC binary against release checksums.")
        digest = matches[0]
    path = download(asset["browser_download_url"], cache / "ftlc" / tag / asset["name"], digest)
    path.chmod(0o755)
    print(f"FTLC release {tag}, SHA256 {digest}", flush=True)
    return path


def extract_files(archive, target, select):
    # Copy only selected regular files; never extract paths or symlinks from an archive.
    with tarfile.open(archive, "r:*") as tar:
        for member in tar:
            if not member.isfile():
                continue
            relative = select(member.name)
            if relative is None:
                continue
            relative = Path(relative)
            if relative.is_absolute() or ".." in relative.parts:
                raise RuntimeError(f"Unsafe archive member: {member.name}")
            dest = target / relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            with tar.extractfile(member) as f, dest.open("wb") as out:
                shutil.copyfileobj(f, out)


def get_premake(args, cache):
    if args.premake:
        return args.premake.resolve()
    if shutil.which("premake5"):
        return Path(shutil.which("premake5"))
    dest = cache / "premake" / "premake5"
    if not dest.is_file():
        tar = download(PREMAKE_URL, dest.parent / "premake.tar.gz")
        extract_files(tar, dest.parent, lambda n: "premake5" if Path(n).name == "premake5" else None)
        if not dest.is_file():
            raise RuntimeError("Premake binary missing from archive.")
        dest.chmod(0o755)
    return dest


def header_archive(url, name, cache, folders):
    root = cache / "headers" / name
    marker = root / ".complete"
    if not marker.is_file():
        tar = download(url, root / "source.tar.gz")
        def select(n):
            parts = Path(n).parts
            if len(parts) > 3 and parts[1] == "include" and parts[2] in folders:
                return Path(*parts[2:])
            return None
        extract_files(tar, root, select)
        marker.touch()
    return root


def prepare_headers(args, cache, run):
    stage = run / "system-headers"
    stage.mkdir()
    folders = ("SDL3", "GL", "KHR", "EGL", "GLES", "GLES2", "GLES3", "X11")
    roots = [p.resolve() for p in args.include] + [Path("/usr/include"), Path("/usr/local/include")]
    for folder in folders:
        for root in roots:
            if (root / folder).is_dir():
                (stage / folder).symlink_to(root / folder, target_is_directory=True)
                break
    if not (stage / "SDL3" / "SDL.h").exists():
        sdl = header_archive(SDL_URL, "sdl3-3.4.22", cache, ("SDL3",))
        if not (stage / "SDL3").exists():
            (stage / "SDL3").symlink_to(sdl / "SDL3", target_is_directory=True)
        roots.append(sdl)
    if not (stage / "GL" / "gl.h").exists() or not (stage / "KHR").exists():
        gl = header_archive(GL_URL, "libglvnd-1.7.0", cache, folders[1:])
        roots.append(gl)
    # Avoid exposing the entire host libc/libstdc++ include tree to FTLC.
    return [stage] + [p for p in roots if p not in (Path("/usr/include"), Path("/usr/local/include"))]


def run_logged(cmd, cwd, log, env, timeout=None):
    start = time.monotonic()
    with log.open("w") as f:
        try:
            rc = subprocess.run([str(x) for x in cmd], cwd=cwd, env=env,
                                stdout=f, stderr=subprocess.STDOUT, timeout=timeout).returncode
        except subprocess.TimeoutExpired:
            f.write("\nTimed out.\n")
            rc = 124
    return rc, round(time.monotonic() - start, 4)


def manifest(repo, root, premake, args, env):
    view = root / "source-view"
    view.mkdir()
    # Isolate generated build files. Source directories remain live links to the user's checkout.
    for name in ("premake5.lua", "premake", "src", "include", "projects", "docs"):
        source = repo / name
        if source.exists():
            (view / name).symlink_to(source, target_is_directory=source.is_dir())
    rc, _ = run_logged([premake, "--with-static-eepp", "--with-backend=SDL3",
                        *args.premake_arg, "gmake"], view, root / "premake.log", env)
    if rc:
        raise RuntimeError(f"Premake failed: {root/'premake.log'}. "
                           "Ensure eepp submodules are initialized (git submodule update --init --recursive).")
    build = view / "make/linux"
    text = subprocess.run(["make", "-n", "-B", "verbose=1", "config=release_x86_64",
                           "CC=gcc", "CXX=g++", "eepp-static"], cwd=build, env=env,
                          capture_output=True, text=True)
    (root / "premake-dry-run.log").write_text(text.stdout + "\n" + text.stderr)
    rows = []
    group = None
    for line in text.stdout.splitlines():
        match = re.match(r'echo "==== Building (\S+)', line)
        if match:
            group = match.group(1)
        if re.match(r"^(gcc|g\+\+)\s", line) and " -c " in line:
            argv = shlex.split(line)
            file = (build / argv[argv.index("-c") + 1]).resolve()
            if group is None or not file.is_file() or not file.is_relative_to(repo):
                raise RuntimeError(f"Unexpected or missing source in Premake recipe: {line}")
            rows.append(dict(group=group, file=str(file.relative_to(repo)), arguments=argv))
    counts = collections.Counter(row["group"] for row in rows)
    target = re.search(r"^eepp-static:\s*(.*?)$", (build/"Makefile").read_text(), re.M)
    # Dry-run archive recipes can fail at a missing archive; verify every expected compile rule.
    if not target or set(counts) != {"eepp-static", *target.group(1).split()}:
        raise RuntimeError(f"Incomplete Premake target graph: {counts}; see premake-dry-run.log")
    for g, count in counts.items():
        makefile = (build / (g+".make")).read_text()
        rules = set(re.findall(r"^\$\(OBJDIR\)/.*?\.o: (.*?)$", makefile, re.M))
        if len(rules) != count:
            raise RuntimeError(f"Incomplete compile recipes for {g}: {count}/{len(rules)}")
    if not rows or len({row["file"] for row in rows}) != len(rows):
        raise RuntimeError("Duplicate source paths in manifest; inspect generated graph.")
    (root / "manifest.json").write_text(json.dumps(rows, indent=2)+"\n")
    print(f"Premake graph: {len(rows)} sources in {len(counts)} targets", flush=True)
    return rows, build


def flags(row, build, extra, args):
    old = iter(row["arguments"][1:])
    out = []
    skipped = {"-MD", "-MMD", "-MP", "-m64", "-Wall", "-fPIC", "-fvisibility=hidden"}
    while True:
        v = next(old, None)
        if v is None:
            break
        if v in ("-o", "-MF", "-MT", "-MQ", "-c"):
            next(old)
        elif v in skipped or re.fullmatch(r"-O(?:[0-3sgz]|fast)", v):
            continue
        elif v in ("-I", "-isystem", "-iquote"):
            path = (build / next(old)).resolve()
            if str(path) not in ("/usr/include", "/usr/local/include"):
                out += [v, str(path)]
        elif v.startswith("-I"):
            path = (build / v[2:]).resolve()
            if str(path) not in ("/usr/include", "/usr/local/include"):
                out.append("-I"+str(path))
        else:
            out.append(v)
    return out + ["-I"+str(p) for p in extra] + [f"-O{args.opt}", f"-march={args.march}", "-w"]


def facts_summary(file):
    if not file.is_file():
        return 0, 0
    fs = [f for f in json.loads(file.read_text())["functions"]
          if not f.get("runtime") and not f["name"].startswith("__ftl") and f.get("code_bytes", 0)>0]
    return len(fs), sum(f["code_bytes"] for f in fs)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--repo", type=Path, default=Path.cwd(), help="eepp checkout (including local changes)")
    p.add_argument("--version", default="latest", help="FTLC release tag, e.g. 0.4.24 (default latest)")
    p.add_argument("--ftlc", type=Path, help="Use an existing FTLC executable")
    p.add_argument("--premake", type=Path, help="Use an existing Premake5 executable")
    p.add_argument("--out", type=Path, default=Path(os.environ.get("XDG_CACHE_HOME", Path.home()/".cache"))/"eepp-ftlc")
    p.add_argument("--include", type=Path, action="append", default=[], help="Additional include root (repeatable)")
    p.add_argument("--premake-arg", action="append", default=[], help="Extra Premake option; use --premake-arg=--foo")
    p.add_argument("--mode", choices=("all", "full", "groups", "units"), default="all")
    p.add_argument("--target", action="append", default=[], help="Restrict to a Premake target (repeatable; does not add dependencies)")
    p.add_argument("--exclude", action="append", default=[], help="Exclude a repository-relative source glob (repeatable)")
    p.add_argument("--opt", type=int, choices=(0,2,3), default=3)
    p.add_argument("--march", default="haswell")
    p.add_argument("--jobs", "-j", type=int, default=len(os.sched_getaffinity(0)) if hasattr(os,"sched_getaffinity") else os.cpu_count() or 1)
    p.add_argument("--timeout", type=int, default=300, help="Maximum seconds per native compilation")
    p.add_argument("--cache", action="store_true", help="Enable FTLC compiler-result caching (default disabled)")
    p.add_argument("--entry", type=Path, help="Optional application source to attempt a real executable link after packaging")
    args = p.parse_args()
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        p.error("This experimental build targets Linux x86-64 only.")
    if args.jobs < 1 or args.timeout < 1:
        p.error("jobs and timeout must be positive")
    if args.entry and args.mode not in ("all","full"):
        p.error("--entry requires --mode full or all")
    repo = args.repo.resolve()
    if not (repo/"premake5.lua").is_file():
        p.error("--repo must be the eepp source root")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    run = out / ("run-" + datetime.datetime.now().strftime("%Y%m%d-%H%M%S-%f"))
    run.mkdir()
    cache = out / "downloads"
    ftlc = get_ftlc(args, cache)
    versions = subprocess.check_output([ftlc, "--version"], text=True).strip()
    print(versions, flush=True)
    premake = get_premake(args, cache)
    extra = prepare_headers(args, cache, run)
    env = dict(os.environ, NO_COLOR="1", LC_ALL="C", FTLC_CACHE_DIR=str(out/"compiler-cache"))
    if not args.cache:
        env["FTLC_NOCACHE"] = "1"
        env.pop("FTLC_CACHE", None)
    else:
        env.pop("FTLC_NOCACHE", None)
        env["FTLC_CACHE"] = "1"
    all_rows, build = manifest(repo, run, premake, args, env)
    known_groups = {row["group"] for row in all_rows}
    unknown = set(args.target) - known_groups
    if unknown:
        raise RuntimeError(f"Unknown Premake target(s): {sorted(unknown)}")
    rows = [row for row in all_rows if (not args.target or row["group"] in args.target)
            and not any(fnmatch.fnmatchcase(row["file"], pattern) for pattern in args.exclude)]
    if not rows:
        raise RuntimeError("No sources match the requested selection.")
    omitted = sorted({row["file"] for row in all_rows} - {row["file"] for row in rows})
    if omitted:
        (run/"manifest-all.json").write_text(json.dumps(all_rows, indent=2)+"\n")
        print(f"Selected {len(rows)}/{len(all_rows)} sources; {len(omitted)} omitted explicitly.", flush=True)
    for row in rows:
        row["ftlc_flags"] = flags(row, build, extra, args)
    (run/"manifest.json").write_text(json.dumps(rows, indent=2)+"\n")
    for name in ("packages","native","logs"):
        (run/name).mkdir()
    summaries = {"compiler":versions, "compiler_sha256":sha(ftlc),
                 "repo":str(repo), "optimization":args.opt, "jobs":args.jobs,
                 "mode":args.mode, "cache":args.cache, "tu_count":len(rows),
                 "full_manifest_count":len(all_rows), "excluded_sources":omitted, "stages":{}}
    try:
        summaries["git_commit"] = subprocess.check_output(["git","-C",str(repo),"rev-parse","HEAD"], text=True).strip()
        summaries["git_status"] = subprocess.check_output(["git","-C",str(repo),"status","--short"],text=True)
    except (OSError, subprocess.CalledProcessError):
        pass

    def native(label, inputs, per_tu_flags=(), jobs=None, entry=None):
        log = run/"logs"/(label+".log")
        fact = run/"native"/(label+".json")
        asm = run/"native"/(label+".s")
        command = [ftlc,*per_tu_flags,f"-O{args.opt}",f"-march={args.march}","-j",str(jobs or args.jobs)]
        if not args.cache:
            command += ["--cache=off"]
        if entry:
            command += ["-I"+str(repo/"include"), *["-I"+str(x) for x in extra],
                        *inputs,entry,"-o",str(run/"native"/label)]
        else:
            command += ["-S","--facts="+str(fact),*inputs,"-o",str(asm)]
        (run/"logs"/(label+".cmd")).write_text(shlex.join(map(str,command))+"\n")
        rc, seconds = run_logged(command,build,log,env,args.timeout)
        if rc == 0 and not entry and (not fact.is_file() or not asm.is_file()):
            with log.open("a") as f:
                f.write("\nNative output or facts missing despite successful exit.\n")
            rc = 125
        n,b = facts_summary(fact) if not rc else (0,0)
        return dict(label=label,rc=rc,seconds=seconds,functions=n,code_bytes=b,inputs=len(inputs),log=str(log.relative_to(run)))

    def pack(i):
        r=rows[i]; dest=run/"packages"/f"{i:04d}.o"
        command=[ftlc,*r["ftlc_flags"],"-j","1","-c",str(repo/r["file"]),"-o",str(dest)]
        if not args.cache:
            command += ["--cache=off"]
        (run/"logs"/f"pack-{i:04d}.cmd").write_text(shlex.join(map(str,command))+"\n")
        rc,secs=run_logged(command,build,run/"logs"/f"pack-{i:04d}.log",env,args.timeout)
        if rc == 0 and not dest.is_file():
            rc = 125
        return i,rc,secs
    def pool(fn, label):
        start=time.monotonic(); results=[]
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as executor:
            futures=[executor.submit(fn,i) for i in range(len(rows))]
            for n,f in enumerate(concurrent.futures.as_completed(futures),1):
                results.append(f.result())
                if n%100==0 or n==len(rows):
                    print(f"{label}: {n}/{len(rows)}",flush=True)
        return results, round(time.monotonic()-start,4)

    if args.mode in ("all","full","groups"):
        # Package each TU with its own Premake flags so mixed C/C++ and target flags survive.
        packed, elapsed=pool(pack,"Packaged (not native code)")
        failed=[i for i,rc,_ in packed if rc]
        summaries["stages"]["packaging"]={"seconds":elapsed,"passed":len(rows)-len(failed),"failed":failed}
        paths=[str(run/"packages"/f"{i:04d}.o") for i in range(len(rows))]
        if args.mode in ("all","full"):
            if not failed:
                result=native("full",paths)
                summaries["stages"]["full"]=result
                print(f"Full native build: rc={result['rc']}, {result['functions']} native functions, {result['seconds']}s",flush=True)
                if args.entry:
                    summaries["stages"]["executable"]=native("executable",paths,entry=str(args.entry.resolve()))
            else:
                available=[path for i,path in enumerate(paths) if i not in failed]
                result=native("full-partial",available) if available else {"rc":1,"skipped":"no packages"}
                summaries["stages"]["full"]={"rc":1,"omitted":[rows[i]["file"] for i in failed],
                                               "partial_native":result}
                print(f"Full build blocked by {len(failed)} packaging errors; "
                      f"combined native attempt on {len(available)} compatible inputs: rc={result['rc']}",
                      flush=True)
                if args.entry:
                    summaries["stages"]["executable"]={"rc":1,"skipped":"incomplete input set"}
        if args.mode in ("all","groups"):
            grouped=collections.defaultdict(list)
            for i,row in enumerate(rows):
                grouped[row["group"]].append(i)
            results=[]
            for group,indices in grouped.items():
                missing=[i for i in indices if i in failed]
                if missing:
                    compatible=[paths[i] for i in indices if i not in failed]
                    attempt=native(group+"-partial",compatible) if compatible else {"rc":1,"skipped":"no packages"}
                    result=dict(label=group,rc=1,inputs=len(indices),
                                omitted=[rows[i]["file"] for i in missing],partial_native=attempt)
                else:
                    result=native(group,[paths[i] for i in indices])
                results.append(result)
                print(f"{group}: {len(indices)} inputs, rc={result['rc']}",flush=True)
            summaries["stages"]["groups"]=results
    if args.mode in ("all","units"):
        def unit(i):
            row=rows[i]
            result=native(f"unit-{i:04d}",[str(repo/row["file"])],row["ftlc_flags"],jobs=1)
            result.update(index=i,file=row["file"],group=row["group"])
            # Facts remain as proof; delete bulky per-TU assembly listing.
            (run/"native"/f"unit-{i:04d}.s").unlink(missing_ok=True)
            return result
        results,elapsed=pool(unit,"Native translation units")
        counts=dict(total=len(results),pass_count=sum(r["rc"]==0 for r in results),
                    native_count=sum(r["rc"]==0 and r["functions"]>0 for r in results),seconds=elapsed)
        summaries["stages"]["units"]=counts
        (run/"units.json").write_text(json.dumps(sorted(results,key=lambda r:r["index"]),indent=2)+"\n")
        print(f"Native compilation: {counts}",flush=True)
    (run/"summary.json").write_text(json.dumps(summaries,indent=2)+"\n")
    print(f"Results: {run/'summary.json'}",flush=True)
    stages=summaries["stages"]
    failure=("full" in stages and stages["full"]["rc"]!=0 or
             "executable" in stages and stages["executable"]["rc"]!=0 or
             "groups" in stages and any(r["rc"] for r in stages["groups"]) or
             "units" in stages and stages["units"]["pass_count"]!=len(rows))
    return int(failure)

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (RuntimeError, OSError, ValueError, KeyError, subprocess.CalledProcessError) as e:
        print(f"Error: {e}", file=sys.stderr)
        sys.exit(2)
