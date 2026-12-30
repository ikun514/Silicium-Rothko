# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the host fixture with e.g. python test_window.py clang or zig cc."""
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    with tempfile.TemporaryDirectory() as root:
        top = Path(root)
        for name in ("Library/DxeServicesTableLib.h", "Protocol/Cpu.h"):
            path = top / name
            path.parent.mkdir()
            path.touch()
        out = top / "window.exe"
        compiler = sys.argv[1:] or ["cc"]
        subprocess.run([*compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-I", top, Path(__file__).with_name("WindowHarness.c"), "-o", out],
                       check=True)
        subprocess.run([out], check=True)


if __name__ == "__main__":
    main()
