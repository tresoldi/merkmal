"""Tests for the native C-backed top-level wrapper slice."""

from __future__ import annotations

import hashlib
import math
import time
from pathlib import Path

import merkmal
import pytest
from merkmal.cli import main

pytestmark = pytest.mark.skipif(
    getattr(merkmal, "_native", None) is None,
    reason="native extension is not built",
)

# The cc-by data profile (MERKMAL_DATA_PROFILE=cc-by) carries descriptive and distinctive
# only. Tests that need PHOIBLE or P-base are skipped there and nowhere else.
requires_full_data = pytest.mark.skipif(
    merkmal.DATA_PROFILE != "full",
    reason="needs the PHOIBLE and P-base tables, absent from the cc-by profile",
)

# Some tests read the repository's source data and fixtures (data/, tests/golden/).
# The source distribution ships the tests without those files, so there these
# tests are skipped rather than failed; in a checkout they always run.
_CHECKOUT = Path(__file__).resolve().parents[2]
requires_checkout = pytest.mark.skipif(
    not ((_CHECKOUT / "data" / "models").is_dir() and (_CHECKOUT / "tests" / "golden").is_dir()),
    reason="reads data/ and tests/golden/ from a repository checkout",
)


def test_native_lists_expanded_systems() -> None:
    systems = merkmal.list_systems()
    if merkmal.DATA_PROFILE == "cc-by":
        assert systems == ["descriptive", "distinctive"]
        return
    assert merkmal.DATA_PROFILE == "full"
    assert systems == sorted(
        [
            "descriptive",
            "distinctive",
            "pbase-hc",
            "pbase-jfh",
            "pbase-spe",
            "pbase-uftc",
            "phoible",
        ]
    )


@requires_full_data
def test_semantic_fingerprint_is_auditable_and_stable() -> None:
    payload, digest = merkmal.system_fingerprint(system="descriptive")

    assert payload.startswith("schema=merkmal-system-fingerprint-v2\n")
    assert "system=descriptive\n" in payload
    # The code's own version: a change that moves results without touching
    # the data still moves the fingerprint.
    assert payload.splitlines()[-1] == "behavior_version=6"
    assert len(digest) == 64
    assert set(digest) <= set("0123456789abcdef")
    assert digest == hashlib.sha256(payload.encode("utf-8")).hexdigest()
    assert digest == merkmal.system_fingerprint(system="descriptive")[1]
    assert digest != merkmal.system_fingerprint(system="phoible")[1]

    registry = merkmal.Registry()
    registry.add_model_text(
        "@model fingerprint-toy\n@type categorical\n"
        "grapheme X consonant voiceless bilabial stop\n"
    )
    runtime_payload, runtime_digest = registry.system_fingerprint(system="fingerprint-toy")
    assert "model_version=runtime-model-v1\n" in runtime_payload
    assert len(runtime_digest) == 64


def test_package_version_is_the_linked_library_version() -> None:
    # Four files spell the version (CMakeLists.txt, merkmal.h, pyproject.toml,
    # __init__.py). The C smoke test holds the first two together; this holds
    # the package to the library it actually loaded.
    assert merkmal.__version__ == merkmal._native.LIBRARY_VERSION
    assert merkmal.DATA_PROFILE in {"full", "cc-by"}
    assert merkmal.UNICODE_VERSION.count(".") == 2


def test_native_wrapper_surface_is_small() -> None:
    assert "load_model" not in merkmal.__all__
    assert not hasattr(merkmal, "CategoricalEngine")
    assert "Registry" in merkmal.__all__


@requires_full_data
def test_native_features_and_validity() -> None:
    # `consonantal`, `obstruent` and `non-continuant` are derived by the
    # generator: the inventory NAME never says them, so the geometry leaves for
    # them used to be decorative and every manner distinction cost the same.
    assert merkmal.get_features("p") == frozenset(
        {"bilabial", "consonant", "consonantal", "labial", "non-continuant",
         "obstruent", "stop", "voiceless"}
    )
    assert "syllabic=+" in merkmal.get_features("a", system="phoible")
    assert "aspirated" in merkmal.get_features("pʰ")
    assert "affricate" in merkmal.get_features("t͡ʃ")
    assert "spreadGlottis=+" in merkmal.get_features("bʰ", system="phoible")
    assert merkmal.is_segment("t͡ʃ")
    assert not merkmal.is_segment("not-ipa")
    assert not merkmal.is_segment("<?>", system="descriptive")
    with pytest.raises(merkmal.SourceMarkerError):
        merkmal.get_features("<?>", system="descriptive")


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

    # Chao level 3 is a positive mid specification. It used to produce no
    # features at all, which made a mid-tone vowel indistinguishable from a
    # toneless one; both the presence flag and the level are now explicit.
    features_33 = merkmal.get_features("a³³", system="descriptive")
    assert "vowel" in features_33
    assert "tone-present" in features_33
    assert {"tone-onset-3", "tone-mid-3", "tone-offset-3"} <= features_33
    assert features_33 != merkmal.get_features("a", system="descriptive")
    assert merkmal.distance("a", "a³³", system="descriptive") > 0.0


def test_native_descriptive_broadened_source_tokens() -> None:
    positive = [
        "ai",
        "au",
        "ei",
        "aːi",
        "iau",
        "ai³³",
        "aːi³³",
        "ɐu³³",
        "əi³¹",
        "ɛï",
        "ɛï³³",
        "ɛï³¹",
        "ɛï³⁵",
        "ɛï⁴⁵",
        "ɛï⁴⁵³",
        "ᵐb",
        "ⁿd",
        "ⁿdʳ",
        "ɡb",
        "gb",
        "kp",
        "kpʷ",
        "kx",
        "gɣ",
        "kɣ",
        "tʂ",
        "tʂʰ",
        "ŋ̀",
        "m̀",
        "ä",
        "ă",
        "ç",
        "ḭ",
        "ṳ",
        "ṵ",
        "ṵː",
        "ṽ",
        "ñ",
        "ń",
        "ỹ",
        "kw",
        "gw",
        "ŋg",
        "kk",
        "ll",
        "tt",
        "nn",
        "pp",
        # Precomposed tone-marked vowels. These were rejected while their
        # canonically equivalent NFD spellings were accepted, and
        # merkmal.normalize() returns the precomposed form.
        "ě",
        "ǎ",
        "ý",
        "ǐ",
        "ǒ",
        "ǔ",
        # The two most frequent NC sequences in the world's languages, which a
        # two-item blocklist rejected while accepting mp, nt and ŋg.
        "mb",
        "nd",
    ]
    for token in positive:
        assert merkmal.is_segment(token, system="descriptive"), token

    negative = [
        "<?>",
        "<<->>",
        "<<[>>",
        "<<]>>",
        "<<~>>",
        "<</>>",
        "<<.>>",
        "→",
        "+",
        "∼",
        "_",
        "S",
        "T",
        "p³³",
    ]
    for token in negative:
        assert not merkmal.is_segment(token, system="descriptive"), token

    # Bare tone tokens are segments. CLTS writes tone as its own segment, which
    # is how the field's CLDF wordlists spell it; the slash forms resolve
    # because normalization takes the BIPA side of "source/BIPA".
    for token in ["³¹", "³⁵", "⁵⁵", "⁰", "˥˩", "¹/¹", "³/¹"]:
        assert merkmal.is_segment(token, system="descriptive"), token
    assert "tonal-autosegment" in merkmal.get_features("³¹", system="descriptive")
    assert "tone-neutral" in merkmal.get_features("⁰", system="descriptive")
    # Neutral tone is not a pitch level: it must not collapse into one.
    assert merkmal.distance("⁰", "³³", system="descriptive") > 0.0

    # A tone run too long to be a contour, and neutral tone mixed with a pitch
    # level, are recognized shapes with rejected content. The library reports
    # that as a parse error rather than an unknown grapheme, and the difference
    # is the point: it says the token *is* tone and is spelled wrong.
    for token in ["¹²³⁴", "⁰³"]:
        assert not merkmal.is_segment(token, system="descriptive"), token
        with pytest.raises(merkmal.NativeError):
            merkmal.get_features(token, system="descriptive")

    features_ai = merkmal.get_features("ai", system="descriptive")
    assert {
        "vowel",
        "diphthong",
        "n1-open",
        "n2-close",
        "move-height-open-close",
    } <= features_ai
    assert "open" not in features_ai
    assert "close" not in features_ai

    features_long = merkmal.get_features("aːi³³", system="descriptive")
    assert {"diphthong", "n1-long", "tone-present"} <= features_long

    features_tone = merkmal.get_features("əi³¹", system="descriptive")
    assert {"diphthong", "n1-mid", "tone-onset-3", "tone-offset-1"} <= features_tone

    features_precomposed = merkmal.get_features("ɛï³³", system="descriptive")
    assert {
        "vowel",
        "diphthong",
        "n1-open-mid",
        "n2-close",
        "n2-centralized",
    } <= features_precomposed

    features_affricate = merkmal.get_features("kɣ", system="descriptive")
    assert {"consonant", "affricate", "velar"} <= features_affricate
    assert "voiceless" not in features_affricate

    features_labialized = merkmal.get_features("kw", system="descriptive")
    assert {"consonant", "complex", "consonant-cluster"} <= features_labialized
    assert {"n1-velar", "n2-labio-velar"} <= features_labialized

    features_geminate = merkmal.get_features("kk", system="descriptive")
    assert {"consonant", "complex", "consonant-cluster", "geminate"} <= features_geminate

    assert {"consonant", "nasalized"} <= merkmal.get_features("ñ", system="descriptive")
    assert {"vowel", "nasalized"} <= merkmal.get_features("ỹ", system="descriptive")
    assert {"vowel", "creaky"} <= merkmal.get_features("ḭ", system="descriptive")
    assert {"vowel", "breathy"} <= merkmal.get_features("ṳ", system="descriptive")
    assert {"vowel", "creaky"} <= merkmal.get_features("ṵ", system="descriptive")
    assert {"vowel", "creaky", "long"} <= merkmal.get_features("ṵː", system="descriptive")

    features_v_tilde = merkmal.get_features("ṽ", system="descriptive")
    assert {"consonant", "nasalized"} <= features_v_tilde
    assert "vowel" not in features_v_tilde
    assert "voiced" not in features_affricate
    assert "sibilant" not in features_affricate

    features_syllabic = merkmal.get_features("ŋ̀", system="descriptive")
    assert {"syllabic", "tone-onset-2", "tone-offset-2"} <= features_syllabic

    for token in negative:
        with pytest.raises(ValueError):
            merkmal.get_features(token, system="descriptive")


