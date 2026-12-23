#!/usr/bin/env python3
"""Configure, build and test Viewport inside the MSVC x64 developer environment.

Examples:
    python scripts/build.py                 # debug: configure, build, run tests
    python scripts/build.py release         # release build
    python scripts/build.py debug --fresh   # reconfigure from scratch
    python scripts/build.py --no-tests      # skip running the unit tests

Requires VCPKG_ROOT to point at a vcpkg checkout.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from collections.abc import Sequence
from pathlib import Path

from msvc_env import MsvcEnvironmentError, msvc_environment

PROJECT_ROOT = Path(__file__).resolve().parent.parent
PRESETS = ("debug", "release")


class BuildError(RuntimeError):
    """Raised when a build prerequisite is missing or a build step fails."""


def _require_tool(name: str) -> str:
    # Resolve against the caller's PATH, before vcvars prepends Visual Studio's bundled CMake.
    path = shutil.which(name)
    if path is None:
        raise BuildError(f"'{name}' was not found on PATH")
    return path


def _run(command: Sequence[str], environment: dict[str, str]) -> None:
    print(f"\n> {' '.join(command)}", flush=True)
    result = subprocess.run(command, cwd=PROJECT_ROOT, env=environment, check=False)
    if result.returncode != 0:
        raise BuildError(f"step failed with exit code {result.returncode}")


def parse_arguments(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("preset", nargs="?", default="debug", choices=PRESETS)
    parser.add_argument("--fresh", action="store_true", help="discard the CMake cache first")
    parser.add_argument("--no-tests", action="store_true", help="do not run the unit tests")
    parser.add_argument("--target", help="build a single target instead of everything")
    return parser.parse_args(argv)


def build(arguments: argparse.Namespace) -> None:
    cmake = _require_tool("cmake")
    ctest = _require_tool("ctest")
    if not os.environ.get("VCPKG_ROOT"):
        raise BuildError("VCPKG_ROOT is not set; point it at your vcpkg checkout")

    environment = msvc_environment()
    # vcpkg picks the newest Visual Studio by itself. Its libraries must come from the toolset
    # that links them, or newer STL symbols are left unresolved.
    installation = environment.get("VSINSTALLDIR")
    if installation:
        environment["VCPKG_VISUAL_STUDIO_PATH"] = installation.rstrip("\\")

    configure = [cmake, "--preset", arguments.preset]
    if arguments.fresh:
        configure.append("--fresh")
    _run(configure, environment)

    build_step = [cmake, "--build", "--preset", arguments.preset]
    if arguments.target:
        build_step += ["--target", arguments.target]
    _run(build_step, environment)

    if not arguments.no_tests and not arguments.target:
        _run([ctest, "--preset", arguments.preset], environment)


def main(argv: Sequence[str] | None = None) -> int:
    try:
        build(parse_arguments(argv))
    except (BuildError, MsvcEnvironmentError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
