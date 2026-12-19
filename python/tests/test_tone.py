"""Tone: Chao letters and digits, tone-bearing segments, and tone comparison."""

from __future__ import annotations

import time

import merkmal
import pytest
from conftest import requires_full_data, requires_native

pytestmark = requires_native


def test_native_descriptive_tone_bearing_vowels_are_segments() -> None:
    assert merkmal.merge_tone_digits(["k", "a", "³¹"]) == ["k", "a³¹"]
    assert merkmal.is_segment("a³¹", system="descriptive")
    assert merkmal.is_segment("a⁵¹", system="descriptive")
    assert merkmal.is_segment("ə³³", system="descriptive")
    assert merkmal.is_segment("a³³", system="descriptive")
    assert merkmal.is_segment("o³³", system="descriptive")
    assert merkmal.is_segment("i³³", system="descriptive")
    assert not merkmal.is_segment("p³¹", system="descriptive")
    assert not merkmal.is_segment("p³³", system="descriptive")

    features_31 = merkmal.get_features("a³¹", system="descriptive")
    assert {"vowel", "tone-onset-3", "tone-offset-1"} <= features_31

    features_51 = merkmal.get_features("a⁵¹", system="descriptive")
    assert {"vowel", "tone-onset-5", "tone-offset-1"} <= features_51

    # Chao level 3 is a positive mid specification, distinct from a toneless
    # vowel: both the presence flag and the level are explicit.
    features_33 = merkmal.get_features("a³³", system="descriptive")
    assert "vowel" in features_33
    assert "tone-present" in features_33
    assert {"tone-onset-3", "tone-mid-3", "tone-offset-3"} <= features_33
    assert features_33 != merkmal.get_features("a", system="descriptive")
    assert merkmal.distance("a", "a³³", system="descriptive") > 0.0


def test_native_split_tone_inverts_the_merge() -> None:
    assert merkmal.split_tone("a¹³") == ("a", "¹³")
    assert merkmal.split_tone("o³¹") == ("o", "³¹")
    # An untoned segment has no tone, which is None rather than "" so that
    # "carries no tone" cannot be confused with "carries an empty tone".
    assert merkmal.split_tone("kʰ") == ("kʰ", None)
    # Splitting every merged segment recovers the word with tone separated.
    merged = merkmal.segment_ipa_merged("tʰo³¹pan¹³")
    assert [merkmal.split_tone(s) for s in merged] == [
        ("tʰ", None),
        ("o", "³¹"),
        ("p", None),
        ("a", "¹³"),
        ("n", None),
    ]
    # A standalone tone cluster is not a segment.
    with pytest.raises(ValueError):
        merkmal.split_tone("³¹")


def test_split_tone_reads_the_tone_where_the_resolver_does() -> None:
    """One run of Chao digits at the end or at the start, as is_segment reads
    a toned segment; anything else is not the tone of the whole segment."""
    assert merkmal.is_segment("˥˩a")
    assert merkmal.split_tone("˥˩a") == ("a", "˥˩")
    assert merkmal.split_tone("a˥˩") == ("a", "˥˩")
    for text in ("a˥b", "a˥a", "˥a˩"):
        with pytest.raises(merkmal.ParseError, match="split_tone"):
            merkmal.split_tone(text)
    with pytest.raises(ValueError, match="split_tone"):
        merkmal.split_tone("")


def test_a_tone_and_a_segment_are_not_compared() -> None:
    """They occupy different tiers, and the geometry's answer for them is an
    artifact of how many features the *other* segment has -- 0.61 against a
    stop, 0.50 against a vowel -- not a statement about tone. Gold alignments
    never put the two in one column.
    """
    for other in ["p", "a", "s", "n"]:
        score, coverage, why = merkmal.distance_with_coverage(
            "³³", other, system="descriptive"
        )
        assert why == "cross-tier", other
        assert coverage == 0.0, other
        # The declared policy value, not a measurement: data/geometries/merkmal-default.json
        # carries it as `tier_policy.cross_tier_cost` so it is data, not a tree edit.
        assert score == 1.0, other

    # Tone against tone is an ordinary comparison and is unaffected.
    score, coverage, why = merkmal.distance_with_coverage("³³", "⁵⁵", system="descriptive")
    assert why == "ok" and 0.0 < coverage <= 1.0 and 0.0 < score < 1.0


