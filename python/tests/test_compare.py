"""compare(): a distance's terms and dimension counts, and missing-value policies."""

from __future__ import annotations

import math

import merkmal
import pytest
from conftest import requires_full_data, requires_native

pytestmark = requires_native

PAIRS = [("p", "b"), ("p", "a"), ("i", "u"), ("k", "j")]


def systems() -> list[str]:
    return list(merkmal.list_systems())


@pytest.mark.parametrize(("a", "b"), PAIRS)
def test_default_compare_matches_distance(a: str, b: str) -> None:
    for system in systems():
        c = merkmal.compare(a, b, system=system)
        assert c.distance == merkmal.distance(a, b, system=system)
        cov = merkmal.distance_with_coverage(a, b, system=system)
        assert (c.coverage, c.comparability) == (cov.coverage, cov.comparability)
        assert not c.composite
        assert math.isclose(c.numerator / c.denominator, c.distance, abs_tol=1e-12)
        assert c.dimensions_both <= c.dimensions_either <= c.dimensions_declared
        assert math.isclose(c.joint_specification, c.dimensions_both / c.dimensions_either)


@pytest.mark.parametrize(("a", "b"), PAIRS)
def test_policies_set_what_enters_the_denominator(a: str, b: str) -> None:
    for system in systems():
        by = {p: merkmal.compare(a, b, system=system, missing=p) for p in merkmal.MISSING_POLICIES}
        assert by["joint"].dimensions_compared == by["joint"].dimensions_both
        assert by["half"].dimensions_compared == by["half"].dimensions_either
        assert by["full"].dimensions_compared == by["full"].dimensions_either
        assert by["full"].distance >= by["half"].distance - 1e-12
        for p in merkmal.MISSING_POLICIES:
            assert merkmal.distance(a, b, system=system, missing=p) == by[p].distance


@requires_full_data
def test_valued_systems_compare_jointly_by_their_own_rule() -> None:
    for system in ["phoible", "pbase-spe"]:
        own = merkmal.compare("p", "a", system=system)
        joint = merkmal.compare("p", "a", system=system, missing="joint")
        assert own == joint


def test_categorical_policy_moves_the_score() -> None:
    own = merkmal.distance("k", "j")
    assert merkmal.distance("k", "j", missing="joint") != own
    assert merkmal.distance("k", "j", missing="system") == own


def test_cluster_is_composite() -> None:
    c = merkmal.compare("ai", "a")
    assert c.composite
    assert (c.numerator, c.denominator, c.dimensions_declared) == (0.0, 0.0, 0)
    assert c.distance == merkmal.distance("ai", "a")


def test_unknown_policy_is_rejected() -> None:
    with pytest.raises(ValueError, match="missing-value policy"):
        merkmal.distance("p", "b", missing="none")
    with pytest.raises(ValueError, match="missing-value policy"):
        merkmal.compare("p", "b", missing="Half")


def test_registry_methods_take_missing() -> None:
    registry = merkmal.Registry()
    assert registry.compare("p", "a", missing="half") == merkmal.compare("p", "a", missing="half")
    assert registry.distance("p", "a", missing="full") == merkmal.distance(
        "p", "a", missing="full"
    )


def _state(grapheme: str, feature: str, system: str) -> str:
    for item in merkmal.get_features(grapheme, system=system):
        name, _, value = item.partition("=")
        if name == feature:
            return value
    return ""


@requires_full_data
@pytest.mark.parametrize("system", ["phoible", "pbase-spe", "pbase-uftc"])
@pytest.mark.parametrize(("a", "b"), [("p", "a"), ("a", "e"), ("t", "s"), ("ai", "o")])
def test_cell_policies_split_one_sided_dimensions(system: str, a: str, b: str) -> None:
    """unknown= and inapplicable= partition what missing= charges as a block."""
    joint = merkmal.compare(a, b, system=system, missing="joint")
    full = merkmal.compare(a, b, system=system, missing="full")
    by_inapplicable = merkmal.compare(a, b, system=system, inapplicable="full")
    by_unknown = merkmal.compare(a, b, system=system, unknown="full")
    one_sided = full.dimensions_compared - joint.dimensions_compared
    inapplicable = by_inapplicable.dimensions_compared - joint.dimensions_compared
    unknown = by_unknown.dimensions_compared - joint.dimensions_compared
    assert inapplicable + unknown == one_sided
    # Count the cells directly: a `0` against a value is inapplicable.
    labels = {
        item.partition("=")[0] for g in (a, b) for item in merkmal.get_features(g, system=system)
    }
    counted = 0
    for feature in labels:
        sa, sb = _state(a, feature, system), _state(b, feature, system)
        if (sa in "+-" and sa and sb == "0") or (sb in "+-" and sb and sa == "0"):
            counted += 1
    assert inapplicable == counted
    # Both refinements at the block's setting reproduce the block.
    both = merkmal.compare(a, b, system=system, unknown="full", inapplicable="full")
    assert both == full
    skipped = merkmal.compare(
        a, b, system=system, missing="full", unknown="skip", inapplicable="skip"
    )
    assert skipped == joint


def test_cell_policies_default_to_missing() -> None:
    for system in systems():
        for a, b in PAIRS:
            for missing in merkmal.MISSING_POLICIES:
                base = merkmal.compare(a, b, system=system, missing=missing)
                assert merkmal.distance(a, b, system=system, missing=missing) == base.distance
                # A categorical system has no unknown cells.
                if merkmal.compare(a, b, system=system).dimensions_declared and system in (
                    "descriptive",
                    "distinctive",
                ):
                    assert (
                        merkmal.compare(a, b, system=system, missing=missing, unknown="full")
                        == base
                    )


def test_categorical_one_sided_dimensions_are_inapplicable() -> None:
    for system in ("descriptive", "distinctive"):
        full = merkmal.compare("p", "a", system=system, missing="full")
        assert merkmal.compare("p", "a", system=system, inapplicable="full") == full
        joint = merkmal.compare("p", "a", system=system, missing="joint")
        assert merkmal.compare("p", "a", system=system, inapplicable="skip") == joint


def test_cell_policy_labels_are_checked() -> None:
    assert merkmal.CELL_POLICIES == ("skip", "half", "full")
    for bad in ("default", "joint", "Full", ""):
        with pytest.raises(ValueError, match="policy"):
            merkmal.compare("p", "a", unknown=bad)
        with pytest.raises(ValueError, match="policy"):
            merkmal.distance("p", "a", inapplicable=bad)
    sets = merkmal.CandidateSet(["p", "b"])
    plain = sets.compare("a", missing="half")
    assert sets.compare("a", missing="half", inapplicable="half") == plain
    registry = merkmal.Registry()
    assert registry.compare("p", "a", inapplicable="full") == merkmal.compare(
        "p", "a", inapplicable="full"
    )
    assert registry.distance("p", "a", inapplicable="full") == merkmal.distance(
        "p", "a", inapplicable="full"
    )