@requires_full_data
def test_native_distance_matches_golden_probe() -> None:
    # The default is `descriptive` since 0.16.0 (`distinctive` before), which
    # scores through the geometry tree. Naming the system keeps each probe
    # pinned to a value rather than to whatever the default is.
    # distinctive: 0.1429 and 0.125 while two segments unmarked for length were
    # compared, and agreed, on duration, which diluted every other difference;
    # then 0.1667 until it gained the glide dimension.
    assert merkmal.DEFAULT_SYSTEM == "descriptive"
    assert merkmal.distance("p", "b") == merkmal.distance("p", "b", system="descriptive")
    assert math.isclose(merkmal.distance("p", "b", system="distinctive"), 0.125, abs_tol=1e-10)
    assert math.isclose(
        merkmal.distance("p", "b", system="descriptive"), 0.1428571429, abs_tol=1e-10
    )
    assert math.isclose(
        merkmal.distance("p", "b", system="phoible"),
        # 0.0366 before the PHOIBLE cells were rebuilt from the pinned upstream
        # table. Reading its `0` -- "this feature does not apply" -- as `-` made
        # /p/ and /b/ agree on dimensions neither has, which shrank the distance.
        # 0.0395 before `long` and `short` moved under Length, whose greater
        # depth gives them less weight.
        0.0405405405,
        abs_tol=1e-10,
    )
    assert merkmal.feature_distance("voiced", "voiceless") == 2
    # The tree distance is defined over the tree only, and now says so rather
    # than writing 999 into an int whose real answers run from 0 to 8. Tone
    # levels are positions on an ordered scale, and place labels are mapped to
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


def test_native_unicode_helpers() -> None:
    assert merkmal.normalize("g") == "ɡ"
    assert merkmal.normalize("sh/ʃ") == "ʃ"
    assert merkmal.normalize("ã") == "ã"
    assert merkmal.normalize("ï") == "ï"
    assert merkmal.normalize("ḭ") == "ḭ"
    assert merkmal.normalize("ṳ") == "ṳ"
    assert merkmal.normalize("ṵ") == "ṵ"
    assert merkmal.normalize("ṽ") == "ṽ"
    assert merkmal.segment_ipa("tʰoŋ⁵⁵") == ["tʰ", "o", "ŋ", "⁵⁵"]
    assert merkmal.segment_ipa_merged("tʰoŋ⁵⁵") == ["tʰ", "o⁵⁵", "ŋ"]
    assert merkmal.merge_tone_digits(["tʰ", "o", "ŋ", "⁵⁵"]) == ["tʰ", "o⁵⁵", "ŋ"]
    # A tone with no syllabic segment before it in its word is kept as a token
    # of its own, which resolves as a tone, rather than dropped.
    assert merkmal.segment_ipa_merged("ŋ²¹") == ["ŋ", "²¹"]
    assert merkmal.segment_ipa_merged("⁵⁵") == ["⁵⁵"]
    assert merkmal.segment_ipa_merged("ka+²¹") == ["k", "a", "+", "²¹"]
    assert merkmal.merge_tone_digits(["ŋ", "²", "¹"]) == ["ŋ", "²¹"]
    # The neutral tone is not bound to a nucleus, so it stays a token of its
    # own, and a pitch tone after it does not join it.
    assert merkmal.segment_ipa_merged("ma⁰") == ["m", "a", "⁰"]
    assert merkmal.merge_tone_digits(["⁰", "⁵"]) == ["⁰", "⁵"]
    assert "tonal-autosegment" in merkmal.get_features("²¹")
    # The syllabic mark above (U+030D) bears a tone like the one below (U+0329).
    assert merkmal.segment_ipa_merged("ŋ̍²¹") == ["ŋ̍²¹"]
    assert merkmal.segment_ipa_merged("m̩⁵⁵") == ["m̩⁵⁵"]
    assert merkmal.segment_ipa("ⁿda") == ["ⁿd", "a"]
    assert merkmal.segment_ipa("n̥a") == ["n̥", "a"]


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


def test_native_runtime_model_derives_untied_complex_only_from_listed_parts() -> None:
    registry = merkmal.Registry()
    registry.add_model_text(
        "@model only_t\n@type categorical\ngrapheme t consonant voiceless alveolar stop\n"
    )
    # Neither ʃ nor s is listed, so the model says nothing about tʃ or ts.
    assert not registry.is_segment("tʃ", system="only_t")
    assert not registry.is_segment("ts", system="only_t")
    registry.add_model_text(
        "@model t_and_sh\n@type categorical\n"
        "grapheme t consonant voiceless alveolar stop\n"
        "grapheme ʃ consonant voiceless post-alveolar fricative sibilant\n"
    )
    assert registry.is_segment("tʃ", system="t_and_sh")


def test_native_registry_runtime_model() -> None:
    registry = merkmal.Registry()
    registry.add_model_text(
        "\n".join(
            [
                "@model toy",
                "@type categorical",
                "@geometry clements-hume",
                "grapheme X consonant voiceless bilabial stop",
                "grapheme Y consonant voiced bilabial stop",
            ]
        )
    )
    assert "toy" in registry.list_systems()
    # The row's own labels, and the class and articulator labels a compiled
    # row with them carries.
    assert registry.get_features("X", system="toy") == frozenset(
        {"consonant", "voiceless", "bilabial", "stop"}
        | {"consonantal", "obstruent", "non-continuant", "labial"}
    )
    assert registry.is_segment("Y", system="toy")
    # The same labels as descriptive's p and b, so the same distance. Before
    # the derivation reached runtime rows it was 0.278: the voicing difference
    # weighed against far fewer shared dimensions.
    assert math.isclose(
        registry.distance("X", "Y", system="toy"),
        merkmal.distance("p", "b", system="descriptive"),
        abs_tol=1e-10,
    )


def test_runtime_model_manifest_travels_with_operation_provenance() -> None:
    registry = merkmal.Registry()
    manifest = {
        "name": "toy",
        "version": "1.0",
        "source": "test fixture",
        "interpretation": "phonemic",
        "license": "CC0-1.0",
    }
    registry.add_model_text(
        "@model toy\n@type categorical\ngrapheme X consonant stop\n",
        manifest=manifest,
    )
    assert registry.model_manifest(system="toy") == manifest
    payload, _ = registry.operation_fingerprint(system="toy")
    assert "model_manifest" in payload


def test_operation_fingerprint_includes_result_options() -> None:
    payload_a, digest_a = merkmal.operation_fingerprint(node_weights="flat")
    payload_b, digest_b = merkmal.operation_fingerprint(node_weights="ignore-tone")
    assert "merkmal-operation-fingerprint-v1" in payload_a
    assert digest_a != digest_b
    assert len(digest_a) == 64
    registry = merkmal.Registry()
    registry.add_model_text("@model toy\n@type categorical\ngrapheme X consonant stop\n")
    _, runtime_digest = registry.operation_fingerprint(system="toy", node_weights="flat")
    assert runtime_digest != digest_a

def test_runtime_model_rejects_unavailable_geometry() -> None:
    registry = merkmal.Registry()
    with pytest.raises(NotImplementedError, match="unsupported runtime geometry"):
        registry.add_model_text(
            "@model toy\n@type categorical\n@geometry deep-clements-hume\n"
            "grapheme X consonant stop\n"
        )


def test_registry_and_module_share_one_implementation() -> None:
    """A Registry method is the module-level call pointed at that registry.

    The two used to be separate C functions differing only in which registry
    pointer they read, which is how the default system name came to be written
    out four times.
    """
    registry = merkmal.Registry()

    # Omitting the system uses the same default on both paths.
    assert registry.get_features("p") == merkmal.get_features("p")
    assert registry.is_segment("a") == merkmal.is_segment("a")
    assert registry.inventory() == merkmal.inventory()
    assert "p" in merkmal.inventory("descriptive")
    assert registry.distance("p", "b") == merkmal.distance("p", "b")
    assert registry.list_systems() == merkmal.list_systems()
    assert registry.system_segment_ipa("tʃa") == merkmal.system_segment_ipa("tʃa")

    # Naming it explicitly agrees with the default.
    assert registry.get_features("p", system="descriptive") == registry.get_features("p")
    assert merkmal.distance("p", "b", node_weights="flat") == registry.distance(
        "p", "b", node_weights="flat"
    )


def test_registry_methods_and_abstract_segments_work_with_runtime_models() -> None:
    registry = merkmal.Registry()
    model_text = (
        "@model toy\n@type categorical\n"
        "grapheme p consonant voiceless bilabial stop\n"
        "grapheme b consonant voiced bilabial stop\n"
        "grapheme m consonant voiced bilabial nasal\n"
    )
    # Invalid manifests fail atomically without registering the model.
    with pytest.raises(TypeError, match="mapping"):
        registry.add_model_text(model_text, manifest="bad")  # type: ignore[arg-type]
    assert "toy" not in registry.list_systems()
    with pytest.raises(ValueError, match="missing required fields"):
        registry.add_model_text(model_text, manifest={"name": "toy"})
    assert "toy" not in registry.list_systems()
    with pytest.raises(ValueError, match="must match @model"):
        registry.add_model_text(
            model_text,
            manifest={
                "name": "other",
                "version": "1.0",
                "source": "test",
                "interpretation": "phonemic",
                "license": "CC0-1.0",
            },
        )
    assert "toy" not in registry.list_systems()

    registry.add_model_text(model_text)
    assert registry.inventory(system="toy") == ["p", "b", "m"]
    diag = registry.diagnose("q", system="toy")
    assert not diag["ok"] and diag["offending"] == "q"
    cmp = registry.distance_with_coverage("p", "b", system="toy")
    assert cmp.score > 0.0 and cmp.coverage == 1.0 and cmp.comparability == "ok"
    assert registry.compatibility_dissimilarity("p", "b", system="toy") == cmp
    labels = registry.vector_labels(system="toy")
    vec_p = registry.feature_vector("p", system="toy")
    assert len(labels) == len(vec_p)
    assert registry.fixed_space_distance("p", "b", system="toy") > 0.0

    # AbstractSegment supports runtime models on an explicit Registry and refuses
    # cross-registry comparisons even when system names collide.
    stop_bundle = merkmal.AbstractSegment.covering(["p", "b"], system="toy", registry=registry)
    assert stop_bundle.compatible("p") and stop_bundle.compatible("b")
    assert not stop_bundle.compatible("m")
    assert set(stop_bundle.compatible_graphemes()) == {"p", "b"}
    assert stop_bundle.with_cells(voice="+").compatible_graphemes() == ["b"]
    assert stop_bundle.compare("p").minimum == 0.0

    other_registry = merkmal.Registry()
    other_registry.add_model_text(model_text)
    other_bundle = merkmal.AbstractSegment.from_grapheme(
        "p", system="toy", registry=other_registry
    )
    assert other_bundle != merkmal.AbstractSegment.from_grapheme(
        "p", system="toy", registry=registry
    )
    with pytest.raises(ValueError, match="different systems"):
        stop_bundle.compare(other_bundle)


