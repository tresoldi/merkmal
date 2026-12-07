"""reading(): the path, the spelling looked up and the classified transformations."""

from __future__ import annotations

import merkmal
import pytest
from conftest import requires_full_data, requires_native

pytestmark = requires_native


@pytest.mark.parametrize(
    ("grapheme", "kinds", "path", "read_as"),
    [
        ("p", [], "inventory", "p"),
        ("ʧ", ["encoding"], "inventory", "tʃ"),
        ("ǎ", ["encoding"], "diacritics", "ǎ"),
        ("tˢ", ["alias"], "inventory", "ts"),
        ("a̱", ["alias"], "diacritics", "a̠"),
        ("’w", ["policy"], "diacritics", "ˀw"),
        ("ˈp", ["projection"], "inventory", "p"),
        ("a/b", ["projection"], "inventory", "b"),
        ("a:", ["alias"], "diacritics", "aː"),
        ("a⁵⁵", ["alias"], "diacritics", "a⁵⁵"),
        ("tʰʷ", ["policy"], "diacritics", "tʰʷ"),
        ("ts", ["policy"], "inventory", "ts"),
        ("nd", ["policy"], "complex", "nd"),
        ("aa", ["policy"], "vowel-cluster", "aa"),
        ("t͡ʃ", ["policy"], "tie-stripped", "t͡ʃ"),
        ("ai", [], "vowel-cluster", "ai"),
    ],
)
def test_reading_classifies_each_step(
    grapheme: str, kinds: list[str], path: str, read_as: str
) -> None:
    r = merkmal.reading(grapheme)
    assert r["ok"]
    assert r["kinds"] == kinds
    assert r["path"] == path
    assert r["read_as"] == read_as
    assert len(r["steps"]) == len(kinds)
    for step, kind in zip(r["steps"], kinds, strict=True):
        assert step.startswith(kind + ": ")


def test_reading_reports_a_refusal() -> None:
    r = merkmal.reading("nɔ")
    assert not r["ok"]
    assert r["status"] == merkmal.diagnose("nɔ")["status"]
    assert r["path"] == "none"


@requires_full_data
def test_reading_is_per_system() -> None:
    # PHOIBLE lists the retracted affricate; the categorical systems list tʃ.
    # Both read two letters as one segment, a policy.
    assert merkmal.reading("tʃ", system="phoible")["kinds"] == ["alias", "policy"]
    assert merkmal.reading("tʃ", system="descriptive")["kinds"] == ["policy"]
    registry = merkmal.Registry()
    assert registry.reading("ʧ") == merkmal.reading("ʧ")
