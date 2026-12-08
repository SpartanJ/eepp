#!/usr/bin/env python3
"""Exercise the Linux MTP provider with private runtime libraries and no USB access.

Run after building the release unit tests:
  python3 projects/scripts/tests/test_eefm_mtp_linux.py bin/unit_tests/eepp-unit_tests
"""

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile


def main():
    if sys.platform != "linux":
        raise SystemExit("The MTP runtime fixture requires Linux")
    root = Path(__file__).resolve().parents[3]
    binary = Path(sys.argv[1] if len(sys.argv) > 1 else root / "bin/unit_tests/eepp-unit_tests")
    source = Path(__file__).with_name("fixtures") / "eefm_mtp.cpp"
    with tempfile.TemporaryDirectory(prefix="eepp-mtp-test-") as folder:
        library = Path(folder) / "libmtp.so.9"
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        subprocess.run(
            [*compiler, "-std=c++20", "-fPIC", "-shared", "-pthread", "-I", root / "include",
             "-I", root / "src/modules/vfs/src", source, "-o", library],
            check=True,
        )
        library.with_name("libudev.so.1").symlink_to(library.name)
        env = dict(os.environ, EEPP_TEST_MTP_RUNTIME="1")
        existing = env.get("LD_LIBRARY_PATH")
        env["LD_LIBRARY_PATH"] = f"{folder}:{existing}" if existing else folder
        subprocess.run([binary.resolve(), "--filter=VFSMTP.*"], env=env, check=True, timeout=35)


if __name__ == "__main__":
    main()