def test_runtime_valued_model_scores_vectors_bundles_and_learned_effects() -> None:
    registry = merkmal.Registry()
    registry.add_model_text(
        "\n".join(
            [
                "@format_version 1",
                "@model mini-valued",
                "@type valued",
                "@geometry clements-hume",
                "@feature voice Laryngeal",
                "@feature spreadGlottis Laryngeal",
                "@feature labial Labial",
                "grapheme p voice=- spreadGlottis=- labial=+",
                "grapheme b voice=+ spreadGlottis=- labial=+",
                "grapheme t voice=- spreadGlottis=- labial=-",
                "grapheme k voice=- spreadGlottis=- labial=0",
                "grapheme pʰ voice=- spreadGlottis=+ labial=+",
                "grapheme tʰ voice=- spreadGlottis=+ labial=-",
                "grapheme kʰ voice=- spreadGlottis=+ labial=0",
            ]
        )
    )
    # Four pairs? Three pairs (p/pʰ, t/tʰ, k/kʰ) teach `ʰ` -> spreadGlottis=+,
    # so unlisted `bʰ` resolves by synthesizing `ʰ` onto listed `b`!
    assert registry.is_segment("bʰ", system="mini-valued")
    assert "spreadGlottis=+" in registry.get_features("bʰ", system="mini-valued")
    assert "voice=+" in registry.get_features("bʰ", system="mini-valued")
    cmp = registry.distance_with_coverage("p", "k", system="mini-valued")
    assert cmp.coverage == pytest.approx(2.0 / 3.0)
    bundle = merkmal.AbstractSegment.covering(
        ["p", "b"], system="mini-valued", registry=registry
    )
    assert set(bundle.compatible_graphemes()) == {"p", "b"}


def test_runtime_model_stays_inside_its_registry() -> None:
    registry = merkmal.Registry()
    registry.add_model_text(
        "@model private\n@type categorical\n@validation permissive\ngrapheme Q consonant stop\n"
    )

    assert "private" in registry.list_systems()
    # The default registry is shared, so nothing may leak into it.
    assert "private" not in merkmal.list_systems()
    with pytest.raises(KeyError):
        merkmal.get_features("Q", system="private")


def test_add_model_text_refuses_the_default_registry() -> None:
    """Adding a model mutates a registry, and the default one is process-wide."""
    with pytest.raises(ValueError, match="explicit registry"):
        merkmal._native.add_model_text("@model x\n@type categorical\ngrapheme Z consonant\n")


