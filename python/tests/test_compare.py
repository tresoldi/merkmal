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
