"""Restore and save ccache archives on the runner."""

from contextlib import closing, contextmanager
import base64
import hashlib
import json
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
import sys
import tarfile
import tempfile
import time

sys.path.insert(0, str(Path(os.environ["RUNNER_TEMP"]) / "eepp-r2-sdk"))

import botocore.session
from botocore.config import Config
from botocore.exceptions import BotoCoreError, ClientError


# R2's single PUT limit leaves room for tar headers above ccache's decimal 5 GB.
MAX_BYTES = 5 * 1024**3 - 5 * 1024**2
METRICS_DIR = Path(__file__).resolve().parents[3] / ".ci-metrics"


@contextmanager
def measure(label):
    start = time.monotonic()
    result = "failed"
    try:
        yield
        result = "success"
    finally:
        METRICS_DIR.mkdir(exist_ok=True)
        with (METRICS_DIR / "timings.tsv").open("a", encoding="utf-8") as output:
            output.write(f"{label}\t{time.monotonic() - start:.2f}\t{result}\n")


def report_size(label, size):
    print(f"{label}: {size:,} bytes")
    METRICS_DIR.mkdir(exist_ok=True)
    with (METRICS_DIR / "sizes.tsv").open("a", encoding="utf-8") as output:
        output.write(f"{label}\t{size}\n")


def cache_entry(name):
    parts = name.split("/")
    if re.fullmatch(r"[0-9a-f]", parts[0]) and all(
        re.fullmatch(r"[a-zA-Z0-9_.-]+", part)
        and not part.endswith(".")
        and not PureWindowsPath(part).is_reserved()
        for part in parts
    ):
        return parts
    return None


def pack(cache, path):
    with tarfile.open(path, "w", dereference=True) as archive:
        for root, directories, files in os.walk(cache):
            root = Path(root)
            directories[:] = [
                name for name in directories
                if cache_entry((root / name).relative_to(cache).as_posix())
                and not (root / name).is_symlink()
                and not (root / name).is_junction()
            ]
            for name in files:
                file = root / name
                relative = file.relative_to(cache).as_posix()
                if cache_entry(relative) and not file.is_symlink() and file.is_file():
                    archive.add(file, arcname=relative, recursive=False)


def unpack(path, staging):
    with tarfile.open(path, "r:") as archive:
        for member in archive:
            parts = cache_entry(member.name)
            if parts is None or not member.isfile() or not 0 <= member.size <= MAX_BYTES:
                raise ValueError("invalid cache member")
            file = staging.joinpath(*parts)
            file.parent.mkdir(parents=True, exist_ok=True)
            with archive.extractfile(member) as source, file.open("xb") as output:
                shutil.copyfileobj(source, output)
            os.utime(file, (member.mtime, member.mtime))


def restore(client, location, cache):
    try:
        response = client.get_object(**location)
    except ClientError as error:
        if error.response["Error"]["Code"] not in {"NoSuchKey", "NotFound", "404"}:
            raise
        print("R2 ccache archive miss")
        return "missing", 0

    cache.parent.mkdir(parents=True, exist_ok=True)
    with closing(response["Body"]) as body, tempfile.TemporaryDirectory(dir=cache.parent) as temporary:
        if not 0 < response["ContentLength"] <= MAX_BYTES:
            raise ValueError("invalid cache size")
        generation = int(response["Metadata"].get("generation", "0"))
        archive = Path(temporary) / "snapshot.tar"
        digest = hashlib.sha256()
        deadline = time.monotonic() + 600
        with measure("R2 archive download"), archive.open("wb") as output:
            for chunk in body.iter_chunks(chunk_size=1024**2):
                if output.tell() + len(chunk) > MAX_BYTES or time.monotonic() > deadline:
                    raise ValueError("cache download exceeded its limit")
                output.write(chunk)
                digest.update(chunk)
        report_size("R2 archive downloaded", archive.stat().st_size)
        if digest.hexdigest() != response["Metadata"].get("sha256"):
            raise ValueError("invalid cache checksum")
        unpacked = Path(temporary) / "unpacked"
        unpacked.mkdir()
        with measure("R2 archive extraction"):
            unpack(archive, unpacked)
        if cache.exists():
            cache.rmdir()
        unpacked.replace(cache)
    print("Restored ccache archive from R2")
    return response["ETag"], generation


