"""The CLTS-based inventories follow CLTS v2.3.1's spellings, and the older ones
still read as the same segments (tools/rebuild_clts_inventory.py)."""

from __future__ import annotations

import math

import merkmal
import pytest

# The spellings that CLTS v1.4.1 gave rows which v2.3.1 respells (diacritics
# in canonical order, ʼ for ’, ɹ̪ for ð̞). Recorded when the CLTS-based
# inventories moved to v2.3.1; a source written with the older spelling must
# still read as the same segment.
RESPELLINGS = [
    ('dz̪ʰˠ', 'dz̪ˠʰ'),
    ('dz̪ʰˤ', 'dz̪ˤʰ'),
    ('dz̪ʱˠ', 'dz̪ˠʱ'),
    ('dz̪ʱˤ', 'dz̪ˤʱ'),
    ('dz̪ʷʰˠ', 'dz̪ʷˠʰ'),
    ('dz̪ʷʰˤ', 'dz̪ʷˤʰ'),
    ('d̪ʰˠ', 'd̪ˠʰ'),
    ('d̪ʰˤ', 'd̪ˤʰ'),
    ('d̪ʱˠ', 'd̪ˠʱ'),
    ('d̪ʱˤ', 'd̪ˤʱ'),
    ('d̪ʷʰˠ', 'd̪ʷˠʰ'),
    ('d̪ʷʰˤ', 'd̪ʷˤʰ'),
    ('l̪ʱˠ', 'l̪ˠʱ'),
    ('l̪ʱˤ', 'l̪ˤʱ'),
    ('l̪’', 'l̪ʼ'),
    ('n̪ʱˠ', 'n̪ˠʱ'),
    ('n̪ʱˤ', 'n̪ˤʱ'),
    ('n̪’', 'n̪ʼ'),
    ('r̪ʱˠ', 'r̪ˠʱ'),
    ('r̪ʱˤ', 'r̪ˤʱ'),
    ('s̪ʰˠ', 's̪ˠʰ'),
    ('s̪ʰˤ', 's̪ˤʰ'),
    ('s̪ʷʰˠ', 's̪ʷˠʰ'),
    ('s̪ʷʰˤ', 's̪ʷˤʰ'),
    ('s̪’ʲ', 's̪ʼʲ'),
    ('s̪’ʷ', 's̪ʼʷ'),
    ('s̪’ʷˤ', 's̪ʼʷˤ'),
    ('s̪’ː', 's̪ʼː'),
    ('s̪’ˤ', 's̪ʼˤ'),
    ('ts̪ʷʰˠ', 'ts̪ʷˠʰ'),
    ('ts̪ʷʰˤ', 'ts̪ʷˤʰ'),
    ('ts̪’ʲ', 'ts̪ʼʲ'),
    ('ts̪’ʲʷ', 'ts̪ʼʲʷ'),
    ('ts̪’ʷ', 'ts̪ʼʷ'),
    ('ts̪’ʷˤ', 'ts̪ʼʷˤ'),
    ('ts̪’ː', 'ts̪ʼː'),
    ('ts̪’ˤ', 'ts̪ʼˤ'),
    ('tɬ̪ʰˠ', 'tɬ̪ˠʰ'),
    ('tɬ̪ʰˤ', 'tɬ̪ˤʰ'),
    ('tɬ̪ʷʰˠ', 'tɬ̪ʷˠʰ'),
    ('tɬ̪ʷʰˤ', 'tɬ̪ʷˤʰ'),
    ('tɬ̪’ʲ', 'tɬ̪ʼʲ'),
    ('tɬ̪’ʷ', 'tɬ̪ʼʷ'),
    ('tɬ̪’ʷˤ', 'tɬ̪ʼʷˤ'),
    ('tɬ̪’ː', 'tɬ̪ʼː'),
    ('tɬ̪’ˤ', 'tɬ̪ʼˤ'),
    ('t̪ʰʲ', 't̪ʲʰ'),
    ('t̪ʰˠ', 't̪ˠʰ'),
    ('t̪ʰˤ', 't̪ˤʰ'),
    ('t̪ʷʰˠ', 't̪ʷˠʰ'),
    ('t̪ʷʰˤ', 't̪ʷˤʰ'),
    ('t̪’ʲ', 't̪ʼʲ'),
    ('t̪’ʲʷ', 't̪ʼʲʷ'),
    ('t̪’ʷ', 't̪ʼʷ'),
    ('t̪’ʷˤ', 't̪ʼʷˤ'),
    ('t̪’ː', 't̪ʼː'),
    ('t̪’ˤ', 't̪ʼˤ'),
    ('z̪ʱˠ', 'z̪ˠʱ'),
    ('z̪ʱˤ', 'z̪ˤʱ'),
    ('ð̞', 'ɹ̪'),
    ('ð̞ʲ', 'ɹ̪ʲ'),
    ('ɬ̪ʰˠ', 'ɬ̪ˠʰ'),
    ('ɬ̪ʰˤ', 'ɬ̪ˤʰ'),
    ('ɬ̪ʷʰˠ', 'ɬ̪ʷˠʰ'),
    ('ɬ̪ʷʰˤ', 'ɬ̪ʷˤʰ'),
    ('ɬ̪’ʲ', 'ɬ̪ʼʲ'),
    ('ɬ̪’ʷ', 'ɬ̪ʼʷ'),
    ('ɬ̪’ʷˤ', 'ɬ̪ʼʷˤ'),
    ('ɬ̪’ː', 'ɬ̪ʼː'),
    ('ɬ̪’ˤ', 'ɬ̪ʼˤ'),
]


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
@pytest.mark.parametrize(("old", "new"), RESPELLINGS)
def test_an_older_clts_spelling_reads_as_its_row(system: str, old: str, new: str) -> None:
    assert new in merkmal.inventory(system=system)
    assert merkmal.is_segment(old, system=system)
    assert merkmal.distance(old, new, system=system) == 0.0


