"""Locate and load the MSVC x64 developer environment.

``vswhere`` is tried first, but the Visual Studio installer's instance registry can be broken
(``vswhere`` then reports nothing although a toolset is installed), so the standard installation
roots are searched as a fallback. Set ``VIEWPORT_VCVARS64`` to force a specific ``vcvars64.bat``.
"""

from __future__ import annotations

import os
import subprocess
from pathlib import Path

VCVARS_RELATIVE = Path("VC") / "Auxiliary" / "Build" / "vcvars64.bat"
OVERRIDE_VARIABLE = "VIEWPORT_VCVARS64"
_VC_TOOLS_COMPONENT = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"


class MsvcEnvironmentError(RuntimeError):
    """Raised when no usable MSVC x64 toolset can be found or loaded."""


def _version_key(text: str) -> tuple[int, ...]:
    parts: list[int] = []
    for piece in text.split("."):
        if not piece.isdigit():
            break
        parts.append(int(piece))
    return tuple(parts)


def _newest_toolset_version(installation: Path) -> tuple[int, ...]:
    """Version of the newest MSVC toolset inside a Visual Studio installation, or ``()``."""
    tools = installation / "VC" / "Tools" / "MSVC"
    if not tools.is_dir():
        return ()
    versions = [_version_key(entry.name) for entry in tools.iterdir() if entry.is_dir()]
    return max(versions, default=())


def _from_vswhere() -> Path | None:
    program_files_x86 = os.environ.get("ProgramFiles(x86)")
    if not program_files_x86:
        return None
    vswhere = Path(program_files_x86) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        return None
    command = [
        str(vswhere),
        "-latest",
        "-products",
        "*",
        "-requires",
        _VC_TOOLS_COMPONENT,
        "-property",
        "installationPath",
    ]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    lines = result.stdout.strip().splitlines()
    if result.returncode != 0 or not lines:
        return None
    candidate = Path(lines[0]) / VCVARS_RELATIVE
    return candidate if candidate.is_file() else None


def _from_known_roots() -> Path | None:
    """Search ``<Program Files>/Microsoft Visual Studio/<version>/<edition>``.

    The newest toolset wins.
    """
    installations: list[Path] = []
    for variable in ("ProgramFiles", "ProgramFiles(x86)"):
        root = os.environ.get(variable)
        if not root:
            continue
        base = Path(root) / "Microsoft Visual Studio"
        if base.is_dir():
            installations.extend(
                vcvars.parents[3] for vcvars in base.glob(f"*/*/{VCVARS_RELATIVE.as_posix()}")
            )
    if not installations:
        return None
    newest = max(installations, key=_newest_toolset_version)
    return newest / VCVARS_RELATIVE


def find_vcvars64() -> Path:
    """Return the path of the ``vcvars64.bat`` to use."""
    override = os.environ.get(OVERRIDE_VARIABLE)
    if override:
        path = Path(override)
        if not path.is_file():
            raise MsvcEnvironmentError(f"{OVERRIDE_VARIABLE} points to a missing file: {path}")
        return path
    for finder in (_from_vswhere, _from_known_roots):
        found = finder()
        if found is not None:
            return found
    raise MsvcEnvironmentError(
        "No MSVC x64 toolset found. Install Visual Studio 2022 (or Build Tools) with the "
        f"'Desktop development with C++' workload, or set {OVERRIDE_VARIABLE}."
    )


def _already_configured(environment: dict[str, str]) -> bool:
    return (
        "VCToolsInstallDir" in environment
        and environment.get("VSCMD_ARG_TGT_ARCH", "").lower() == "x64"
    )


def msvc_environment() -> dict[str, str]:
    """Return a copy of the current environment with the MSVC x64 toolset loaded."""
    current = dict(os.environ)
    if _already_configured(current):
        return current

    vcvars = find_vcvars64()
    # '/u' makes cmd's built-in 'set' emit UTF-16, so non-ASCII paths survive the round trip.
    # '/s' strips the outer quotes, leaving the quoted batch path intact.
    command = f'cmd.exe /d /u /s /c ""{vcvars}" >nul 2>&1 && set"'
    result = subprocess.run(command, capture_output=True, check=False)
    if result.returncode != 0:
        raise MsvcEnvironmentError(f"{vcvars} failed with exit code {result.returncode}")

    environment: dict[str, str] = {}
    for line in result.stdout.decode("utf-16-le", errors="replace").splitlines():
        key, separator, value = line.partition("=")
        if separator and key:
            environment[key] = value
    if not _already_configured(environment):
        raise MsvcEnvironmentError(f"{vcvars} did not produce an x64 developer environment")
    return environment