def test_tone_presence_separates_mid_tone_from_tonelessness() -> None:
    """A mid-tone segment and a toneless one differ, in features and in distance."""
    toneless = merkmal.get_features("a", system="descriptive")
    mid = merkmal.get_features("a³³", system="descriptive")
    high = merkmal.get_features("a⁵⁵", system="descriptive")

    assert "tone-present" not in toneless
    assert "tone-present" in mid
    assert "tone-present" in high
    assert toneless != mid != high

    for other in ("a³³", "a⁵⁵", "a¹¹"):
        assert merkmal.distance("a", other, system="descriptive") > 0.0
    assert merkmal.distance("a³³", "a⁵⁵", system="descriptive") > 0.0

    # The all-mid macron reaches the same conclusion through the combining
    # diacritic table rather than through Chao digits.
    assert "tone-present" in merkmal.get_features("ā", system="descriptive")
    assert merkmal.distance("a", "ā", system="descriptive") > 0.0

    # Deliberately ignoring tone is still available, and still means zero.
    assert merkmal.distance(
        "a", "a³³", system="descriptive", node_weights="ignore-tone"
    ) == 0.0


def test_overlong_chao_runs_are_rejected_atomically() -> None:
    """A four-digit run is refused, not split into two contradictory tone readings."""
    assert not merkmal.is_segment("a¹²³⁴", system="descriptive")
    with pytest.raises(merkmal.NativeError):
        merkmal.get_features("a¹²³⁴", system="descriptive")

    # Tokenization keeps the malformed run in one piece, so the tokenizer and
    # the recognizer agree about what was rejected.
    assert merkmal.segment_ipa("a¹²³⁴") == ["a", "¹²³⁴"]

    # One, two, and three levels stay accepted.
    for token in ("a¹", "a¹²", "a¹²³"):
        assert merkmal.is_segment(token, system="descriptive"), token


@requires_full_data
def test_valued_systems_report_tone_as_unsupported() -> None:
    """Silently dropping tone made a¹¹ and a⁵⁵ compare equal in these systems."""
    for system in ("pbase-hc", "pbase-jfh", "pbase-spe", "pbase-uftc", "phoible"):
        with pytest.raises(NotImplementedError):
            merkmal.get_features("a³³", system=system)
        with pytest.raises(NotImplementedError):
            merkmal.distance("a¹¹", "a⁵⁵", system=system)


def test_tone_spellings_that_denote_one_segment_are_one_segment() -> None:
    for group in (("a¹", "a¹¹", "a¹¹¹"), ("a³", "a³³", "a³³³"), ("a⁵", "a⁵⁵")):
        for other in group[1:]:
            assert merkmal.distance(group[0], other) == 0.0, (group[0], other)

    # A two-digit contour takes the midpoint of its glide.
    assert "tone-mid-3" in merkmal.get_features("a¹⁵")

    # IPA tone letters are the primary IPA notation and mean the same thing.
    assert merkmal.distance("a˥˥", "a⁵⁵") == 0.0
    assert merkmal.is_segment("a˥˩")
    assert merkmal.segment_ipa("ta˥˩") == ["t", "a", "˥˩"]


def test_ascii_digits_are_tone_only_when_asked() -> None:
    # Romanizations number tone categories with ASCII digits, so neither the
    # tokenizer nor the recognizer reads them as Chao levels.
    assert merkmal.segment_ipa("ji5") == ["j", "i", "5"]
    assert merkmal.segment_ipa_merged("ori3") == ["o", "r", "i", "3"]
    assert not merkmal.is_segment("a1")
    # The explicit conversion does, for 0-5 only.
    assert merkmal.ascii_chao_digits("ma55") == "ma⁵⁵"
    assert merkmal.ascii_chao_digits("ji6 a0") == "ji6 a⁰"
    assert merkmal.segment_ipa_merged(merkmal.ascii_chao_digits("ma55")) == ["m", "a⁵⁵"]


def test_tone_merge_is_linear() -> None:
    # Merging tones is linear in the length of the input: a quadratic walk back
    # over every earlier token of the word would take minutes here.
    n = 20000
    start = time.perf_counter()
    merged = merkmal.segment_ipa_merged("t" * n + " ⁵ t" * n)
    assert time.perf_counter() - start < 10
    assert len(merged) == 3 * n
