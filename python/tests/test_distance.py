"""Distances: scorers, coverage, weight presets and the ordering of contrasts."""

from __future__ import annotations

import math
from pathlib import Path

import merkmal
import pytest
from conftest import CHECKOUT, requires_checkout, requires_full_data, requires_native

pytestmark = requires_native


@requires_full_data
def test_native_distance_matches_golden_probe() -> None:
    # The default is `descriptive`, which scores through the geometry tree.
    # Naming the system keeps each probe pinned to a value rather than to
    # whatever the default is.
    assert merkmal.DEFAULT_SYSTEM == "descriptive"
    assert merkmal.distance("p", "b") == merkmal.distance("p", "b", system="descriptive")
    assert math.isclose(merkmal.distance("p", "b", system="distinctive"), 0.125, abs_tol=1e-10)
    assert math.isclose(
        merkmal.distance("p", "b", system="descriptive"), 0.1428571429, abs_tol=1e-10
    )
    assert math.isclose(
        merkmal.distance("p", "b", system="phoible"),
        # PHOIBLE's `0` ("this feature does not apply") is not compared; read
        # as `-` it would make /p/ and /b/ agree on dimensions neither has.
        0.0405405405,
        abs_tol=1e-10,
    )
    assert merkmal.feature_distance("voiced", "voiceless") == 2
    # The tree distance is defined over the tree only, and says so rather than
    # return a sentinel that would look like a real distance. Tone levels are
    # positions on an ordered scale, and place labels are mapped to
    # the Place node rather than being leaves under it, so neither has a path.
    for a, b in (("tone-onset-1", "tone-offset-1"), ("bilabial", "velar")):
        with pytest.raises(ValueError, match="no path in the geometry tree"):
            merkmal.feature_distance(a, b)
    assert math.isclose(
        merkmal.distance("p", "b", system="distinctive", node_weights="flat"),
        1.0 / 7.0,
        abs_tol=1e-10,
    )
    assert merkmal.distance("ai", "ai", system="descriptive") == 0.0
    assert merkmal.distance("ai", "a", system="descriptive") < merkmal.distance(
        "ai", "i", system="descriptive"
    )
    assert 0.0 < merkmal.distance("ai", "au", system="descriptive") < 1.0
    assert math.isfinite(merkmal.distance("ai³³", "aːi³³", system="descriptive"))


def test_feature_distance_takes_no_system() -> None:
    """It is a property of the compiled geometry, which every system shares.

    Accepting the argument would suggest that a caller asking for phoible gets
    something other than the one geometry's numbers.
    """
    with pytest.raises(TypeError):
        merkmal.feature_distance("voiced", "voiceless", system="phoible")  # type: ignore[call-arg]


@requires_full_data
def test_coverage_separates_identical_from_incomparable() -> None:
    """A valued 0.0 means either "the same" or "nothing to compare", and the
    comparability says which; a tone against a segment is neither."""
    # PHOIBLE's tone rows have a value only on `tone`, so a tone and a segment
    # share no dimension. They are on different tiers, as in the categorical
    # systems: the declared cross-tier cost, not 0.0.
    score, coverage, why = merkmal.distance_with_coverage("˦˨", "d", system="phoible")
    assert (score, coverage, why) == (1.0, 0.0, "cross-tier")
    assert merkmal.distance_with_coverage("˦˨", "d", system="phoible").distance == score
    assert not hasattr(merkmal, "compatibility_dissimilarity")

    # Two segments can also share no dimension: nothing was compared.
    score, coverage, why = merkmal.distance_with_coverage("ae̯", "ɹ̪̹̩", system="phoible")
    assert (score, coverage, why) == (0.0, 0.0, "no-shared-dimension")

    # Genuinely indistinguishable is a different thing, and looks different:
    # P-base UFTC gives /e/ and /i/ the same value on every dimension it defines.
    score, coverage, why = merkmal.distance_with_coverage("e", "i", system="pbase-uftc")
    assert score == 0.0
    assert coverage > 0.5
    assert why == "ok"  # compared, and genuinely indistinguishable

    # A segment against itself is covered on the dimensions it actually has,
    # which is not all of them: PHOIBLE leaves 11 of /p/'s 38 cells at `.`.
    # Coverage is relative to the system's declared dimensions, not to the
    # segment, so it is below 1.0 whenever the segment has a gap.
    score, coverage, why = merkmal.distance_with_coverage("p", "p", system="phoible")
    assert score == 0.0
    assert math.isclose(coverage, 27 / 38)
    assert why == "ok"

    # Asking for no coverage takes the shortcut instead, and the score agrees.
    assert merkmal.distance("p", "p", system="phoible") == 0.0

    # Categorical systems score over the union of what either segment specifies;
    # coverage is the share of declared dimensions that were compared.
    score, coverage, _why = merkmal.distance_with_coverage("p", "b", system="descriptive")
    assert 0.0 < coverage <= 1.0  # the share of declared dimensions compared
    assert math.isclose(score, merkmal.distance("p", "b", system="descriptive"))

    # Clusters too: a diphthong pair is measured, not reported as sharing
    # nothing, and the distance is the one distance() gives.
    for a, b in [("ai", "au"), ("ai", "a"), ("aiu", "ai")]:
        score, coverage, why = merkmal.distance_with_coverage(a, b, system="descriptive")
        assert 0.0 < coverage <= 1.0, (a, b)
        assert why == "ok", (a, b)
        assert score == merkmal.distance(a, b, system="descriptive"), (a, b)


