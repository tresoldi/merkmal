"""The package surface: systems, versions, fingerprints, errors and input contracts."""

from __future__ import annotations

import hashlib
from pathlib import Path

import merkmal
import pytest
from conftest import requires_checkout, requires_full_data, requires_native

pytestmark = requires_native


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
    assert payload.splitlines()[-1] == "behavior_version=9"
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


@requires_checkout
def test_alternative_geometry_is_explicit_and_fingerprinted() -> None:
    geometry = merkmal.load_geometry(
        Path(__file__).resolve().parents[2] / "data" / "geometries" / "merkmal-deep.json"
    )
    assert geometry.name == "merkmal-deep"
    assert len(geometry.digest) == 64
    assert merkmal.geometry_distance("p", "b", geometry=geometry, system="descriptive") > 0.0
    payload, digest = merkmal.operation_fingerprint(system="descriptive", geometry=geometry)
    assert geometry.digest in payload
    assert len(digest) == 64


@requires_checkout
def test_loaded_geometry_matches_native_leaf_scorer() -> None:
    geometry = merkmal.load_geometry(
        Path(__file__).resolve().parents[2] / "data" / "geometries" / "merkmal-default.json"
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
        "balanced",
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


@requires_full_data
def test_error_messages_come_from_the_c_library() -> None:
    """Error messages are mk_status_string's text, not the wrapper's own words."""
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


def test_normalization_is_the_same_in_every_build() -> None:
    # Normalization is compiled in, so a build with or without libutf8proc
    # returns the same strings; it is checked against Python's own unicodedata
    # wherever the Unicode versions agree.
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


def test_embedded_nul_is_refused_rather_than_truncated() -> None:
    # The library reads its arguments as C strings, so "p\x00junk" would reach
    # it as "p" and every call would answer for an input the caller never
    # passed. The wrapper refuses it instead.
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


def test_long_input_costs_are_bounded() -> None:
    import unicodedata

    # Diagnosis tries prefixes up to 256 bytes, so a long refused input is
    # answered without resolving every prefix of it.
    report = merkmal.diagnose("a" + "\u0303" * 2000 + "@")
    assert not report["ok"] and report["offset"] <= 257

    # A long run of marks is put in canonical order, as unicodedata does.
    run = "a" + "\u0301\u0323\u0308" * 200
    assert "".join(merkmal.segment_ipa(run)) == unicodedata.normalize("NFD", run)