def test_upstream_corrections_are_taken() -> None:
    # v2.3.1 places the lateral clicks at the alveolar ridge and makes ts̪ʰ a
    # sibilant, as its unaspirated counterpart already was.
    assert "alveolar" in merkmal.get_features("ǁ")
    assert "sibilant" in merkmal.get_features("ts̪ʰ")
    assert merkmal.distance("ǁ", "ǃ") < merkmal.distance("ǁ", "ǀ")


def test_merkmal_divergences_are_kept() -> None:
    assert "sibilant" not in merkmal.get_features("ç")
    assert "nasal-click" not in merkmal.get_features("ⁿgǃ")


def test_friction_is_named_as_upstream_names_it() -> None:
    assert "with-friction" in merkmal.get_features("ɿ")


# CLTS v2.3.1 base sounds that merkmal 0.13.0 could not read, one or more of
# each kind: lenis (◌͉) and friction (◌͓) are diacritics; whistled sibilants,
# raised fricatives and the dotted retroflex letters are table rows.
NEW_IN_CLTS_2 = [
    "k͉", "ʃ͉", "tʃ͉", "b͉", "m͉", "ˀb͉", "p͉ʲ", "k͉ʷ",
    "h͓", "i͓",
    "s̫", "z̫", "ts̫", "dz̫", "ʃ̫", "ʒ̫", "t̠ʃ̫", "d̠ʒ̫",
    "ɹ̠̊˔", "ɹ̠˔", "tɹ̠̊˔", "dɹ̠˔", "ṛ", "ɺ̣", "ɺ̪̪",
]


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
@pytest.mark.parametrize("grapheme", NEW_IN_CLTS_2)
def test_clts_2_base_sounds_are_read(system: str, grapheme: str) -> None:
    assert merkmal.is_segment(grapheme, system=system)


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_whistling_is_a_smaller_step_than_sibilance(system: str) -> None:
    d = merkmal.distance
    assert {"sibilant", "whistled"} <= merkmal.get_features("ʃ̫", system=system)
    assert 0 < d("ʃ̫", "ʃ", system=system) < d("ʃ", "s", system=system)
    assert d("ʃ̫", "ʃ", system=system) == d("s̫", "s", system=system)


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_lenis_and_fortis_are_opposite_poles(system: str) -> None:
    d = merkmal.distance
    assert "weak" in merkmal.get_features("k͉", system=system)
    assert 0 < d("k͉", "k", system=system) == d("k͈", "k", system=system)
    assert d("k͉", "k͈", system=system) > d("k͉", "k", system=system)