@requires_full_data
def test_fixed_space_distance_is_distinct_from_compatibility_score() -> None:
    value = merkmal.fixed_space_distance("p", "b", system="phoible")
    assert value > 0.0
    assert value == merkmal.fixed_space_distance("b", "p", system="phoible")
    comparison = merkmal.distance_with_coverage("ae̯", "ɹ̪̹̩", system="phoible")
    assert comparison.comparability == "no-shared-dimension"


def test_sound_distance_refuses_unknown_labels() -> None:
    """A label the geometry does not know is an error, not a missing value.

    Scoring `foo` or `-voice` like the empty set would let a typo or a signed
    label pass as a measurement.
    """
    p = sorted(merkmal.get_features("p", system="descriptive"))
    for bad in (["consonant", "foo"], ["consonant", "-voice"]):
        with pytest.raises(ValueError, match="unknown to the geometry"):
            merkmal.sound_distance(bad, p)
        with pytest.raises(ValueError, match="unknown to the geometry"):
            merkmal.sound_distance(p, bad)
    assert merkmal.sound_distance([], p) > 0.0


def test_sound_distance_scores_bare_feature_sets() -> None:
    """The one scorer reachable without a system, a registry, or a grapheme.

    It is what produces the geometry fixtures, so it has to be callable from
    here; it was public C API that the wrapper did not expose.
    """
    p = ["consonant", "voiceless", "bilabial", "stop"]
    b = ["consonant", "voiced", "bilabial", "stop"]
    a = ["vowel", "open", "front", "unrounded"]

    assert merkmal.sound_distance(p, p) == 0.0
    assert 0.0 < merkmal.sound_distance(p, b) < merkmal.sound_distance(p, a)
    # Fed a segment's own features, it agrees with the segment scorer -- for a
    # system that scores through the geometry. The named sets above are
    # deliberately minimal and do not carry the features the generator derives,
    # so they score differently, which is the point of keeping them as data
    # rather than as inventory rows.
    assert math.isclose(
        merkmal.sound_distance(
            sorted(merkmal.get_features("p", system="descriptive")),
            sorted(merkmal.get_features("b", system="descriptive")),
        ),
        merkmal.distance("p", "b", system="descriptive"),
        abs_tol=1e-12,
    )
    # It does *not* agree with `distinctive`, which scores through its own
    # scalar_dimensions: two scorers, two answers, and a caller feeding
    # `distinctive` features into sound_distance gets the geometry's number
    # rather than the one `distance` would give. Asserted so that the
    # divergence is a stated property rather than a surprise. (The default,
    # `descriptive`, is a geometry system and agrees.)
    assert not math.isclose(
        merkmal.sound_distance(
            sorted(merkmal.get_features("p", system="distinctive")),
            sorted(merkmal.get_features("b", system="distinctive")),
        ),
        merkmal.distance("p", "b", system="distinctive"),
        abs_tol=1e-12,
    )
    assert merkmal.sound_distance(p, b, node_weights="flat") != merkmal.sound_distance(p, b)
    with pytest.raises(ValueError, match="unknown weight preset 'no-such-preset'; valid presets"):
        merkmal.sound_distance(p, b, node_weights="no-such-preset")
    with pytest.raises(TypeError):
        merkmal.sound_distance([1], b)  # type: ignore[list-item]


