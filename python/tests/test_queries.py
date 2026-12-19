"""matching(), shared_features() and minimal_matrix()."""

from __future__ import annotations

import doctest
import random
from itertools import combinations
from pathlib import Path

import merkmal
import merkmal.queries as queries
import pytest
from conftest import requires_full_data, requires_native

pytestmark = requires_native

CONSONANTS = ["p", "t", "k", "b", "d", "g", "m", "n", "f", "s", "x", "v", "z", "l", "r", "j", "w"]
VOWELS = ["i", "e", "a", "o", "u", "y", "ɛ", "ɔ", "ə"]


def test_module_doctests() -> None:
    assert doctest.testmod(queries).failed == 0


@requires_full_data
def test_feature_queries_guide_runs() -> None:
    guide = Path(__file__).resolve().parents[2] / "docs" / "guide" / "feature-queries.md"
    text = guide.read_text(encoding="utf-8")
    blocks = [b.split("```", 1)[0] for b in text.split("```python")[1:]]
    parser = doctest.DocTestParser()
    runner = doctest.DocTestRunner(optionflags=doctest.ELLIPSIS)
    test = parser.get_doctest("\n".join(blocks), {}, "feature-queries", str(guide), 0)
    runner.run(test)
    assert runner.failures == 0


def test_matching_takes_text_or_mapping() -> None:
    query = {"vocoid": "-", "voice": "-", "continuant": "+"}
    as_text = merkmal.matching("vocoid=-;voice=-;continuant=+")
    assert merkmal.matching(query) == as_text
    assert (
        merkmal.matching(query)
        == merkmal.AbstractSegment("vocoid=-;voice=-;continuant=+").compatible_graphemes()
    )
    assert "Ø" not in merkmal.matching({"vocoid": "-"})


def test_exact_matching_fixes_every_column() -> None:
    cells = merkmal.AbstractSegment.from_grapheme("p").cells
    applies = {k: v for k, v in cells.items() if v != "0"}
    assert merkmal.matching(applies, exact=True) == ["p"]
    # Leaving out one column that applies to p: exact finds nothing.
    first = next(iter(applies))
    fewer = {k: v for k, v in applies.items() if k != first}
    assert "p" not in merkmal.matching(fewer, exact=True)
    assert "p" in merkmal.matching(fewer)


def test_shared_features_are_the_single_valued_cover() -> None:
    shared = merkmal.shared_features(["t", "d", "s"])
    assert shared["coronal_place"] == "alveolar" and "voice" not in shared
    assert merkmal.shared_features(["p"]) == {
        k: v for k, v in merkmal.AbstractSegment.from_grapheme("p").cells.items() if v != "0"
    }
    for value in shared.values():
        assert value not in ("0", "?", "*") and "|" not in value


def _differs(a: dict[str, str], b: dict[str, str], column: str) -> bool:
    x, y = a[column], b[column]
    return x not in ("?", "*") and y not in ("?", "*") and x != y


def _brute_force(graphemes: list[str], system: str) -> tuple[str, ...]:
    columns = [c for c, _ in merkmal.AbstractSegment.columns(system=system)]
    rows = [merkmal.AbstractSegment.from_grapheme(g, system=system).cells for g in graphemes]
    pairs = [(a, b) for a, b in combinations(rows, 2) if any(_differs(a, b, c) for c in columns)]
    for k in range(len(columns) + 1):
        for chosen in combinations(columns, k):
            if all(any(_differs(a, b, c) for c in chosen) for a, b in pairs):
                return chosen
    raise AssertionError("no cover")  # pragma: no cover


@requires_full_data
@pytest.mark.parametrize("system", ["descriptive", "distinctive", "phoible", "pbase-spe"])
def test_minimal_matrix_is_minimal_and_first_in_column_order(system: str) -> None:
    rng = random.Random(41)
    for _ in range(6):
        graphemes = rng.sample(CONSONANTS + VOWELS, 5)
        result = merkmal.minimal_matrix(graphemes, system=system)
        assert result.method == "exact"
        assert result.columns == _brute_force(graphemes, system)


