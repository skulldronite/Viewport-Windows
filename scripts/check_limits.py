#!/usr/bin/env python3
"""Enforce Viewport's source size limits.

Every checked file must have at most 450 lines and every line at most 120 columns
(tabs count as 4). Used as a pre-commit hook; files are passed as arguments.
"""

from __future__ import annotations

import argparse
import sys
from collections.abc import Sequence
from pathlib import Path

MAX_LINES = 450
MAX_COLUMNS = 120
TAB_WIDTH = 4


def check_file(path: Path, max_lines: int, max_columns: int) -> list[str]:
    """Return a human-readable description of every limit violation in ``path``."""
    try:
        text = path.read_text(encoding="utf-8")
    except UnicodeDecodeError:
        return [f"{path}: file is not valid UTF-8"]
    except OSError as error:
        return [f"{path}: cannot read file ({error.strerror})"]

    lines = text.splitlines()
    problems: list[str] = []
    if len(lines) > max_lines:
        problems.append(f"{path}: {len(lines)} lines (limit {max_lines})")

    for number, line in enumerate(lines, start=1):
        width = len(line.expandtabs(TAB_WIDTH))
        if width > max_columns:
            problems.append(f"{path}:{number}: {width} columns (limit {max_columns})")
    return problems


def parse_arguments(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", type=Path, help="files to check")
    parser.add_argument("--max-lines", type=int, default=MAX_LINES)
    parser.add_argument("--max-columns", type=int, default=MAX_COLUMNS)
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    arguments = parse_arguments(argv)
    problems = [
        problem
        for path in arguments.files
        for problem in check_file(path, arguments.max_lines, arguments.max_columns)
    ]
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