def test_feature_distance_takes_no_system() -> None:
    """It is a property of the compiled geometry, which every system shares.

    The argument used to be accepted, validated, and then ignored, so a caller
    asking for phoible silently received clements-hume numbers.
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
    assert merkmal.compatibility_dissimilarity("˦˨", "d", system="phoible") == (
        score, coverage, why
    )

    # Two segments can also share no dimension: nothing was compared.
    score, coverage, why = merkmal.distance_with_coverage("ae̯", "ɹ̪̹̩", system="phoible")
    assert (score, coverage, why) == (0.0, 0.0, "no-shared-dimension")

    # Genuinely indistinguishable is a different thing, and now looks different:
    # P-base UFTC gives /e/ and /i/ the same value on every dimension it defines.
    score, coverage, why = merkmal.distance_with_coverage("e", "i", system="pbase-uftc")
    assert score == 0.0
    assert coverage > 0.5
    assert why == "ok"  # compared, and genuinely indistinguishable

    # A segment against itself is covered on the dimensions it actually has,
    # which is not all of them: PHOIBLE leaves 11 of /p/'s 38 cells at `.`.
    # This asserted 1.0 while the identity shortcut answered on the scorer's
    # behalf. That 1.0 was coverage relative to the segment; the documented
    # quantity is relative to the system's declared dimensions, and the two are
    # different numbers whenever the segment has a gap.
    score, coverage, why = merkmal.distance_with_coverage("p", "p", system="phoible")
    assert score == 0.0
    assert math.isclose(coverage, 27 / 38)
    assert why == "ok"

    # Asking for no coverage takes the shortcut instead, and the score agrees.
    assert merkmal.distance("p", "p", system="phoible") == 0.0

    # Categorical systems score over the union of what either segment specifies,
    # so the ambiguity cannot arise and coverage is 1.0 by construction.
    score, coverage, _why = merkmal.distance_with_coverage("p", "b", system="descriptive")
    assert coverage == 1.0
    assert math.isclose(score, merkmal.distance("p", "b", system="descriptive"))

    # Clusters too: a diphthong pair is measured, not reported as sharing
    # nothing, and the distance is the one distance() gives.
    for a, b in [("ai", "au"), ("ai", "a"), ("aiu", "ai")]:
        score, coverage, why = merkmal.distance_with_coverage(a, b, system="descriptive")
        assert coverage == 1.0, (a, b)
        assert why == "ok", (a, b)
        assert score == merkmal.distance(a, b, system="descriptive"), (a, b)


@requires_full_data
def test_fixed_space_distance_is_distinct_from_compatibility_score() -> None:
    value = merkmal.fixed_space_distance("p", "b", system="phoible")
    assert value > 0.0
    assert value == merkmal.fixed_space_distance("b", "p", system="phoible")
    comparison = merkmal.compatibility_dissimilarity("ae̯", "ɹ̪̹̩", system="phoible")
    assert comparison.comparability == "no-shared-dimension"


@requires_checkout
def test_alternative_geometry_is_explicit_and_fingerprinted() -> None:
    geometry = merkmal.load_geometry(
        Path(__file__).resolve().parents[2] / "data" / "geometries" / "deep-clements-hume.json"
    )
    assert geometry.name == "deep-clements-hume"
    assert len(geometry.digest) == 64
    assert merkmal.geometry_distance("p", "b", geometry=geometry, system="descriptive") > 0.0
    payload, digest = merkmal.operation_fingerprint(system="descriptive", geometry=geometry)
    assert geometry.digest in payload
    assert len(digest) == 64


@requires_checkout
def test_loaded_geometry_matches_native_leaf_scorer() -> None:
    geometry = merkmal.load_geometry(
        Path(__file__).resolve().parents[2] / "data" / "geometries" / "clements-hume.json"
    )
    pairs = [
        ("p", "b"),
        ("p", "t"),
        ("p", "pʰ"),
        ("a", "aː"),
        ("a", "i"),
        ("a¹", "a⁵"),
        ("a¹⁵", "a⁵¹"),
        ("s", "ʃ"),
        ("ǃ", "ǂ"),
    ]
    presets = (
        None,
        "flat",
        "ignore-tone",
        "ignore-prosodic",
        "ignore-length",
        "segmental",
        "tone-only",
        "tone-heavy",
    )
    for left, right in pairs:
        fa = merkmal.get_features(left, system="descriptive")
        fb = merkmal.get_features(right, system="descriptive")
        for preset in presets:
            expected = merkmal.sound_distance(fa, fb, node_weights=preset)
            actual = geometry.distance(fa, fb, preset=preset)
            assert actual == pytest.approx(expected, abs=1e-12), (left, right, preset)

    # A negative pole against an unmarked set is a half-step, not 0.0.
    assert geometry.distance(["voiceless"], []) == pytest.approx(
        merkmal.sound_distance(["voiceless"], []), abs=1e-12
    )
    assert geometry.distance(["voiceless"], []) == pytest.approx(0.5, abs=1e-12)
    with pytest.raises(merkmal.GeometryError):
        geometry.distance([], [], preset="no-such-preset")


def test_diagnose_says_where_a_grapheme_went_wrong() -> None:
    """Checking transcriptions is the workflow a validated inventory should be
    best at, and there the diagnosis is the product. "Unknown grapheme" does not
    tell an author whether they mistyped a mark, used a convention this library
    does not read, or wrote a sound it genuinely lacks.
    """
    fine = merkmal.diagnose("pʰ")
    assert fine["ok"] and fine["status"] == "ok"
    assert fine["valid_prefix"] == "pʰ" and fine["offending"] == ""

    # The longest prefix that resolves localizes the problem and is usually the
    # repair: `pʰ` is right, the combining mark after it is not.
    bad = merkmal.diagnose("pʰ̳zz")
    assert not bad["ok"]
    assert bad["valid_prefix"] == "pʰ"
    assert bad["offending"] == "̳"

    # The three refusals stay distinguishable, and the prefix points at the
    # right character in each.
    markup = merkmal.diagnose("<?>")
    assert markup["status"] == "source markup, not a sound"
    malformed = merkmal.diagnose("¹²³⁴")
    assert malformed["status"] == "parse error"
    assert malformed["valid_prefix"] == "¹²³"  # a run of three is a contour
    assert malformed["offending"] == "⁴"       # the fourth digit is the problem
    # U+02AD, the bidental percussive: a real IPA symbol no bundled inventory
    # lists, which is what "unknown grapheme" is for.
    unknown = merkmal.diagnose("ʭ")
    assert unknown["status"] == "unknown grapheme"
    assert unknown["valid_prefix"] == ""       # nothing of it resolves


def test_affricates_survive_inside_a_cluster() -> None:
    """`ntʃ` is n + tʃ, not n + t + ʃ.

    The tokenizer and the recognizer both read `tʃ` as one segment; the cluster
    component parser was the one path still splitting by letter.
    """
    components = {
        f.split("-", 1)[0]
        for f in merkmal.get_features("ntʃ")
        if len(f) > 1 and f[0] == "n" and f[1].isdigit()
    }
    assert components == {"n1", "n2"}
    assert {"n2-affricate", "n2-post-alveolar"} <= merkmal.get_features("ntʃ")

    # The lookahead is one unit deep and consults only the inventory and the
    # complex synthesizer. /mb/ and /nd/ are explicit pre-nasalized-stop
    # inventory entries, rather than evidence that the tokenizer inferred a
    # two-segment analysis from the spelling.
    for token in ["mb", "nd"]:
        assert "pre-nasalized" in merkmal.get_features(token)


def test_doubled_spelling_is_its_long_counterpart() -> None:
    """A doubled segment against a single one is scored as its long counterpart.

    Doubling is how Uralic, Austronesian and much African data write length, so
    `aa` is `aː` (distance 0, where 0.13.0 put it where a plain `a` is), and
    `aa` against `a` is `aː` against `a`.
    """
    for system in ("distinctive", "descriptive"):
        d = merkmal.distance
        assert d("aa", "aː", system=system) == 0.0
        assert d("pp", "pː", system=system) == 0.0
        assert d("aa", "a", system=system) == d("aː", "a", system=system)
        assert d("aa", "e", system=system) == d("aː", "e", system=system)
        assert d("aa", "aː", system=system) == d("aː", "aa", system=system)

    # A cluster that is not a geminate still pays the penalty.
    assert merkmal.distance("ai", "aː") > merkmal.distance("aa", "aː")


def test_marks_in_either_order_read_alike() -> None:
    """A listed row that carries a mark is the base of a spelling that begins
    with it, so the order of the marks after it does not matter: `e̞ˑ̟` is
    listed (a mid vowel), and `e̞̟ˑ` was read as a lowered close-mid `e`."""
    for system in ("distinctive", "descriptive"):
        assert merkmal.distance("e̞ˑ̟", "e̞̟ˑ", system=system) == 0.0
        assert merkmal.distance("t̪ʰʲ", "t̪ʲʰ", system=system) == 0.0
        assert not merkmal.is_segment("e̞̞", system=system)


def test_labial_velars_are_one_series() -> None:
    """`ŋm` is the nasal member of the `kp`/`gb` series, not a cluster.

    CLTS (v1.4.1 and v2.3.1) reads `kp` as a cluster; this library departs from that because
    the standard analysis in the Niger-Congo languages that have them is a
    single doubly-articulated segment. `ŋm` was left out of the departure, which
    put it 0.73 from `kp` where `gb` sits at 0.18.
    """
    assert merkmal.get_features("ŋm") == frozenset(
        {"consonant", "bilabial", "velar", "nasal", "voiced"}
        | {"consonantal", "sonorant", "non-continuant", "labial", "dorsal"}
    )
    assert merkmal.distance("gb", "ŋm") < merkmal.distance("kp", "ŋm")
    assert merkmal.distance("kp", "ŋm") < merkmal.distance("kp", "a")
    assert merkmal.distance("kp", "k") < merkmal.distance("kp", "q")
    assert merkmal.distance("kp", "p") < merkmal.distance("kp", "f")
    # Close to both of the things it is articulated as, which is the point.
    assert merkmal.distance("ŋm", "ŋ") < 0.25


def test_voicing_shifts_prenasals_contour_marks_and_half_step_midpoints() -> None:
    for system in ("distinctive", "descriptive"):
        # Devoiced voiced stops and revoiced voiceless stops sit strictly between
        # plain voiced and voiceless counterparts.
        assert 0.0 < merkmal.distance("p", "b̥", system=system) < merkmal.distance(
            "p", "b", system=system
        )
        assert 0.0 < merkmal.distance("b", "b̥", system=system) < merkmal.distance(
            "p", "b", system=system
        )
        assert 0.0 < merkmal.distance("t", "t̬", system=system) < merkmal.distance(
            "t", "d", system=system
        )
        assert 0.0 < merkmal.distance("k", "k̬", system=system) < merkmal.distance(
            "k", "g", system=system
        )
        assert merkmal.distance("p", "p̥", system=system) > 0.0
        assert not merkmal.is_segment("b̥̬", system=system)

        # Superscript nasal prefix modifiers and medial movement.
        for prenasal, homorganic in (
            ("ᵐb", "mb"),
            ("ⁿd", "nd"),
            ("ᵑg", "ŋg"),
            ("ᶮɟ", "ɲɟ"),
            ("ᶯɖ", "ɳɖ"),
        ):
            assert merkmal.distance(prenasal, homorganic, system=system) == 0.0
        assert merkmal.is_segment("ᶰɢ", system=system)
        assert merkmal.system_segment_ipa("aᵑga", system=system) == ["a", "ᵑg", "a"]

        # Two-digit Chao contours interpolate exact half-step midpoints without
        # collapsing with three-digit early/late contours.
        assert "tone-mid-1.5" in merkmal.get_features("a¹²", system=system)
        assert "tone-mid-1.5" in merkmal.get_features("a²¹", system=system)
        assert merkmal.distance("¹²", "¹²²", system=system) > 0.0
        assert merkmal.distance("¹²", "¹¹²", system=system) > 0.0
        assert merkmal.distance("²¹", "²²¹", system=system) > 0.0

        # Combining contour tone marks U+1DC4..U+1DC9 resolve as tonal vowels.
        for mark, expected in (
            ("\u1dc4", {"tone-onset-3", "tone-mid-4", "tone-offset-5"}),
            ("\u1dc5", {"tone-onset-1", "tone-mid-2", "tone-offset-3"}),
            ("\u1dc6", {"tone-onset-3", "tone-mid-2", "tone-offset-1"}),
            ("\u1dc7", {"tone-onset-5", "tone-mid-4", "tone-offset-3"}),
            ("\u1dc8", {"tone-onset-2", "tone-mid-4", "tone-offset-2"}),
            ("\u1dc9", {"tone-onset-4", "tone-mid-2", "tone-offset-4"}),
        ):
            assert expected <= merkmal.get_features("a" + mark, system=system)
    assert merkmal.distance("ŋm", "m") < 0.25


@requires_full_data
def test_feature_vectors_are_fixed_width_and_labelled() -> None:
    """Numbers for the models that want numbers, with the columns named.

    Everything else here returns labels. Writing the label-to-number mapping by
    hand is easy to get wrong where it matters least visibly: a valued system
    writes `anterior=.` for "no value" and `anterior=-` for "absent", and a
    naive reader turns both into 0 or both into -1.
    """
    for system in ["distinctive", "descriptive", "phoible", "pbase-hc"]:
        labels = merkmal.vector_labels(system=system)
        vector = merkmal.feature_vector("p", system=system)
        assert isinstance(labels, tuple) and isinstance(vector, tuple)
        assert len(labels) == len(vector) > 0
        assert len(set(labels)) == len(labels), system  # columns are addressable
        # Fixed width: every segment in a system gives the same shape.
        assert len(merkmal.feature_vector("a", system=system)) == len(vector)

    # The three-valued convention, checked where it actually bites. PHOIBLE
    # writes `.` for cells that do not apply; those must be 0, not -1.
    phoible = dict(zip(
        merkmal.vector_labels(system="phoible"),
        merkmal.feature_vector("p", system="phoible"),
        strict=True,
    ))
    assert phoible["consonantal"] == 1.0
    assert phoible["periodicGlottalSource"] == -1.0
    assert phoible["tone"] == 0.0  # `.` in the table: not applicable, not absent

    # Ordered scales cannot use 0 for a middle level, because 0 already means
    # "no value on this scale". They live in (0, 1] and stay monotone.
    labels = merkmal.vector_labels(system="descriptive")
    height = {
        g: dict(zip(labels, merkmal.feature_vector(g, system="descriptive"), strict=True))[
            "vowel_height"
        ]
        for g in ["i", "e", "ɛ", "a"]
    }
    assert 0.0 < height["i"] < height["e"] < height["ɛ"] < height["a"] <= 1.0
    consonant = dict(zip(labels, merkmal.feature_vector("p", system="descriptive"), strict=True))
    assert consonant["vowel_height"] == 0.0  # the scale does not apply at all
    assert consonant["vocoid"] == -1.0

    with pytest.raises(ValueError):
        merkmal.feature_vector("not-ipa")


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
        # The declared policy value, not a measurement: data/geometries/clements-hume.json
        # carries it as `tier_policy.cross_tier_cost` so it is data, not a tree edit.
        assert score == 1.0, other

    # Tone against tone is an ordinary comparison and is unaffected.
    score, coverage, why = merkmal.distance_with_coverage("³³", "⁵⁵", system="descriptive")
    assert why == "ok" and coverage == 1.0 and 0.0 < score < 1.0


def test_source_markup_is_distinguishable_from_an_unsupported_sound() -> None:
    """`<?>` means the source has a gap, not that merkmal lacks the segment.

    Both used to be MK_ERR_UNKNOWN_GRAPHEME, which made a transcription-QC pass
    report other people's known gaps as its own failures -- 33,275 tokens' worth
    in Lexibank.
    """
    for token in ["<?>", "<<->>", "<<ú>>", "+", "_", "#"]:
        assert not merkmal.is_segment(token), token
        with pytest.raises(merkmal.SourceMarkerError):
            merkmal.get_features(token)

    # Still a ValueError, so callers catching that are unaffected.
    assert issubclass(merkmal.SourceMarkerError, ValueError)

    # Deliberately narrow. Dataset-specific noise is not swept in on a guess
    # about what its author meant; it stays an unknown grapheme.
    for token in ["→", "∼", "not-ipa"]:
        with pytest.raises(ValueError) as caught:
            merkmal.get_features(token)
        assert not isinstance(caught.value, merkmal.SourceMarkerError), token


@requires_full_data
def test_source_conventions_cover_clts_lookalikes() -> None:
    """U+01DD TURNED E is a source spelling of schwa, and now resolves."""
    assert merkmal.normalize("ǝ") == "ə"
    assert merkmal.distance("ǝ", "ə") == 0.0

    # U+026B maps to "lˠ" for systems that lack it, and does not shadow the
    # row PHOIBLE has. Both at once is the point: the resolver tries the written
    # form against the inventory before applying any convention, so a rule can
    # no longer replace a segment a system actually distinguishes.
    assert merkmal.normalize("ɫ") == "lˠ"
    assert merkmal.is_segment("ɫ", system="descriptive")
    assert merkmal.distance("ɫ", "lˠ", system="descriptive") == 0.0
    assert merkmal.distance("ɫ", "lˠ", system="phoible") > 0.0


@requires_checkout
def test_feature_vectors_are_lossless() -> None:
    """Graphemes with equal vectors are at distance zero, in every system.

    The vector used to omit dimensions the scorer reads: in `distinctive`, /a/
    and /e/ had the same vector.
    """
    models = Path(__file__).resolve().parents[2] / "data" / "models"
    for system in merkmal.list_systems():
        rows = (models / system / "inventory.tsv").read_text(encoding="utf-8").splitlines()[1:]
        by_vector: dict[tuple[float, ...], str] = {}
        for grapheme in (row.split("\t")[0] for row in rows if row):
            vector = tuple(merkmal.feature_vector(grapheme, system=system))
            first = by_vector.setdefault(vector, grapheme)
            if first != grapheme and set(first + grapheme) <= set("˥˦˧˨˩"):
                # Two tones in a valued system are refused, not compared.
                with pytest.raises(NotImplementedError):
                    merkmal.distance(first, grapheme, system=system)
                continue
            distance = merkmal.distance(first, grapheme, system=system)
            assert distance == 0.0, (system, first, grapheme)
    assert merkmal.feature_vector("a") != merkmal.feature_vector("e")


@requires_full_data
def test_phoible_keeps_inapplicable_and_unknown_apart() -> None:
    """`0` (does not apply) and `?` (unknown) were both written `.`."""
    labels = merkmal.vector_labels(system="phoible")
    states = {cell.split("=")[1] for cell in merkmal.get_features("p", system="phoible")}
    assert "." not in states and "0" in states
    vector = merkmal.feature_vector("p", system="phoible")
    assert vector[labels.index("anterior")] == 0.0
    # A diphthong's per-phase contours (`+,-`) are unknown as a single value.
    assert any(math.isnan(v) for v in merkmal.feature_vector("ai", system="phoible"))
    assert "?" in {cell.split("=")[1] for cell in merkmal.get_features("ai", system="phoible")}


def _inventory(system: str) -> list[str]:
    """The segments a system lists. PHOIBLE's tone rows are tones, which are
    not abstract segments."""
    models = Path(__file__).resolve().parents[2] / "data" / "models"
    rows = (models / system / "inventory.tsv").read_text(encoding="utf-8").splitlines()[1:]
    graphemes = [row.split("\t")[0] for row in rows if row]
    return [g for g in graphemes if "tone=+" not in merkmal.get_features(g, system=system)]


@requires_full_data
def test_abstract_segment_comparability_uses_the_comparison_labels() -> None:
    # The same labels as Comparison.comparability, so one test serves both.
    cmp = merkmal.AbstractSegment.from_grapheme("ae̯", system="phoible").compare("ɹ̪̹̩")
    assert cmp.why == "no-shared-dimension"
    # A PHOIBLE tone row is a tone, so it is not a segment bundle.
    with pytest.raises(NotImplementedError):
        merkmal.AbstractSegment.from_grapheme("˥", system="phoible")


@requires_checkout
def test_abstract_segment_from_grapheme_scores_as_the_grapheme() -> None:
    """A bundle made from a grapheme reproduces the scorer, coverage included."""
    import random

    rng = random.Random(20261030)
    for system in merkmal.list_systems():
        graphemes = _inventory(system)
        for _ in range(150):
            a, b = rng.choice(graphemes), rng.choice(graphemes)
            got = merkmal.AbstractSegment.from_grapheme(a, system=system).compare(b)
            score, coverage, _ = merkmal.distance_with_coverage(a, b, system=system)
            assert math.isclose(got.distance, score, abs_tol=1e-12), (system, a, b)
            assert math.isclose(got.coverage, coverage, abs_tol=1e-12), (system, a, b)
            assert got.minimum - 1e-12 <= got.distance <= got.maximum + 1e-12


def _completions(values: list[str], cell: str, binary: bool) -> list[str]:
    applicable = [v for v in values if not (binary and v == "n")]
    out: list[str] = []
    for part in cell.split("|"):
        if part == "0":
            out.append("0")
        elif part == "?":
            out += applicable
        elif part == "*":
            out += [*applicable, "0"]
        elif ".." in part:
            lo, hi = part.split("..")
            out += values[values.index(lo) : values.index(hi) + 1]
        else:
            out.append(part)
    return sorted(set(out))


@requires_checkout
def test_abstract_segment_bounds_are_exact() -> None:
    """minimum and maximum equal brute-force enumeration of the completions."""
    import itertools
    import random

    rng = random.Random(7)
    for system in merkmal.list_systems():
        columns = dict(merkmal.AbstractSegment.columns(system=system))
        graphemes = [
            g for g in _inventory(system)
            if all(
                v not in ("?", "*")
                for v in merkmal.AbstractSegment.from_grapheme(g, system=system).cells.values()
            )
        ]
        checked = 0
        while checked < 12:
            base = merkmal.AbstractSegment.from_grapheme(rng.choice(graphemes), system=system)
            other = rng.choice(graphemes)
            names = rng.sample(sorted(columns), 3)
            edits = {}
            for name in names:
                values = [v for v in columns[name] if v != "n"]
                draw = rng.random()
                if draw < 0.4:
                    edits[name] = "?"
                elif draw < 0.6:
                    edits[name] = "*"
                else:
                    edits[name] = "|".join(rng.sample(values, min(2, len(values))))
            segment = base.with_cells(**edits)
            got = segment.compare(other)
            options = [
                _completions(columns[n], segment.cells[n], set(columns[n]) <= {"+", "-", "n"})
                for n in names
            ]
            scores = [
                segment.with_cells(**dict(zip(names, combo, strict=True))).compare(other).distance
                for combo in itertools.product(*options)
            ]
            assert math.isclose(got.minimum, min(scores), abs_tol=1e-12), (system, edits, other)
            assert math.isclose(got.maximum, max(scores), abs_tol=1e-12), (system, edits, other)
            checked += 1


def test_abstract_segment_laryngeal() -> None:
    """A guttural fricative with voice and place open: the laryngeal case."""
    h = merkmal.AbstractSegment.from_grapheme("ħ", system="descriptive").with_cells(
        voice="?", guttural_place="?"
    )
    assert h.compatible("ʕ") and h.compatible("h") and not h.compatible("k")
    assert set(h.compatible_graphemes()) >= {"ħ", "ʕ", "h"}
    c = h.compare("ʕ")
    assert c.distance == 0.0 and c.minimum == 0.0 and c.maximum > 0.0 and c.coverage < 1.0
    assert merkmal.AbstractSegment(h.text, system="descriptive") == h


def test_abstract_segment_covering() -> None:
    """The covering bundle is compatible with every member and nothing it excludes."""
    members = ["ħ", "ʕ", "h"]
    cover = merkmal.AbstractSegment.covering(members, system="descriptive")
    assert all(cover.compatible(g) for g in members)
    assert not cover.compatible("a") and not cover.compatible("k")
    if merkmal.DATA_PROFILE == "full":  # PHOIBLE is not in the cc-by profile
        assert merkmal.AbstractSegment.covering(["p"], system="phoible") == (
            merkmal.AbstractSegment.from_grapheme("p", system="phoible")
        )


def test_abstract_segment_errors() -> None:
    blank = merkmal.AbstractSegment(system="distinctive")
    assert set(blank.cells.values()) == {"*"}
    with pytest.raises(ValueError):
        blank.with_cells(no_such_column="+")
    with pytest.raises(merkmal.NativeError):
        blank.with_cells(voice="maybe")
    with pytest.raises(NotImplementedError):
        merkmal.AbstractSegment.from_grapheme("ai", system="descriptive")


def test_sound_distance_refuses_unknown_labels() -> None:
    """A label the geometry does not know is an error, not a missing value.

    `foo` and `-voice` used to score exactly like the empty set (0.554 against
    /p/), so a typo or a signed label passed as a measurement.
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
    # `descriptive` since 0.16.0, is a geometry system and agrees.)
    assert not math.isclose(
        merkmal.sound_distance(
            sorted(merkmal.get_features("p", system="distinctive")),
            sorted(merkmal.get_features("b", system="distinctive")),
        ),
        merkmal.distance("p", "b", system="distinctive"),
        abs_tol=1e-12,
    )
    assert merkmal.sound_distance(p, b, node_weights="flat") != merkmal.sound_distance(p, b)
    with pytest.raises(ValueError, match="invalid argument"):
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