@requires_full_data
@pytest.mark.parametrize("system", ["descriptive", "phoible"])
def test_minimal_matrix_tells_every_pair_apart(system: str) -> None:
    result = merkmal.minimal_matrix(CONSONANTS + VOWELS, system=system)
    together = {
        frozenset(pair) for group in result.indistinguishable for pair in combinations(group, 2)
    }
    rows = list(result.table.items())
    for (ga, a), (gb, b) in combinations(rows, 2):
        if frozenset((ga, gb)) in together:
            continue
        assert any(
            x not in ("?", "*") and y not in ("?", "*") and x != y
            for x, y in zip(a, b, strict=True)
        ), (ga, gb)


def test_minimal_matrix_falls_back_to_greedy(monkeypatch: pytest.MonkeyPatch) -> None:
    exact = merkmal.minimal_matrix(CONSONANTS)
    monkeypatch.setattr(queries, "MINIMAL_MATRIX_EXACT_LIMIT", 3)
    greedy = merkmal.minimal_matrix(CONSONANTS)
    assert greedy.method == "greedy" and len(greedy.columns) >= len(exact.columns)
    monkeypatch.setattr(queries, "MINIMAL_MATRIX_EXACT_LIMIT", 100)
    monkeypatch.setattr(queries, "MINIMAL_MATRIX_NODE_BUDGET", 1)
    assert merkmal.minimal_matrix(CONSONANTS).method == "greedy"


def test_minimal_matrix_reports_indistinguishable_segments() -> None:
    same = merkmal.minimal_matrix(["p", "p", "b"])
    assert list(same.table) == ["p", "b"] and same.indistinguishable == ()
    alone = merkmal.minimal_matrix(["p"])
    assert alone.columns == () and alone.method == "exact"
    with pytest.raises(ValueError, match="no graphemes"):
        merkmal.minimal_matrix([])


@requires_full_data
def test_minimal_matrix_groups_identical_rows() -> None:
    result = merkmal.minimal_matrix(["a", "ɑ", "i"], system="pbase-jfh")
    assert ("a", "ɑ") in result.indistinguishable
    assert len(result.columns) >= 1


@requires_full_data
def test_minimal_matrix_groups_are_pairwise_indistinguishable() -> None:
    """With an unknown cell, "differs in no column" is not transitive: N and
    R differ in anterior (0 against +), and each is indistinguishable from
    ɹ̪̹̩ (?). The groups are maximal cliques, not connected components."""
    result = merkmal.minimal_matrix(["N", "ɹ̪̹̩", "R"], system="phoible")
    assert result.columns == ("anterior",)
    assert result.table == {"N": ("0",), "ɹ̪̹̩": ("?",), "R": ("+",)}
    assert result.indistinguishable == (("N", "ɹ̪̹̩"), ("ɹ̪̹̩", "R"))


def test_minimal_matrix_group_members_never_differ() -> None:
    """Every pair inside a reported group differs in no column, and every
    pair the table does not separate shares a group."""
    rng = random.Random(5)
    for system in ("descriptive", "distinctive"):
        inventory = [g for g in merkmal.inventory(system=system) if not g.startswith("Ø")]
        for _ in range(20):
            graphemes = rng.sample(inventory, 8)
            result = merkmal.minimal_matrix(graphemes, system=system)
            cells = {
                g: merkmal.AbstractSegment.from_grapheme(g, system=system).cells
                for g in result.table
            }
            together = {
                frozenset(p) for group in result.indistinguishable for p in combinations(group, 2)
            }
            for a, b in combinations(result.table, 2):
                same = not any(queries._differs(cells[a][c], cells[b][c]) for c in cells[a])
                assert same == (frozenset((a, b)) in together), (system, a, b)


def test_maximal_cliques() -> None:
    path = [{1}, {0, 2}, {1}]
    assert queries._maximal_cliques(3, path) == [(0, 1), (1, 2)]
    triangle = [{1, 2}, {0, 2}, {0, 1}, set()]
    assert queries._maximal_cliques(4, triangle) == [(0, 1, 2)]
    assert queries._maximal_cliques(2, [set(), set()]) == []


def test_matching_nothing_returns_every_segment() -> None:
    """An empty query is all `*`, which admits every row of the table except
    placeholders and tones, long segments included."""
    for system in merkmal.list_systems():
        expected = [
            g
            for g in merkmal.inventory(system=system)
            if not g.startswith("Ø") and "tone=+" not in merkmal.get_features(g, system=system)
        ]
        assert sorted(merkmal.matching({}, system=system)) == sorted(expected), system
