#!/usr/bin/env python3
"""Enforce Viewport's source size limits.

Limits by kind of file (the most a file may reach; aim lower: .cpp 150-300 lines, headers
100-200, unit tests 200-400):

    unit tests      tests/**/*.cpp                     500 lines, 120 columns
    sources         *.cpp, *.hlsl                      400 lines, 100 columns
    headers         *.h, *.hpp, *.tpp, *.inl, *.hlsli  300 lines, 100 columns (120 in tests/)
    everything else CMake, Python                      400 lines, 100 columns

Tabs count as 4 columns. Used as a pre-commit hook; files are passed as arguments.
"""

from __future__ import annotations

import argparse
import sys
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

TAB_WIDTH = 4
HEADER_SUFFIXES = frozenset({".h", ".hpp", ".tpp", ".inl", ".hlsli"})
SOURCE_SUFFIXES = frozenset({".cpp", ".hlsl"})


@dataclass(frozen=True)
class Limits:
    lines: int
    columns: int


UNIT_TEST = Limits(lines=500, columns=120)
SOURCE = Limits(lines=400, columns=100)
HEADER = Limits(lines=300, columns=100)
TEST_HEADER = Limits(lines=300, columns=120)
OTHER = Limits(lines=400, columns=100)


def limits_for(path: Path) -> Limits:
    """The limits that apply to ``path`` (relative to the repository root)."""
    in_tests = path.parts[:1] == ("tests",)
    suffix = path.suffix.lower()
    if suffix in HEADER_SUFFIXES:
        return TEST_HEADER if in_tests else HEADER
    if suffix == ".cpp" and in_tests:
        return UNIT_TEST
    if suffix in SOURCE_SUFFIXES:
        return SOURCE
    return OTHER


def check_file(path: Path, limits: Limits) -> list[str]:
    """Return a human-readable description of every limit violation in ``path``."""
    try:
        text = path.read_text(encoding="utf-8")
    except UnicodeDecodeError:
        return [f"{path}: file is not valid UTF-8"]
    except OSError as error:
        return [f"{path}: cannot read file ({error.strerror})"]

    lines = text.splitlines()
    problems: list[str] = []
    if len(lines) > limits.lines:
        problems.append(f"{path}: {len(lines)} lines (limit {limits.lines})")

    for number, line in enumerate(lines, start=1):
        width = len(line.expandtabs(TAB_WIDTH))
        if width > limits.columns:
            problems.append(f"{path}:{number}: {width} columns (limit {limits.columns})")
    return problems


def parse_arguments(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("files", nargs="*", type=Path, help="files to check")
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    arguments = parse_arguments(argv)
    problems = [
        problem for path in arguments.files for problem in check_file(path, limits_for(path))
    ]
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
