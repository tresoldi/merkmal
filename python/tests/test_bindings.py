"""The record of the public functions, tests/golden/bindings.tsv.

tools/record_bindings.py writes it from this package, and the R suite
replays it (r/tests/testthat/test-bindings.R), so Python and R are held to
the same results. Here every row is recomputed, with numbers compared to
1e-12 so that a platform whose last bit differs still passes.
"""

from __future__ import annotations

import importlib.util
import math
from pathlib import Path
from typing import TYPE_CHECKING

import merkmal
from conftest import CHECKOUT, requires_checkout, requires_native

if TYPE_CHECKING:
    from types import ModuleType

pytestmark = [requires_native, requires_checkout]

FIXTURE = CHECKOUT / "tests" / "golden" / "bindings.tsv"


def _recorder() -> ModuleType:
    path = CHECKOUT / "tools" / "record_bindings.py"
    spec = importlib.util.spec_from_file_location("record_bindings", path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _numbers(field: str) -> list[float] | None:
    try:
        return [float(x) for x in field.split(" ")]
    except ValueError:
        return None


def _same(expected: str, got: str) -> bool:
    if expected == got:
        return True
    left, right = _numbers(expected), _numbers(got)
    if left is None or right is None or len(left) != len(right):
        return False
    return all(
        (math.isnan(x) and math.isnan(y)) or abs(x - y) <= 1e-12
        for x, y in zip(left, right, strict=True)
    )


def test_every_recorded_result_is_reproduced() -> None:
    recorder = _recorder()
    available = set(merkmal.list_systems())
    lines = Path(FIXTURE).read_text(encoding="utf-8").splitlines()
    assert lines[0] == recorder.HEADER
    registries: dict[str, merkmal.Registry] = {}
    replayed = 0
    for line in lines[1:]:
        kind, system, a, b, options, *expected = line.split("\t")
        if kind != "model" and system and system not in available and system not in registries:
            continue  # a system the cc-by profile does not carry
        if kind == "list_systems" and merkmal.DATA_PROFILE != "full":
            continue
        got = recorder.record((kind, system, a, b, options), registries)[5:]
        assert len(got) == len(expected), line
        assert all(_same(e, g) for e, g in zip(expected, got, strict=True)), (line, got)
        replayed += 1
    assert replayed >= (2500 if merkmal.DATA_PROFILE == "full" else 600)
