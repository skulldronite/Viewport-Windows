#!/usr/bin/env python3
"""Run clang-tidy on Viewport sources using a configured build's compilation database.

As a pre-commit hook it receives the changed files: translation units are checked directly and
each changed header is checked through the project translation units that include it (falling
back to the units in the header's directory). Pass --all to check every project unit.

clang-tidy runs inside the MSVC developer environment so it finds the MSVC STL and Windows SDK
headers. Configure a build first, e.g. ``python scripts/build.py``.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from collections.abc import Iterable, Sequence
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from msvc_env import MsvcEnvironmentError, msvc_environment

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = PROJECT_ROOT / "build" / "debug"
PROJECT_DIRECTORIES = ("src", "tests")
SOURCE_SUFFIXES = frozenset({".cpp", ".cc", ".cxx"})
HEADER_SUFFIXES = frozenset({".hpp", ".h", ".hh", ".inl"})
_SUMMARY_LINE = re.compile(r"^\d+ (warning|error)s?( and \d+ (warning|error)s?)? generated\.$")
# The database holds MSVC flags; clang has no use for some (e.g. /Zc:preprocessor) and would
# otherwise report each one as an error.
# clang also ignores the -std:c++23 that newer MSVC toolsets get, falling back to an old standard.
_EXTRA_ARGUMENTS = (
    "--extra-arg=-Wno-unused-command-line-argument",
    "--extra-arg=/std:c++latest",
)


class TidyError(RuntimeError):
    """Raised when clang-tidy or the compilation database is unavailable."""


def _key(path: Path) -> str:
    return os.path.normcase(str(path.resolve()))


def find_clang_tidy() -> str:
    candidates = [os.environ.get("CLANG_TIDY"), shutil.which("clang-tidy")]
    program_files = os.environ.get("ProgramFiles")
    if program_files:
        candidates.append(str(Path(program_files) / "LLVM" / "bin" / "clang-tidy.exe"))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return candidate
    raise TidyError("clang-tidy not found; install LLVM or set CLANG_TIDY")


def load_project_units(build_dir: Path) -> dict[str, Path]:
    """Map normalised path -> path for every project translation unit in the database."""
    database = build_dir / "compile_commands.json"
    if not database.is_file():
        raise TidyError(f"{database} not found; configure first: python scripts/build.py")
    entries = json.loads(database.read_text(encoding="utf-8"))

    roots = [PROJECT_ROOT / name for name in PROJECT_DIRECTORIES]
    units: dict[str, Path] = {}
    for entry in entries:
        path = Path(entry["directory"]) / entry["file"]
        if path.suffix.lower() not in SOURCE_SUFFIXES:
            continue
        resolved = path.resolve()
        if any(resolved.is_relative_to(root) for root in roots):
            units[_key(resolved)] = resolved
    return units


def _includes(unit: Path, header_name: str) -> bool:
    pattern = re.compile(rf'^\s*#\s*include\s*[<"]([^<>"]*[/\\])?{re.escape(header_name)}[>"]')
    try:
        lines = unit.read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeDecodeError):
        return False
    return any(pattern.match(line) for line in lines)


def units_for_header(header: Path, units: dict[str, Path]) -> list[Path]:
    including = [unit for unit in units.values() if _includes(unit, header.name)]
    if including:
        return including
    directory = header.resolve().parent
    return [unit for unit in units.values() if unit.parent == directory]


def select_units(files: Iterable[Path], units: dict[str, Path]) -> list[Path]:
    selected: dict[str, Path] = {}
    for file in files:
        suffix = file.suffix.lower()
        if suffix in SOURCE_SUFFIXES:
            key = _key(file)
            if key in units:
                selected[key] = units[key]
            else:
                print(f"note: {file} is not in the compilation database; skipped", file=sys.stderr)
        elif suffix in HEADER_SUFFIXES:
            matches = units_for_header(file, units)
            if not matches:
                print(f"note: no translation unit includes {file}; skipped", file=sys.stderr)
            selected.update((_key(unit), unit) for unit in matches)
    return sorted(selected.values())


def _clean_output(text: str) -> str:
    lines = [line for line in text.splitlines() if not _SUMMARY_LINE.match(line.strip())]
    return "\n".join(lines).strip()


def run_clang_tidy(
    clang_tidy: str, build_dir: Path, units: Sequence[Path], environment: dict[str, str], jobs: int
) -> int:
    def check(unit: Path) -> subprocess.CompletedProcess[str]:
        command = [clang_tidy, "-p", str(build_dir), "--quiet", *_EXTRA_ARGUMENTS, str(unit)]
        return subprocess.run(
            command, capture_output=True, text=True, env=environment, check=False
        )

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(check, units))

    failed = 0
    for unit, result in zip(units, results, strict=True):
        output = _clean_output(result.stdout + "\n" + result.stderr)
        if result.returncode != 0:
            failed += 1
            print(f"--- {unit.relative_to(PROJECT_ROOT)} ---\n{output}\n", file=sys.stderr)
    checked = len(units)
    print(f"clang-tidy: {checked - failed}/{checked} translation units clean")
    return 1 if failed else 0


def parse_arguments(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("files", nargs="*", type=Path, help="changed files to check")
    parser.add_argument("--all", action="store_true", help="check every project unit")
    parser.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD_DIR)
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    arguments = parse_arguments(argv)
    try:
        units = load_project_units(arguments.build_dir)
        selected = sorted(units.values()) if arguments.all else select_units(arguments.files, units)
        if not selected:
            return 0
        clang_tidy = find_clang_tidy()
        environment = msvc_environment()
        return run_clang_tidy(
            clang_tidy, arguments.build_dir, selected, environment, max(1, arguments.jobs)
        )
    except (TidyError, MsvcEnvironmentError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