@requires_checkout
def test_geometry_cases_cover_every_fixture_row() -> None:
    """The fixtures name feature sets; the case file has to define them all.

    Producer and consumer read the same file, so a row naming a set nobody
    defines is a broken fixture, not a silent skip.
    """
    golden = Path(__file__).resolve().parents[2] / "tests" / "golden"
    cases = {
        line.split("\t")[0]
        for line in (golden / "geometry_cases.tsv").read_text(encoding="utf-8").splitlines()[1:]
        if line
    }
    assert cases

    for name, weighted in (
        ("geometry_sound_distances.tsv", False),
        ("geometry_weighted_distances.tsv", True),
    ):
        rows = (golden / name).read_text(encoding="utf-8").splitlines()[1:]
        for row in rows:
            if not row:
                continue
            fields = row.split("\t")
            a, b = (fields[1], fields[2]) if weighted else (fields[0], fields[1])
            assert a in cases, f"{name}: {a} is not in geometry_cases.tsv"
            assert b in cases, f"{name}: {b} is not in geometry_cases.tsv"


def test_curated_contrast_suite_is_preserved() -> None:
    """Every one of these contrasts scores above zero.

    The labels involved (devoiced, apical/laminal, unreleased, the length
    series, the secondary articulations, major class) each reach a geometry
    node, so each moves the distance.
    """
    contrasts = [
        ("p", "p̥", "phonation: devoiced"),
        ("t", "t̺", "coronal: apical"),
        ("t", "t̻", "coronal: laminal"),
        ("k", "k̚", "release: unreleased"),
        ("y", "yːː", "quantity: ultra-long"),
        ("a", "ă", "quantity: ultra-short"),
        ("k", "kˠ", "secondary: velarized"),
        ("a", "a̠", "place: retracted"),
        ("a", "a̝", "place: raised"),
        ("o", "o̜", "rounding: less-rounded"),
    ]
    for a, b, label in contrasts:
        for system in ("descriptive", "distinctive"):
            assert merkmal.distance(a, b, system=system) > 0.0, f"{label} in {system}"


def test_major_class_dominates_within_class_differences() -> None:
    """A consonant-vowel difference should outweigh any consonant-consonant one.

    Before major class reached the score, p~s (0.70) was almost as far apart as
    p~a (0.68), which is not a defensible ordering for any use of the number.
    """
    across = merkmal.distance("p", "a", system="descriptive")
    for a, b in (("p", "b"), ("p", "t"), ("p", "k"), ("p", "s"), ("t", "s")):
        assert merkmal.distance(a, b, system="descriptive") < across
    for a, b in (("a", "i"), ("a", "u"), ("i", "u")):
        assert merkmal.distance(a, b, system="descriptive") < across


@requires_full_data
def test_valued_scorer_is_documented_as_nonmetric() -> None:
    """Guards the README's claim rather than the implementation.

    The valued scorer compares only dimensions where both segments carry a
    parseable value, so the denominator varies by pair. That is a deliberate
    (documented) choice, but it means the result is not a metric, and this test
    fails loudly if someone starts describing it as one.
    """
    a, b, c = "ðˠ", "mʲ", "d̪ʲ"
    direct = merkmal.distance(a, b, system="pbase-hc")
    via = (
        merkmal.distance(a, c, system="pbase-hc")
        + merkmal.distance(c, b, system="pbase-hc")
    )
    assert direct > via, "the triangle inequality holds here; update the README claim"