def save(client, location, cache):
    etag = os.environ["EEPP_R2_CCACHE_ETAG"]
    generation = int(os.environ["GITHUB_RUN_ID"]) * 10000 + int(os.environ["GITHUB_RUN_ATTEMPT"])
    if int(os.environ["EEPP_R2_CCACHE_GENERATION"]) >= generation:
        print("R2 already has this or a newer ccache archive")
        return
    condition = {"IfNoneMatch": "*"} if etag == "missing" else {"IfMatch": etag}
    with tempfile.TemporaryDirectory() as temporary:
        archive = Path(temporary) / "snapshot.tar"
        with measure("R2 archive packing"):
            pack(cache, archive)
        if not 0 < archive.stat().st_size <= MAX_BYTES:
            raise ValueError("invalid cache size")
        report_size("R2 archive packed", archive.stat().st_size)
        with measure("R2 archive checksums"), archive.open("rb") as body:
            sha256 = hashlib.file_digest(body, "sha256").hexdigest()
            body.seek(0)
            md5 = base64.b64encode(hashlib.file_digest(body, "md5").digest()).decode("ascii")
        with archive.open("rb") as body:
            try:
                with measure("R2 archive upload"):
                    client.put_object(
                        **location, **condition, Body=body, ContentMD5=md5,
                        Metadata={"sha256": sha256, "generation": str(generation)},
                    )
            except ClientError as error:
                if error.response["ResponseMetadata"]["HTTPStatusCode"] != 412:
                    raise
                print("Another build updated the R2 ccache archive")
                return
    print("Saved ccache archive to R2")


def main():
    bucket, endpoint, access_key, secret_key = json.loads(os.environ["R2_CACHE_CONFIG"])
    variant = os.environ["EEPP_CCACHE_VARIANT"]
    if not (bucket and access_key and secret_key
            and re.fullmatch(r"https://[0-9a-f]{32}(\.(eu|fedramp))?\.r2\.cloudflarestorage\.com/?", endpoint)
            and re.fullmatch(r"[a-zA-Z0-9_.+-]+", variant)):
        raise ValueError("missing or invalid R2 configuration")
    branch = "release" if os.environ["GITHUB_REF"].startswith("refs/tags/") else "develop"
    namespace = os.environ.get("EEPP_CCACHE_BENCHMARK", "")
    prefix = "eepp/v1"
    if namespace:
        if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,47}", namespace):
            raise ValueError("invalid benchmark namespace")
        prefix += f"/benchmarks/{namespace}"
    location = {"Bucket": bucket, "Key": f"{prefix}/archives/ccache-v2/{branch}/{variant}.tar"}
    client = botocore.session.get_session().create_client(
        "s3", endpoint_url=endpoint, region_name="auto", aws_access_key_id=access_key,
        aws_secret_access_key=secret_key, config=Config(
            connect_timeout=5, read_timeout=30, retries={"total_max_attempts": 1},
            s3={"addressing_style": "path"}, request_checksum_calculation="when_required",
            response_checksum_validation="when_required",
        ),
    )
    cache = Path(os.environ["CCACHE_DIR"])
    if sys.argv[1] == "restore":
        etag, generation = restore(client, location, cache)
        hit = etag != "missing"
        with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as output:
            output.write(f"EEPP_R2_CCACHE_ETAG={etag}\nEEPP_R2_CCACHE_GENERATION={generation}\n")
            output.write(f"EEPP_R2_CCACHE_RESTORE={'hit' if hit else 'miss'}\n")
        # On a miss the workflow seeds the archive from the GitHub compiler cache.
        if "GITHUB_OUTPUT" in os.environ:
            with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
                output.write(f"hit={'true' if hit else 'false'}\n")
    else:
        save(client, location, cache)


if __name__ == "__main__":
    try:
        main()
    except (BotoCoreError, ClientError, OSError, ValueError, tarfile.TarError) as error:
        detail = error.response["ResponseMetadata"]["HTTPStatusCode"] if isinstance(error, ClientError) else type(error).__name__
        sys.exit(f"R2 ccache {sys.argv[1]} failed ({detail})")
