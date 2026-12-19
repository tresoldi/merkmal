#!/usr/bin/env python3
"""Check that every file that states merkmal's version states the same one.

The version is written by hand in several places that different tools read:
CMake, the C header (and the R package's copy of it), the Python package
metadata and module, the R package, the citation file, the Doxygen
configuration, the guides that quote the header and the WebAssembly export,
the bug-report form's placeholder, the changelog, and the committed
WebAssembly build. The header is the reference; this fails, naming each file,
if any other disagrees.

    python tools/check_version.py
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def found(path: str, pattern: str, *, flags: int = re.MULTILINE) -> list[str]:
    """Every capture of `pattern` in the file (several groups are joined by dots)."""
    text = (ROOT / path).read_text(encoding="utf-8")
    out = []
    for match in re.finditer(pattern, text, flags):
        out.append(".".join(match.groups()))
    return out


def header_version(path: str) -> list[str]:
    parts = [
        found(path, rf"^#define MK_VERSION_{name} (\d+)$") for name in ("MAJOR", "MINOR", "PATCH")
    ]
    if not all(len(p) == 1 for p in parts):
        return []
    return [".".join(p[0] for p in parts), *found(path, r'^#define MK_VERSION_STRING "([^"]+)"$')]


def main() -> int:
    reference = header_version("include/merkmal.h")
    if len(reference) != 2 or reference[0] != reference[1]:
        print(
            "include/merkmal.h: MK_VERSION_MAJOR/MINOR/PATCH and MK_VERSION_STRING "
            f"disagree: {reference}",
            file=sys.stderr,
        )
        return 1
    version = reference[0]
    places: dict[str, list[str]] = {
        "r/src/merkmal/include/merkmal.h": header_version("r/src/merkmal/include/merkmal.h"),
        "CMakeLists.txt": found("CMakeLists.txt", r"^project\(merkmal\s+VERSION (\S+)$"),
        "pyproject.toml": found("pyproject.toml", r'^version = "([^"]+)"$'),
        "python/merkmal/__init__.py": found("python/merkmal/__init__.py", r'^__version__ = "([^"]+)"$'),
        "r/DESCRIPTION": found("r/DESCRIPTION", r"^Version: (\S+)$"),
        "CITATION.cff": found("CITATION.cff", r"^version: (\S+)$"),
        "Doxyfile": found("Doxyfile", r"^PROJECT_NUMBER\s*=\s*(\S+)$"),
        "docs/guide/c-api.md": header_version("docs/guide/c-api.md"),
        "docs/guide/webassembly.md": found(
            "docs/guide/webassembly.md", r'^\| `merkmal_version\(\)` .*?`"([^"]+)"`'
        ),
        ".github/ISSUE_TEMPLATE/bug_report.yml": found(
            ".github/ISSUE_TEMPLATE/bug_report.yml", r'^\s+placeholder: "(\d+\.\d+\.\d+)"$'
        ),
        "CHANGELOG.md": found("CHANGELOG.md", rf"^## ({re.escape(version)}) \(\d{{4}}-\d{{2}}-\d{{2}}\)$"),
    }
    problems = []
    for path, values in places.items():
        if not values:
            problems.append(f"{path}: no version found")
        elif any(value != version for value in values):
            problems.append(f"{path}: {', '.join(sorted(set(values)))}")
    # The committed WebAssembly build embeds MK_VERSION_STRING; a stale one
    # still carries the previous version.
    wasm = (ROOT / "web" / "merkmal.wasm").read_bytes()
    if b"\0" + version.encode() + b"\0" not in wasm:
        problems.append("web/merkmal.wasm: does not carry this version; run web/build-wasm.sh")
    if problems:
        print(f"the version is {version} (include/merkmal.h), but:", file=sys.stderr)
        for problem in problems:
            print(f"  {problem}", file=sys.stderr)
        return 1
    print(f"every file states version {version}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