def test_ordered_properties_score_by_distance_not_mismatch() -> None:
    """Vowel height, backness, duration and tone are ordered, not privative.

    Encoded as independent flags, /i/ scored further from /e/ than from /a/, a
    half-long vowel was further from a long one than a plain vowel was, and the
    two-bit Chao code made levels 2 and 4 as far apart as 1 and 5.
    """
    d = merkmal.distance

    # Height: monotone along close > close-mid > open-mid > open.
    assert d("i", "e") < d("i", "ɛ") < d("i", "a")
    assert d("e", "ɛ") < d("e", "a")

    # Backness: monotone along front > central > back.
    assert d("i", "ɨ") < d("i", "u")

    # Duration: ultra-short < short < half-long < long < ultra-long.
    assert d("a", "aˑ") < d("a", "aː") < d("a", "aːː")
    assert d("aˑ", "aː") < d("a", "aː")
    assert d("aː", "aːː") > 0.0

    # Tone: cost proportional to the difference in Chao level.
    tone = {"node_weights": "tone-only"}
    assert (
        d("a¹¹", "a²²", **tone)
        < d("a¹¹", "a³³", **tone)
        < d("a¹¹", "a⁴⁴", **tone)
        < d("a¹¹", "a⁵⁵", **tone)
    )
    assert d("a²²", "a⁴⁴", **tone) < d("a¹¹", "a⁵⁵", **tone)


def test_manner_and_place_distinctions_are_not_one_boolean() -> None:
    """`sonorant`, `continuant`, `anterior` and `distributed` are derived.

    No inventory name states them; without them every manner distinction would
    cost the same, and a click would be equidistant from a velar and a coronal
    stop.
    """
    features = merkmal.get_features("p")
    assert {"consonantal", "obstruent", "non-continuant"} <= features
    assert "sonorant" in merkmal.get_features("m")
    assert "continuant" in merkmal.get_features("f")
    assert {"anterior", "non-distributed"} <= merkmal.get_features("t")
    assert {"non-anterior", "distributed"} <= merkmal.get_features("ʃ")

    # Manner differences do not all cost the same.
    assert len({round(merkmal.distance("p", x), 10) for x in ("f", "m", "r", "ʔ")}) == 4

    # A click carries its rear closure as its own feature, not as a second place.
    assert merkmal.distance("ǃ", "k") != merkmal.distance("ǃ", "t")


def test_glides_are_close_to_their_vowels() -> None:
    """/w/ scored as far from /u/ as /ʔ/ does from /a/, though w~u and j~i
    alternations are among the most common things in historical phonology."""
    assert "vocoid" in merkmal.get_features("w")
    assert "vocoid" in merkmal.get_features("j")
    assert "consonantal" in merkmal.get_features("l")
    assert merkmal.distance("w", "u") < merkmal.distance("ʔ", "a")
    assert merkmal.distance("j", "i") < merkmal.distance("ʔ", "a")


def test_presets_drop_only_what_they_name() -> None:
    """`segmental` zeroed the whole Prosodic node, so it silently discarded
    nasalisation and ejectivity -- phonemic contrasts -- along with length."""
    assert merkmal.distance("a", "aː", node_weights="segmental") == 0.0
    assert merkmal.distance("a", "a³³", node_weights="segmental") == 0.0
    assert merkmal.distance("a", "ã", node_weights="segmental") > 0.0
    assert merkmal.distance("k", "kʼ", node_weights="segmental") > 0.0
    assert merkmal.distance("t", "tʲ", node_weights="segmental") > 0.0
    assert merkmal.distance("a", "aː", node_weights="ignore-length") == 0.0


def test_coverage_reports_a_pair_that_shares_nothing() -> None:
    # Duration is compared only when a segment marks it, so a pair of
    # unrelated labels shares no dimension rather than coming back as 0.0 with
    # coverage 1.0 and comparability ok.
    registry = merkmal.Registry()
    registry.add_model_text(
        "@model unrelated\n@type categorical\n@validation permissive\n"
        "grapheme X foo\ngrapheme Y bar\n"
    )
    result = registry.distance_with_coverage("X", "Y", system="unrelated")
    assert result.coverage == 0.0
    assert result.comparability == "no-shared-dimension"
    # One difference and nothing else is the whole of the comparison.
    assert merkmal.sound_distance(["voiced"], ["voiceless"]) == 1.0
    # Length is still compared when one side marks it.
    assert merkmal.distance("a", "aː") > 0.0


