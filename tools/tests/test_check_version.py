"""Unit tests for the version check."""

from __future__ import annotations

import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_version  # noqa: E402

FILES = [
    "include/merkmal.h",
    "r/src/merkmal/include/merkmal.h",
    "CMakeLists.txt",
    "pyproject.toml",
    "python/merkmal/__init__.py",
    "r/DESCRIPTION",
    "CITATION.cff",
    "Doxyfile",
    "docs/guide/c-api.md",
    "docs/guide/webassembly.md",
    ".github/ISSUE_TEMPLATE/bug_report.yml",
    "CHANGELOG.md",
    "web/merkmal.wasm",
]


def _copy(tmp_path: Path) -> Path:
    for name in FILES:
        target = tmp_path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(check_version.ROOT / name, target)
    return tmp_path


def test_the_checkout_agrees() -> None:
    assert check_version.main() == 0


def test_a_file_that_disagrees_is_named(tmp_path, monkeypatch, capsys) -> None:
    root = _copy(tmp_path)
    monkeypatch.setattr(check_version, "ROOT", root)
    assert check_version.main() == 0
    doxyfile = root / "Doxyfile"
    text = doxyfile.read_text(encoding="utf-8")
    doxyfile.write_text(
        text.replace("PROJECT_NUMBER", "PROJECT_NUMBER         = 9.9.9\n#", 1), encoding="utf-8"
    )
    assert check_version.main() == 1
    assert "Doxyfile: 9.9.9" in capsys.readouterr().err