@requires_full_data
def test_error_messages_come_from_the_c_library() -> None:
    """The wrapper used to restate mk_status_string's text in its own words."""
    with pytest.raises(KeyError, match="unknown system"):
        merkmal.get_features("p", system="no-such-system")
    with pytest.raises(ValueError, match="unknown grapheme"):
        merkmal.get_features("not-ipa")
    with pytest.raises(merkmal.SourceMarkerError, match="source markup"):
        merkmal.get_features("<?>")
    with pytest.raises(ValueError, match="invalid argument"):
        merkmal.distance("p", "b", node_weights="no-such-preset")
    with pytest.raises(NotImplementedError, match="unsupported model"):
        merkmal.get_features("a⁵⁵", system="phoible")


def test_a_duplicate_system_name_is_refused() -> None:
    """A second system under an existing name used to install and vanish.

    `mk_registry_get_system` returns the first match, so appending a second
    `descriptive` registered with MK_OK and was then unreachable for the rest of
    the registry's life: the caller was told it worked and every query answered
    from the built-in one.

    The exception type is `ValueError` rather than `NativeError` because the
    type now comes from the status. It used to come from whether the C library
    happened to produce a diagnostic string, which meant every model-text
    failure carrying detail looked the same to a caller regardless of cause.
    """
    model = (
        "@model toy\n"
        "@type categorical\n"
        "@geometry clements-hume\n"
        "grapheme X consonant voiceless bilabial stop\n"
    )
    registry = merkmal.Registry()
    registry.add_model_text(model)

    for name in ("toy", "descriptive"):
        with pytest.raises(ValueError, match=f"'{name}' is already registered"):
            registry.add_model_text(model.replace("@model toy", f"@model {name}"))

    systems = registry.list_systems()
    assert len(systems) == len(set(systems))
    # The first model is untouched and the refused ones installed nothing.
    assert registry.is_segment("X", system="toy")
    assert registry.get_features("p", system="descriptive")


@requires_full_data
def test_cli_uses_native_wrapper(capsys: pytest.CaptureFixture[str]) -> None:
    assert main(["systems"]) == 0
    output = capsys.readouterr().out.splitlines()
    assert "descriptive" in output

    assert main(["--system", "phoible", "features", "bʰ"]) == 0
    output = capsys.readouterr().out.splitlines()
    assert "spreadGlottis=+" in output


