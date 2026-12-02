"""Splitting transcriptions into segments."""

from __future__ import annotations

import merkmal
from conftest import requires_native

pytestmark = requires_native


def test_system_aware_tokenizer_agrees_with_the_recognizer() -> None:
    """Orthographic tokenization splits segments the system itself accepts."""
    assert merkmal.segment_ipa("tʃa") == ["t", "ʃ", "a"]
    assert merkmal.system_segment_ipa("tʃa", system="descriptive") == ["tʃ", "a"]
    assert merkmal.segment_ipa("kpa") == ["k", "p", "a"]
    assert merkmal.system_segment_ipa("kpa", system="descriptive") == ["kp", "a"]

    # Tie-bar spelling does not change the token sequence.
    assert merkmal.system_segment_ipa(
        "t͡ʃa", system="descriptive"
    ) == ["t͡ʃ", "a"]

    # A complex segment keeps together when it carries a diacritic, as the
    # recognizer reads it; a real cluster still splits.
    for system in ("distinctive", "descriptive"):
        for token in ("tʃʰ", "tsʰ", "tʃʼ", "tɕʰ", "tsː", "dʒʱ", "kpʷ", "ndʷ"):
            assert merkmal.system_segment_ipa(token + "a", system=system) == [token, "a"], token
            assert merkmal.is_segment(token, system=system), token
        assert merkmal.system_segment_ipa("ptʰa", system=system) == ["p", "tʰ", "a"]

    # Total over its input in every system: a valued system that cannot read a
    # tone-bearing vowel leaves the tone as its own token.
    if merkmal.DATA_PROFILE == "full":
        for system in ("phoible", "pbase-spe"):
            assert merkmal.system_segment_ipa("ma⁵⁵", system=system) == ["m", "a", "⁵⁵"]

    # A standalone tone remains its own autosegment. Association is a
    # prosodic analysis the segment tokenizer does not infer.
    assert merkmal.system_segment_ipa("tʰoŋ⁵⁵", system="descriptive") == ["tʰ", "o", "ŋ", "⁵⁵"]
    assert merkmal.system_segment_ipa("papa", system="descriptive") == ["p", "a", "p", "a"]

    # Every emitted token that the system recognizes passes its own predicate.
    for token in merkmal.system_segment_ipa("aːi³³ka", system="descriptive"):
        assert merkmal.is_segment(token, system="descriptive"), token

    # Unrecognized input is passed through rather than dropped.
    assert merkmal.system_segment_ipa("xyz", system="descriptive") == ["x", "y", "z"]

    # The legacy tokenizer is unchanged: it is a separate, documented policy.
    assert merkmal.segment_ipa("t͡ʃa") == ["t͡ʃ", "a"]


def test_a_stress_mark_ends_a_token() -> None:
    # A stress mark marks the syllable, so inside a word it does not attach,
    # as a modifier letter would, to the segment before it ("aˈ").
    for text in ("paˈta", "paˌta", "ˈpata"):
        assert merkmal.segment_ipa(text) == ["p", "a", "t", "a"]
        assert merkmal.system_segment_ipa(text, system="distinctive") == ["p", "a", "t", "a"]


def test_system_tokenizer_respects_spaces_and_marks() -> None:
    seg = lambda text: merkmal.system_segment_ipa(text, system="distinctive")  # noqa: E731
    # A space the caller wrote is a boundary, as in a CLDF Segments column.
    assert seg("t s a") == ["t", "s", "a"]
    assert seg("a m b a") == ["a", "m", "b", "a"]
    assert seg("tsa") == ["ts", "a"]
    # A mark belongs to the letter it follows: an aspirated, unreleased or long
    # stop before a fricative is not an affricate.
    assert seg("kʰætʰs") == ["kʰ", "æ", "tʰ", "s"]
    assert seg("at̚sa") == ["a", "t̚", "s", "a"]
    assert seg("akːpa") == ["a", "kː", "p", "a"]
    # Marks after the last letter still merge.
    assert seg("tʃʰa") == ["tʃʰ", "a"]
    assert seg("kpʷa") == ["kpʷ", "a"]
    # A prefix modifier between a vowel and a consonant belongs to the
    # consonant: prenasalization and pre-aspiration are normally medial.
    assert seg("aⁿda") == ["a", "ⁿd", "a"]
    assert seg("aʰta") == ["a", "ʰt", "a"]
    assert seg("tʰa") == ["tʰ", "a"]


def test_tabs_and_newlines_separate_tokens() -> None:
    # They came out as tokens of their own.
    assert merkmal.segment_ipa("pa\tta\n") == ["p", "a", "t", "a"]
    assert merkmal.system_segment_ipa("t\ts\na", system="distinctive") == ["t", "s", "a"]
