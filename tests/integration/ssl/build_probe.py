#!/usr/bin/env python3
"""Build the standalone interop probe against an installed NexusForce prefix."""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
DEFAULT_PREFIX = ROOT / ".tmp/nf-interop-prefix"
DEFAULT_VCPKG = ROOT / "cmake-build-release-clang-x64/vcpkg_installed/x64-linux"
DEFAULT_BUILD = ROOT / ".tmp/ssl-interop-cmake"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", default=str(DEFAULT_PREFIX),
                        help="NexusForce install prefix (find_package(NexusForce))")
    parser.add_argument("--vcpkg-root", default=str(DEFAULT_VCPKG),
                        help="vcpkg x64-linux tree providing find_package dependencies")
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD))
    parser.add_argument("--clean", action="store_true")
    parser.add_argument("--target", default="interop_probe")
    args = parser.parse_args()

    prefix = Path(args.prefix).resolve()
    vcpkg_root = Path(args.vcpkg_root).resolve()
    build_dir = Path(args.build_dir).resolve()
    source_dir = Path(__file__).resolve().parent
    if not (prefix / "lib/cmake/NexusForce/NexusForceConfig.cmake").is_file():
        print(f"error: NexusForce install prefix not found at {prefix}", file=sys.stderr)
        print("       create it with: cmake --install <build-dir> --prefix .tmp/nf-interop-prefix", file=sys.stderr)
        return 1
    if not vcpkg_root.is_dir():
        print(f"error: vcpkg dependency root not found at {vcpkg_root}", file=sys.stderr)
        return 1
    if args.clean and build_dir.exists():
        shutil.rmtree(build_dir)
    cmake = shutil.which("cmake")
    if not cmake:
        print("error: cmake was not found on PATH", file=sys.stderr)
        return 1
    configure = [
        cmake, "-S", str(source_dir), "-B", str(build_dir),
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_PREFIX_PATH={prefix};{vcpkg_root}",
    ]
    print("+", " ".join(configure), flush=True)
    if subprocess.run(configure).returncode != 0:
        return 1
    build = [cmake, "--build", str(build_dir), "--target", args.target, "--parallel", "4"]
    print("+", " ".join(build), flush=True)
    if subprocess.run(build).returncode != 0:
        return 1
    executable = build_dir / "bin" / args.target
    print(f"probe: {executable}")
    return 0 if executable.is_file() else 1


if __name__ == "__main__":
    sys.exit(main())