def test_only_null_is_the_default_weight_preset() -> None:
    # "" and "None" are refused, so a name built from a missing value does not
    # silently become the default.
    for name in ("", "None"):
        with pytest.raises(ValueError):
            merkmal.distance("a", "e", node_weights=name)
    assert merkmal.distance("a", "e", node_weights=None) == merkmal.distance("a", "e")


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_a_glide_is_near_its_vowel(system: str) -> None:
    """A glide takes the height, backness and rounding of its vowel.

    CLTS describes j, w, ɥ and ɰ as approximant consonants with no vowel
    values, so the vowel scales could not see that j and i agree: j was
    further from i (and from the non-syllabic i̯, often another spelling of
    the same sound) than i is from a. A glide still differs from its vowel in
    the vowel/consonant class and its articulator, which CLTS gives only to
    consonants.
    """
    d = lambda a, b: merkmal.distance(a, b, system=system)  # noqa: E731
    assert d("j", "i") < d("i", "o") and d("j", "i̯") < d("i", "o")
    assert d("w", "u") < d("u", "a") and d("w", "u̯") < d("u", "a")
    assert d("ɰ", "ɯ") < d("ɯ", "a")
    # Still nearer its vowel than its stop, and still apart from its fricative.
    assert d("w", "u") < d("w", "b")
    assert d("j", "i") < d("j", "ɟ")
    assert d("j", "ʝ") > 0.0 and d("w", "β") > 0.0
    # A glide is still a consonant to the class dimension.
    assert d("j", "i") > d("i̯", "i")


@requires_checkout
def test_golden_phonology_relations() -> None:
    """Shared phonological ordering claims checked across C, Python and R."""
    path = CHECKOUT / "tests" / "golden" / "relations.tsv"
    systems = set(merkmal.list_systems())
    checked = 0
    for line in path.read_text(encoding="utf-8").splitlines()[1:]:
        if not line or line.startswith("#"):
            continue
        system, weights_text, a, b, op, c, d, note = line.split("\t")
        if system not in systems:
            continue
        weights = None if weights_text == "-" else weights_text
        lhs = merkmal.distance(a, b, system=system, node_weights=weights)
        rhs = (
            0.0
            if c == "0" and d == "-"
            else merkmal.distance(c, d, system=system, node_weights=weights)
        )
        if op == "<":
            assert lhs < rhs, (system, a, b, op, c, d, note)
        elif op == ">":
            assert lhs > rhs, (system, a, b, op, c, d, note)
        elif op == "=":
            assert abs(lhs - rhs) <= 1e-12, (system, a, b, op, c, d, note)
        elif op == "!=":
            assert abs(lhs - rhs) > 1e-12, (system, a, b, op, c, d, note)
        else:
            raise AssertionError(f"unknown operator: {op}")
        checked += 1
    assert checked > 0


@requires_full_data
def test_distance_matrix_matches_pairwise_distance() -> None:
    segments = ["p", "b", "a", "ai", "ts", "a¹¹"]
    matrix = merkmal.distance_matrix(segments)
    assert [len(row) for row in matrix] == [len(segments)] * len(segments)
    for i, a in enumerate(segments):
        for j, b in enumerate(segments):
            assert matrix[i][j] == merkmal.distance(a, b)
    rect = merkmal.distance_matrix(["p", "t"], ["b", "a", "i"], missing="joint")
    assert rect == [
        [merkmal.distance(a, b, missing="joint") for b in ["b", "a", "i"]] for a in ["p", "t"]
    ]
    assert merkmal.distance_matrix([]) == []


@requires_full_data
def test_distance_matrix_refusals() -> None:
    with pytest.raises(ValueError, match=r"unknown grapheme '@@@' \(segments\[1\]\)"):
        merkmal.distance_matrix(["p", "@@@"])
    with pytest.raises(TypeError):
        merkmal.distance_matrix("pb")  # type: ignore[arg-type]
    with pytest.raises(ValueError):
        merkmal.distance_matrix(["p"], node_weights="no-such-preset")
    # A pair `distance` refuses is NaN in the matrix rather than a failure.
    with pytest.raises(NotImplementedError):
        merkmal.distance("˥", "˩", system="phoible")
    tones = merkmal.distance_matrix(["˥", "˩"], system="phoible")
    assert math.isnan(tones[0][1]) and tones[0][0] == 0.0


@requires_full_data
def test_registry_distance_matrix() -> None:
    registry = merkmal.Registry()
    assert registry.distance_matrix(["p", "b"]) == merkmal.distance_matrix(["p", "b"])