def test_a_raised_approximant_is_the_fricative_upstream_names() -> None:
    assert "fricative" in merkmal.get_features("ɹ̠̊˔")
    assert merkmal.distance("ɹ̠̊˔", "ʃ") < merkmal.distance("ɹ̠̊˔", "ɹ")


PLACEHOLDERS = ["Ø", "Ø̥", "Ø̬", "Øʷ", "Øʲ", "Øˠ"]


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
@pytest.mark.parametrize("grapheme", PLACEHOLDERS)
def test_placeholders_are_read(system: str, grapheme: str) -> None:
    assert merkmal.is_segment(grapheme, system=system)


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_a_placeholder_compares_as_an_abstract_segment(system: str) -> None:
    """Ø̥ is a voiceless consonant of unknown place and manner: a point score
    over what is known, with low coverage, and exact bounds over every
    consonant it could be."""
    near = merkmal.distance_with_coverage("Ø̥", "p", system=system)
    assert near.score == 0.0 and 0.0 < near.coverage < 0.5
    assert merkmal.distance("Ø̥", "b", system=system) > 0.0  # voicing is known
    assert merkmal.distance("Ø̥", "p", system=system) == merkmal.distance("p", "Ø̥", system=system)
    bounds = merkmal.AbstractSegment.from_grapheme("Ø̥", system=system).compare(
        merkmal.AbstractSegment.from_grapheme("p", system=system)
    )
    assert bounds.minimum == 0.0 < bounds.maximum
    vowel = merkmal.AbstractSegment.from_grapheme("Ø̥", system=system).compare(
        merkmal.AbstractSegment.from_grapheme("a", system=system)
    )
    assert vowel.minimum > 0.0  # a consonant, whatever else it is


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_a_placeholder_is_compatible_but_never_a_completion(system: str) -> None:
    seg = merkmal.AbstractSegment.from_grapheme("Ø̥", system=system)
    assert seg.compatible("p") and seg.compatible("s") and not seg.compatible("b")
    listed = merkmal.AbstractSegment.from_grapheme("p", system=system).compatible_graphemes()
    assert not set(PLACEHOLDERS) & set(listed)


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_a_placeholder_vector_leaves_the_unknown_open(system: str) -> None:
    labels = merkmal.vector_labels(system=system)
    vector = dict(zip(labels, merkmal.feature_vector("Ø̥", system=system), strict=True))
    assert math.isnan(vector["continuant"]) and vector["voice"] == -1.0
    assert not any(math.isnan(v) for v in merkmal.feature_vector("p", system=system))


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_doubled_placeholder_scores_as_long_placeholder(system: str) -> None:
    assert merkmal.distance_with_coverage("ØØ", "p", system=system) == (
        merkmal.distance_with_coverage("Øː", "p", system=system)
    )
    assert merkmal.distance_with_coverage("ØØ", "Ø", system=system) == (
        merkmal.distance_with_coverage("Øː", "Ø", system=system)
    )


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_stress_only_input_normalizes_empty_without_overread(system: str) -> None:
    assert not merkmal.is_segment("ˈ", system=system)
    assert merkmal.diagnose("ˈ", system=system)["ok"] is False