@pytest.mark.parametrize(
    ("argv", "expected"),
    [
        (["features", "not-ipa"], "unknown grapheme"),
        (["--system", "nope", "features", "p"], "unknown system"),
        (["distance", "p", "xyz"], "unknown grapheme"),
        pytest.param(
            ["--system", "phoible", "features", "³³"], "unsupported", marks=requires_full_data
        ),
    ],
)
def test_cli_reports_user_mistakes_without_a_traceback(
    argv: list[str], expected: str, capsys: pytest.CaptureFixture[str]
) -> None:
    """Every one of these used to escape the handler and print a traceback.

    The CLI caught merkmal.NativeError, which is created with no base class and
    so is not a superclass of the KeyError, ValueError and NotImplementedError
    the wrapper actually raises. `_print_error` was unreachable for any ordinary
    mistake. The success paths were the only ones under test, which is why it
    survived.
    """
    assert main(argv) == 1
    captured = capsys.readouterr()
    assert captured.out == ""
    assert captured.err.startswith("error: ")
    assert expected in captured.err
    # KeyError renders its argument with repr(); the message is for a person.
    assert "'" not in captured.err


def test_cli_machine_modes_are_a_stable_contract(capsys: pytest.CaptureFixture[str]) -> None:
    """--json, --jsonl and --tsv are what scripts may rely on (python/README.md)."""
    import json

    # JSON: one object, naming the system actually used even when defaulted.
    assert main(["--json", "features", "p"]) == 0
    result = json.loads(capsys.readouterr().out)
    assert result["system"] == merkmal.DEFAULT_SYSTEM
    assert result["grapheme"] == "p"
    assert result["features"] == sorted(merkmal.get_features("p"))

    # The mode may also follow the subcommand.
    assert main(["features", "p", "--json"]) == 0
    assert json.loads(capsys.readouterr().out) == result

    # JSONL: one record per line.
    assert main(["segment", "tʃa", "--jsonl"]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert [json.loads(line) for line in lines] == [
        {"index": i, "segment": s} for i, s in enumerate(merkmal.segment_ipa("tʃa"))
    ]

    # TSV: a header, then rows; distance carries coverage and comparability.
    assert main(["--tsv", "distance", "ai", "au"]) == 0
    header, row = capsys.readouterr().out.splitlines()
    assert header.split("\t") == ["system", "a", "b", "distance", "coverage", "comparability"]
    fields = row.split("\t")
    assert float(fields[3]) == merkmal.distance("ai", "au")
    assert fields[4:] == ["1.0", "ok"]

    # A tab or newline in a value is escaped, so it cannot add a column or row.
    assert main(["--tsv", "normalize", "a\tb\nc"]) == 0
    header, row = capsys.readouterr().out.splitlines()
    assert row.split("\t")[0] == "a\\tb\\nc"

    # A failure writes nothing to stdout, in every mode.
    for mode in ("--json", "--jsonl", "--tsv"):
        assert main([mode, "features", "not-ipa"]) == 1
        captured = capsys.readouterr()
        assert captured.out == ""
        assert captured.err.startswith("error: ")


def test_cli_diagnose_fingerprint_node_weights_and_stdin(
    capsys: pytest.CaptureFixture[str], monkeypatch: pytest.MonkeyPatch
) -> None:
    import io
    import json

    # --node-weights works before or after distance and is recorded when given.
    assert main(["--json", "distance", "a¹", "a⁵", "--node-weights", "ignore-tone"]) == 0
    weighted = json.loads(capsys.readouterr().out)
    assert weighted["node_weights"] == "ignore-tone"
    assert weighted["distance"] == 0.0
    with pytest.raises(SystemExit) as raised:
        main(["--node-weights", "flat", "features", "p"])
    assert raised.value.code == 2

    # diagnose handles valid and invalid graphemes without failing exit status.
    assert main(["--json", "diagnose", "pʰ", "pʰ̳zz"]) == 0
    diagnosed = json.loads(capsys.readouterr().out)
    assert [row["ok"] for row in diagnosed["diagnoses"]] == [True, False]
    assert diagnosed["diagnoses"][1]["valid_prefix"] == "pʰ"

    # diagnose and segment read from piped stdin when '-' or omitted.
    monkeypatch.setattr("sys.stdin", io.StringIO("p\n<?>"))
    assert main(["--jsonl", "diagnose"]) == 0
    rows = [json.loads(line) for line in capsys.readouterr().out.splitlines()]
    assert [row["status"] for row in rows] == ["ok", "source markup, not a sound"]

    monkeypatch.setattr("sys.stdin", io.StringIO("tʃa\n"))
    assert main(["--system", "descriptive", "--json", "segment", "-"]) == 0
    seg = json.loads(capsys.readouterr().out)
    assert seg["segments"] == ["tʃ", "a"]

    # fingerprint prints system or operation provenance.
    assert main(["--json", "--system", "descriptive", "fingerprint"]) == 0
    fp = json.loads(capsys.readouterr().out)
    assert fp["sha256"] == merkmal.system_fingerprint(system="descriptive")[1]
    assert main(["--json", "fingerprint", "-w", "flat"]) == 0
    op_fp = json.loads(capsys.readouterr().out)
    assert op_fp["node_weights"] == "flat"
    assert op_fp["sha256"] == merkmal.operation_fingerprint(node_weights="flat")[1]
    assert main(["fingerprint", "-w", "no-such-preset"]) == 1
    assert capsys.readouterr().out == ""

    # The modes are exclusive.
    with pytest.raises(SystemExit):
        main(["--json", "--tsv", "systems"])
    capsys.readouterr()


def test_tone_presence_separates_mid_tone_from_tonelessness() -> None:
    """Regression cover for the review's tone findings.

    Before this, Chao level 3 contributed no features, so a mid-tone segment
    and a toneless one had identical representations and compared equal.
    """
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
    """A four-digit run used to be split into two contradictory tone readings."""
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


def test_system_aware_tokenizer_agrees_with_the_recognizer() -> None:
    """Orthographic tokenization splits segments the system itself accepts."""
    # The disagreement the review reported, and its fix.
    assert merkmal.segment_ipa("tʃa") == ["t", "ʃ", "a"]
    assert merkmal.system_segment_ipa("tʃa", system="descriptive") == ["tʃ", "a"]
    assert merkmal.segment_ipa("kpa") == ["k", "p", "a"]
    assert merkmal.system_segment_ipa("kpa", system="descriptive") == ["kp", "a"]

    # Tie-bar spelling no longer changes the token sequence.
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


def test_curated_contrast_suite_is_preserved() -> None:
    """Every one of these contrasts used to score exactly zero.

    The labels involved (devoiced, apical/laminal, unreleased, the length
    series, the secondary articulations, major class) reached no geometry node,
    so they could not move the distance at all.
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
    assert direct > via, "triangle inequality no longer violated; update the README claim"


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


def test_precomposed_and_decomposed_spellings_agree() -> None:
    """normalize() returns NFC, so a mismatch here turns working input into
    failing input for anyone doing the documented preprocessing step."""
    import unicodedata

    for grapheme in ("ǎ", "ě", "ǐ", "ǒ", "ǔ", "ý", "á", "à", "ā"):
        assert merkmal.is_segment(grapheme), grapheme
        assert merkmal.is_segment(unicodedata.normalize("NFD", grapheme)), grapheme
        assert merkmal.is_segment(merkmal.normalize(grapheme)), grapheme


def test_manner_and_place_distinctions_are_not_one_boolean() -> None:
    """`sonorant`, `continuant`, `anterior` and `distributed` were unreachable.

    No inventory name states them, so every manner distinction cost the same and
    a click was exactly equidistant from a velar and a coronal stop.
    """
    features = merkmal.get_features("p")
    assert {"consonantal", "obstruent", "non-continuant"} <= features
    assert "sonorant" in merkmal.get_features("m")
    assert "continuant" in merkmal.get_features("f")
    assert {"anterior", "non-distributed"} <= merkmal.get_features("t")
    assert {"non-anterior", "distributed"} <= merkmal.get_features("ʃ")

    # Manner differences no longer all cost the same.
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


def test_contradictory_and_malformed_composition_is_rejected() -> None:
    # Breve plus length mark asserts both ultra-short and long.
    for grapheme in ("ăː", "aˑː", "aːːː"):
        assert not merkmal.is_segment(grapheme), grapheme
        with pytest.raises(merkmal.NativeError):
            merkmal.get_features(grapheme)


def test_a_cluster_with_a_marked_part_keeps_its_components() -> None:
    """A diacritic or tone on one part must not reduce a cluster to that mark."""
    for system in ("distinctive", "descriptive"):
        for a, b in [
            ("ntʰ", "mpʰ"), ("ntʰ", "ŋkʰ"), ("stʰ", "skʰ"), ("stʰ", "ʃpʰ"),
            ("sːt", "rːk"), ("ái", "áu"), ("ái", "úo"), ("pʷpʷ", "mʷmʷ"),
            ("a¹i", "u¹o"),
        ]:
            assert merkmal.distance(a, b, system=system) > 0.0, (system, a, b)
        # The marked cluster scores as its unmarked shape does.
        assert merkmal.distance("ái", "áu", system=system) == merkmal.distance(
            "ai", "au", system=system
        )
        # One tone per syllable, wherever and however often it is written;
        # two different tones are not one syllable's tone.
        assert merkmal.distance("a¹i", "ai¹", system=system) == 0.0
        assert merkmal.distance("a¹i¹", "ai¹", system=system) == 0.0
        assert merkmal.distance("áá", "aá", system=system) == 0.0
        assert not merkmal.is_segment("a¹i⁵", system=system)
        assert not merkmal.is_segment("áà", system=system)
        # A prefix modifier belongs to the base after it.
        assert merkmal.distance("ⁿph", "ⁿth", system=system) > 0.0


def test_cluster_synthesis_defects() -> None:
    # A two-item blocklist rejected the two most frequent NC sequences in the
    # world's languages while accepting mp, nt and ŋg.
    for token in ("mb", "nd", "mp", "nt", "ŋg"):
        assert merkmal.is_segment(token), token
        assert "pre-nasalized" in merkmal.get_features(token), token

    # Prenasalisation needs a following non-nasal obstruent: geminates and the
    # labial-velar nasal are not prenasalised segments.
    for token in ("mm", "nn", "ŋm"):
        assert "pre-nasalized" not in merkmal.get_features(token), token
    assert "geminate" in merkmal.get_features("mm")
    # A doubled vowel is one vowel written twice, not a glide from /a/ to /a/.
    assert "geminate" in merkmal.get_features("aa")


def test_normalization_is_the_same_in_every_build() -> None:
    # Issue #3: a build without libutf8proc returned precomposed letters
    # decomposed. Normalization is compiled in now, and checked against
    # Python's own unicodedata wherever the Unicode versions agree.
    import unicodedata

    from merkmal import _native

    assert merkmal.HAVE_UTF8PROC is True
    assert bool(_native.HAVE_UTF8PROC)
    assert merkmal.UNICODE_VERSION == _native.UNICODE_VERSION
    assert merkmal.normalize("ḛ") == "ḛ"
    assert merkmal.normalize("y\u0303") == "ỹ"
    assert merkmal.normalize("gỹnh") == "ɡỹnh"
    # Tokens come back in NFD, the tokenizer's form, in every build.
    assert merkmal.segment_ipa("gỹnh") == ["g", "y\u0303", "n", "h"]
    assert merkmal.normalize("u\u0308\u0324") == unicodedata.normalize("NFC", "u\u0308\u0324")
    if unicodedata.unidata_version == merkmal.UNICODE_VERSION:
        for text in ("ǘ", "ṏ", "ȫ", "ệ", "a\u0323\u0302", "ɔ\u0303\u0301", "가"):
            assert merkmal.normalize(text) == unicodedata.normalize("NFC", text), text


def _one_letter_vowels(system: str) -> list[str]:
    """Every vowel the system's inventory spells with a single code point."""
    inventory = Path(__file__).resolve().parents[2] / "data" / "models" / system / "inventory.tsv"
    vowels = []
    for line in inventory.read_text(encoding="utf-8").splitlines()[1:]:
        grapheme, _, name = line.partition("\t")
        if len(grapheme) == 1 and name.endswith(" vowel"):
            vowels.append(grapheme)
    return vowels


@requires_checkout
@pytest.mark.parametrize("system", ["descriptive", "distinctive"])
def test_every_vowel_letter_can_be_part_of_a_vowel_cluster(system: str) -> None:
    # Issue #2: German ɔʏ̯ and ʏɐ were unknown while ɔɪ̯ and ɪɐ read, because
    # ʏ was missing from the list of letters that may open a vowel component.
    # The defect is a class, not three graphemes, so test the class: any
    # one-letter vowel the inventory has must work as either element of a
    # two-vowel cluster and as a non-syllabic offglide.
    vowels = _one_letter_vowels(system)
    assert {"ʏ", "ʮ", "ʯ", "ɿ", "ʅ"} <= set(vowels)
    missing = [
        token
        for first in vowels
        for second in vowels
        for token in (first + second, first + second + "̯")
        if not merkmal.is_segment(token, system=system)
    ]
    assert missing == []


def test_german_front_rounded_diphthongs() -> None:
    for token in ("ɔʏ", "ɔʏ̯", "ʏɐ"):
        assert merkmal.is_segment(token), token
        assert "diphthong" in merkmal.get_features(token), token
    # A closing diphthong with a rounded offglide sits next to its unrounded twin.
    assert merkmal.distance("ɔʏ̯", "ɔɪ̯") < merkmal.distance("ɔʏ̯", "aɪ̯")


@pytest.mark.parametrize("system", merkmal.list_systems())
def test_precomposed_rhotic_vowels_read_as_their_diacritic_spelling(system: str) -> None:
    for letter, spelled in (("ɚ", "ə˞"), ("ɝ", "ɜ˞")):
        assert merkmal.is_segment(letter, system=system), letter
        assert merkmal.get_features(letter, system=system) == merkmal.get_features(
            spelled, system=system
        )
    # The tokenizer reports what the caller wrote.
    assert merkmal.segment_ipa("bɝd") == ["b", "ɝ", "d"]


@requires_checkout
@pytest.mark.parametrize("system", ["descriptive", "distinctive"])
def test_a_place_diacritic_replaces_the_base_place(system: str) -> None:
    # Diacritic synthesis was purely additive, so `n` + dental U+032A sat at two
    # points of the coronal scale and was refused. `n̪` read only because it is
    # an inventory row; stacks the inventory does not list failed.
    for token in ("ɹ̪", "d̪̤", "n̪̊", "n̪̊ʰ", "t̪ʲʰ", "t̪ˠʰ", "ɾ̪"):
        features = merkmal.get_features(token, system=system)
        assert "dental" in features, token
        assert "alveolar" not in features, token
        assert {"anterior", "distributed"} <= features, token
        assert "non-distributed" not in features, token

    # Synthesis must agree with the inventory wherever both can answer. Ring
    # above and ring below are the same diacritic, and no row spells dental
    # plus ring above, so each such spelling of a row goes through synthesis.
    inventory = Path(__file__).resolve().parents[2] / "data" / "models" / system / "inventory.tsv"
    checked = 0
    for line in inventory.read_text(encoding="utf-8").splitlines()[1:]:
        row = line.partition("\t")[0]
        if "̪̥" not in row:
            continue
        respelled = row.replace("̪̥", "̪̊")
        assert merkmal.get_features(respelled, system=system) == merkmal.get_features(
            row, system=system
        ), row
        checked += 1
    assert checked >= 5

    # A base with no coronal place keeps the additive reading: p̪ is labiodental.
    assert "labio-dental" in merkmal.get_features("p̪", system=system)


@pytest.mark.parametrize("token", ["s̪̩̯", "ts̪̻̺", "a̟̠", "e̝̞", "ɔ̹̜", "e̘̙"])
def test_contradictory_diacritics_are_refused(token: str) -> None:
    # Opposite values of one property are a contradiction, not a combination.
    # They used to resolve and score 0.0 against the segment with either mark.
    assert not merkmal.is_segment(token, system="distinctive")


@pytest.mark.parametrize("system", ["descriptive", "distinctive"])
def test_a_tie_bar_reaches_the_complex_segment_synthesizer(system: str) -> None:
    # The inventory lookup stripped tie bars and the synthesizer did not, so
    # `tʂ` read and `t͡ʂ` did not.
    for tied in ("t͡ʂ", "d͡ʐ", "k͡p", "ɡ͡b", "t͡ʂʰ"):
        untied = tied.replace("͡", "")
        assert merkmal.get_features(tied, system=system) == merkmal.get_features(
            untied, system=system
        ), tied


@pytest.mark.parametrize(
    ("written", "canonical"),
    [("aˁ", "aˤ"), ("xˁ", "xˤ"), ("aːˁ", "aːˤ"), ("ε", "ɛ"), ("εː", "ɛː")],
)
def test_lookalike_spellings_read_as_the_ipa_letter(written: str, canonical: str) -> None:
    assert merkmal.get_features(written) == merkmal.get_features(canonical)


def test_embedded_nul_is_refused_rather_than_truncated() -> None:
    # The library reads its arguments as C strings. "p\x00junk" used to reach it
    # as "p", so every call answered for an input the caller never passed:
    # is_segment said True and distance said 0.0.
    with pytest.raises(ValueError, match="NUL"):
        merkmal.is_segment("p\x00junk")
    with pytest.raises(ValueError, match="NUL"):
        merkmal.get_features("p\x00")
    with pytest.raises(ValueError, match="NUL"):
        merkmal.distance("p", "p\x00b")
    with pytest.raises(ValueError, match="NUL"):
        merkmal.sound_distance(["consonant\x00"], ["consonant"])
    with pytest.raises(ValueError, match="NUL"):
        merkmal.Registry().add_model_text("@model toy\x00\n@type categorical\n")


def test_contract_holds_on_every_path() -> None:
    # An unknown weight preset is refused even where an answer needs no scoring:
    # a grapheme against itself, and a tone against a segment.
    for a, b in [("a", "a"), ("a", "¹"), ("a", "e")]:
        with pytest.raises(ValueError):
            merkmal.distance(a, b, node_weights="bogus")

    # A malformed grapheme is a ValueError, as documented, and a ParseError,
    # which is also a NativeError.
    for grapheme in ("aːːː", "a¹²³⁴"):
        with pytest.raises(merkmal.ParseError):
            merkmal.get_features(grapheme)
    assert issubclass(merkmal.ParseError, ValueError)
    assert issubclass(merkmal.ParseError, merkmal.NativeError)

    # A feature name too long to be prefixed is refused as malformed, not
    # reported as running out of memory.
    registry = merkmal.Registry()
    long_name = "f" * 120
    registry.add_model_text(
        "@model longlabel\n@type categorical\n@validation permissive\n"
        f"grapheme a vowel {long_name}\ngrapheme i vowel\n"
    )
    with pytest.raises(merkmal.ParseError):
        registry.get_features("ai", system="longlabel")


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


def test_cluster_vectors_carry_their_parts() -> None:
    for system in ("distinctive", "descriptive"):
        labels = merkmal.vector_labels(system=system)
        parts = labels.index("components")
        segment = labels[:parts]
        assert list(labels[parts + 1 : parts + 1 + len(segment)]) == [f"c1:{x}" for x in segment]
        assert len(labels) == len(segment) * 4 + 1
        # A segment has no parts and empty part blocks.
        p = merkmal.feature_vector("p", system=system)
        assert p[parts] == 0.0 and not any(p[parts + 1 :])
        # Two diphthongs differ in their parts, so their vectors differ.
        ai = merkmal.feature_vector("ai", system=system)
        assert ai[parts] == 2.0
        assert ai != merkmal.feature_vector("au", system=system)
        # The vector separates whatever the distance separates.
        for a, b in [("ai", "au"), ("ai", "ai¹"), ("ntʰ", "mpʰ"), ("ai", "a")]:
            assert merkmal.distance(a, b, system=system) > 0.0
            left = merkmal.feature_vector(a, system=system)
            assert left != merkmal.feature_vector(b, system=system)
        # The fixed-space value for two segments is over the segment columns.
        b = merkmal.feature_vector("b", system=system)
        assert merkmal.fixed_space_distance("p", "b", system=system) == sum(
            abs(x - y) for x, y in zip(p[:parts], b[:parts], strict=True)
        ) / parts
    if merkmal.DATA_PROFILE == "full":
        assert "components" not in merkmal.vector_labels(system="phoible")


def test_long_input_costs_are_bounded() -> None:
    import unicodedata

    # Diagnosis tries prefixes up to 256 bytes, so a long refused input is
    # answered without resolving every prefix of it.
    report = merkmal.diagnose("a" + "\u0303" * 2000 + "@")
    assert not report["ok"] and report["offset"] <= 257

    # A long run of marks is put in canonical order, as unicodedata does.
    run = "a" + "\u0301\u0323\u0308" * 200
    assert "".join(merkmal.segment_ipa(run)) == unicodedata.normalize("NFD", run)


def test_cli_segment_and_normalize_honour_the_system_option(
    capsys: pytest.CaptureFixture[str],
) -> None:
    assert main(["segment", "tʃʰa"]) == 0
    assert capsys.readouterr().out.split() == ["t", "ʃʰ", "a"]
    assert main(["--system", "distinctive", "segment", "tʃʰa"]) == 0
    assert capsys.readouterr().out.split() == ["tʃʰ", "a"]
    with pytest.raises(SystemExit) as raised:
        main(["--system", "phoible", "normalize", "a"])
    assert raised.value.code == 2


def test_runtime_model_header_is_unambiguous() -> None:
    body = "@type categorical\ngrapheme X consonant voiceless bilabial stop\n"
    for text in (
        "@model a\n@model b\n" + body,  # a second name would replace the first
        "@model a b\n" + body,  # a second word would be dropped
        "@model a\n" + body + "grapheme + consonant voiced bilabial stop\n",
    ):
        with pytest.raises(merkmal.ParseError):
            merkmal.Registry().add_model_text(text)


def test_a_mark_repeated_on_one_letter_is_refused() -> None:
    # A mark written twice on one letter adds nothing, so the label is refused
    # rather than read as the label with the mark once. PHOIBLE is not in the
    # cc-by profile.
    systems = [s for s in ("distinctive", "descriptive", "phoible") if s in merkmal.list_systems()]
    for system in systems:
        for grapheme in (
            "tʰʰ",  # tʰʰ
            "tʰʷʰ",  # tʰʷʰ: the repeat need not be adjacent
            "ã̃",  # ã̃
            "ⁿⁿt",  # ⁿⁿt
            "á́",  # á́
        ):
            with pytest.raises(merkmal.ParseError):
                merkmal.get_features(grapheme, system=system)
    # The same mark on two letters marks each of them, and the length mark
    # may be doubled.
    for grapheme in ("t̥ʃ̥", "kʷkʷ", "ʰkʰ", "aːː"):
        assert merkmal.get_features(grapheme, system="distinctive")


def test_a_stress_mark_ends_a_token() -> None:
    # A stress mark marks the syllable; inside a word it used to attach, as a
    # modifier letter, to the segment before it ("paˈta" gave "aˈ").
    for text in ("paˈta", "paˌta", "ˈpata"):
        assert merkmal.segment_ipa(text) == ["p", "a", "t", "a"]
        assert merkmal.system_segment_ipa(text, system="distinctive") == ["p", "a", "t", "a"]


def test_tone_merge_is_linear() -> None:
    # Each tone used to walk back over every earlier token of its word, so this
    # input took minutes; it now takes well under a second.
    n = 20000
    start = time.perf_counter()
    merged = merkmal.segment_ipa_merged("t" * n + " ⁵ t" * n)
    assert time.perf_counter() - start < 10
    assert len(merged) == 3 * n


def test_mark_order_does_not_change_a_lookup() -> None:
    # Canonically equivalent spellings are one segment. Compiled keys are in
    # canonical order, and the lookup did not reorder the query's marks, so
    # "ɤ̞̟̃" with its marks written in another order missed its row and was
    # synthesized from the diacritics as a different vowel.
    listed = "ɤ̞̟̃"
    reordered = "ɤ̞̟̃"
    assert merkmal.get_features(reordered) == merkmal.get_features(listed)
    assert merkmal.distance(reordered, listed) == 0.0


def test_coverage_reports_a_pair_that_shares_nothing() -> None:
    # Duration has a default level, and two segments unmarked for length were
    # compared on it, so every categorical pair shared a dimension: a pair of
    # unrelated labels came back as 0.0 with coverage 1.0 and comparability ok.
    registry = merkmal.Registry()
    registry.add_model_text(
        "@model unrelated\n@type categorical\n@validation permissive\n"
        "grapheme X foo\ngrapheme Y bar\n"
    )
    result = merkmal.Comparison(
        *merkmal._native.distance_with_coverage(
            "X", "Y", system="unrelated", registry=registry._handle
        )
    )
    assert result.coverage == 0.0
    assert result.comparability == "no-shared-dimension"
    # One difference and nothing else is the whole of the comparison.
    assert merkmal.sound_distance(["voiced"], ["voiceless"]) == 1.0
    # Length is still compared when one side marks it.
    assert merkmal.distance("a", "aː") > 0.0


def test_glides_are_vocoids_in_the_default_system() -> None:
    # distinctive had only the vowel/consonant dimension, so /w/ was nearer
    # /b/ (0.39) and /g/ than /u/ (0.58). It keeps that major class, which
    # alignment relies on, and has a glide dimension besides.
    assert merkmal.distance("w", "u") < merkmal.distance("w", "b")
    assert merkmal.distance("j", "i") < merkmal.distance("j", "d")


def test_the_nucleus_is_the_most_sonorous_part() -> None:
    # The first part was always the nucleus, so a rising diphthong was nearer
    # its glide: d(ia, a) = 0.30 > d(ia, i) = 0.22.
    for system in ("distinctive", "descriptive"):
        for cluster, nucleus, glide in (("ia", "a", "i"), ("ua", "a", "u"), ("ai", "a", "i")):
            to_nucleus = merkmal.distance(cluster, nucleus, system=system)
            assert to_nucleus < merkmal.distance(cluster, glide, system=system)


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


def test_trills_are_not_approximants() -> None:
    # Once continuant read the derived label, which a trill carries, nothing in
    # distinctive separated r from ɹ.
    for trill, approximant in (("r", "ɹ"), ("ʙ", "β̞"), ("ʀ", "ʁ̞")):
        assert merkmal.distance(trill, approximant) > 0.0
@requires_full_data
def test_valued_systems_read_marks_as_their_tables_do() -> None:
    # A mark the system has no learned effect for is refused, not ignored:
    # pbase-jfh read p-aspirated as p, PHOIBLE read t-unreleased as t.
    with pytest.raises(NotImplementedError):
        merkmal.distance("t", "t̚", system="phoible")
    # Learned marks still distinguish: aspiration, ejection, labialization.
    for system in ("phoible", "pbase-spe"):
        for base, marked in (("p", "pʰ"), ("k", "kʼ"), ("t", "tʷ")):
            assert merkmal.distance(base, marked, system=system) > 0.0
    # PHOIBLE's tone rows carry tone=+ and nothing else, so two of them were
    # always equal; a tone row against a segment stays cross-tier.
    with pytest.raises(NotImplementedError):
        merkmal.distance("˥", "˩", system="phoible")
    assert merkmal.distance_with_coverage("˥", "a", system="phoible").comparability == (
        "cross-tier"
    )
    # PHOIBLE spells prenasalized stops with a full nasal letter; the
    # modifier-letter spelling reads as that row, with the homorganic nasal.
    assert merkmal.distance("ⁿd", "nd", system="phoible") == 0.0
    assert merkmal.distance("ⁿb", "mb", system="phoible") == 0.0
    assert merkmal.distance("ⁿg", "ŋg", system="phoible") == 0.0
    # Length is under Length in every system, so ignore-length drops it.
    for system in ("phoible", "pbase-spe"):
        assert merkmal.distance("a", "aː", system=system, node_weights="ignore-length") == 0.0


@requires_full_data
def test_pbase_cell_codes_are_read_as_pbase_defines_them() -> None:
    # UFT's x and o (a node present or absent) are a contrast; they were read
    # as one midpoint and never compared.
    vowel = merkmal.get_features("a", system="pbase-uftc")
    consonant = merkmal.get_features("p", system="pbase-uftc")
    assert "vocalic=+" in vowel and "vocalic=-" in consonant
    # n (does not apply) is 0, which is not compared; it used to be a value
    # halfway between + and -.
    assert "lateral=0" in merkmal.get_features("p", system="pbase-spe")


def test_only_null_is_the_default_weight_preset() -> None:
    # "" and "None" were read as the default, so a name built from a missing
    # value silently became the default.
    for name in ("", "None"):
        with pytest.raises(ValueError):
            merkmal.distance("a", "e", node_weights=name)
    assert merkmal.distance("a", "e", node_weights=None) == merkmal.distance("a", "e")


def test_tabs_and_newlines_separate_tokens() -> None:
    # They came out as tokens of their own.
    assert merkmal.segment_ipa("pa\tta\n") == ["p", "a", "t", "a"]
    assert merkmal.system_segment_ipa("t\ts\na", system="distinctive") == ["t", "s", "a"]


def test_the_palatal_fricative_is_not_a_sibilant() -> None:
    # CLTS (v1.4.1 and v2.3.1) names ç "voiceless palatal sibilant fricative", but not its
    # voiced partner ʝ, so the voicing pair cost twice the velar one.
    for system in ("distinctive", "descriptive"):
        assert "sibilant" not in merkmal.get_features("ç", system=system)
        assert math.isclose(
            merkmal.distance("ç", "ʝ", system=system), merkmal.distance("x", "ɣ", system=system)
        )


def test_abstract_segments_take_node_weights_like_distance() -> None:
    # The bundle methods called the preset `weights` where every other
    # function calls it `node_weights`.
    a = merkmal.AbstractSegment.from_grapheme("a")
    preset = a.compare("aː", node_weights="ignore-length")
    assert preset.distance == merkmal.distance("a", "aː", node_weights="ignore-length")
    assert a.compatible_graphemes(node_weights="ignore-length")
    # The former name still works, with a warning, and not with both.
    with pytest.warns(DeprecationWarning):
        assert a.compare("aː", weights="ignore-length") == preset
    with pytest.raises(TypeError):
        a.compare("aː", weights="flat", node_weights="flat")


@requires_full_data
def test_is_segment_stays_total_on_valued_unsupported_marks() -> None:
    # Valued systems refuse tone and diacritics whose effect they cannot learn
    # with MK_ERR_UNSUPPORTED_MODEL; is_segment must return False rather than
    # raising NotImplementedError.
    assert not merkmal.is_segment("pˀ", system="pbase-spe")
    assert not merkmal.is_segment("kˀ", system="pbase-spe")
    assert not merkmal.is_segment("a⁵⁵", system="phoible")
    assert not merkmal.is_segment("³¹", system="phoible")
    assert merkmal.is_segment("tʰ", system="phoible")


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


@requires_checkout_data
def test_golden_phonology_relations() -> None:
    """Shared phonological ordering claims checked across C, Python and R."""
    path = _CHECKOUT / "tests" / "golden" / "relations.tsv"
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


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_vowels_are_voiced_unless_devoiced(system: str) -> None:
    features = set(merkmal.get_features("a", system=system))
    assert "voiced" in features
    devoiced = set(merkmal.get_features("ḁ", system=system))
    assert "voiced" not in devoiced
