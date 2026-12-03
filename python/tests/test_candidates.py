"""CandidateSet: exact bounds over a finite list of segments."""

from __future__ import annotations

import math

import merkmal
import pytest
from conftest import requires_native

pytestmark = requires_native

NASALS = ["m", "n", "ŋ"]


def test_bounds_are_the_extremes_of_the_listed_candidates() -> None:
    nasal = merkmal.CandidateSet([*NASALS, "n"])
    assert nasal.candidates == ("m", "n", "ŋ")
    for target in ["p", "t", "k", "a", "n"]:
        d = {g: merkmal.distance(g, target) for g in NASALS}
        c = nasal.compare(target)
        assert c.minimum == min(d.values())
        assert c.maximum == max(d.values())
        assert math.isclose(c.mean, sum(d.values()) / 3)
        assert d[c.nearest[0]] == c.minimum and d[c.farthest[0]] == c.maximum
        assert c.pairs == 3


def test_set_against_set() -> None:
    a = merkmal.CandidateSet(NASALS)
    b = merkmal.CandidateSet(["p", "b"])
    c = a.compare(b)
    d = [merkmal.distance(x, y) for x in NASALS for y in ["p", "b"]]
    assert (c.minimum, c.maximum, c.pairs) == (min(d), max(d), 6)
    assert merkmal.distance(*c.nearest) == c.minimum


def test_bounds_lie_within_the_covering_abstract_segment() -> None:
    nasal = merkmal.CandidateSet(NASALS)
    covering = merkmal.AbstractSegment.covering(NASALS)
    for target in ["p", "t", "k", "m", "l"]:
        exact = nasal.compare(target)
        relaxed = covering.compare(merkmal.AbstractSegment.from_grapheme(target))
        assert relaxed.minimum <= exact.minimum + 1e-12
        assert exact.maximum <= relaxed.maximum + 1e-12


def test_options_pass_through() -> None:
    nasal = merkmal.CandidateSet(NASALS)
    c = nasal.compare("p", missing="joint")
    assert c.minimum == min(merkmal.distance(g, "p", missing="joint") for g in NASALS)


def test_unknown_candidate_is_named() -> None:
    with pytest.raises(ValueError, match="nɔ"):
        merkmal.CandidateSet(["m", "nɔ"])
    with pytest.raises(ValueError, match="no candidates"):
        merkmal.CandidateSet([])
    with pytest.raises(ValueError, match="different systems"):
        merkmal.CandidateSet(NASALS).compare(merkmal.CandidateSet(["p"], system="distinctive"))
