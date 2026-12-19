"""The package surface: systems, versions, fingerprints, errors and input contracts."""

from __future__ import annotations

import hashlib

import merkmal
import pytest
from conftest import requires_full_data, requires_native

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
    assert payload.splitlines()[-1] == "behavior_version=10"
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


def test_operation_fingerprint_validates_the_options_that_change_results() -> None:
    # A configuration that sets none of the scoring options keeps the digest
    # the schema has always given it (bench/system_fingerprints.tsv).
    default_payload, _ = merkmal.operation_fingerprint()
    assert '"missingness_policy":"default"' in default_payload
    assert '"tokenization_policy":"default"' in default_payload
    assert merkmal.operation_fingerprint(missing="system") == merkmal.operation_fingerprint()
    # Each option is recorded, and different values give different digests.
    digests = {
        merkmal.operation_fingerprint(**options)[1]
        for options in (
            {},
            {"missing": "joint"},
            {"missing": "joint", "unknown": "half"},
            {"inapplicable": "full"},
            {"tokenization": "system"},
            {"tokenization": "orthographic"},
            {"node_weights": "segmental"},
        )
    }
    assert len(digests) == 7
    payload, digest = merkmal.operation_fingerprint(missing="joint", unknown="half")
    assert '"missingness_policy":"missing=joint;unknown=half;inapplicable=missing"' in payload
    # The R package's tests hold these digests too.
    assert digest == "3cded8a775192fd5a0a149a99ea034ee9d07c03d264ae679207ae84c4f08691a"
    assert (
        merkmal.operation_fingerprint(
            tokenization="orthographic-merged", inapplicable="full", node_weights="flat", gap="1"
        )[1]
        == "0d4e3a65b03d04507787e99270639a01c86b6855089efd82aa494c4a46e9a55e"
    )
    # A caller's own options are recorded verbatim.
    payload, _ = merkmal.operation_fingerprint(gap_cost="0.5")
    assert '"options":{"gap_cost":"0.5"}' in payload
    # Unknown presets, policies and tokenizations are refused, naming the
    # valid ones.
    with pytest.raises(ValueError, match="unknown weight preset 'bogus'; valid presets: balanced"):
        merkmal.operation_fingerprint(node_weights="bogus")
    with pytest.raises(ValueError, match="valid policies: system, joint, half, full"):
        merkmal.operation_fingerprint(missing="skip")
    with pytest.raises(ValueError, match="invalid unknown policy 'joint'"):
        merkmal.operation_fingerprint(unknown="joint")
    with pytest.raises(ValueError, match="valid tokenizations: orthographic"):
        merkmal.operation_fingerprint(tokenization="words")
    with pytest.raises(KeyError, match="unknown system 'nope'"):
        merkmal.operation_fingerprint(system="nope")
    with pytest.raises(TypeError):
        merkmal.operation_fingerprint("descriptive")  # type: ignore[misc]


def test_options_are_keyword_only_and_signatures_are_public() -> None:
    import inspect

    for name in merkmal.__all__:
        value = getattr(merkmal, name)
        if not callable(value) or isinstance(value, type):
            continue
        signature = inspect.signature(value)
        assert value.__doc__, name
        assert "registry" not in signature.parameters or name in {
            "matching",
            "shared_features",
            "minimal_matrix",
        }, name
        for parameter in signature.parameters.values():
            if parameter.name in {"system", "node_weights", "missing", "unknown", "inapplicable"}:
                assert parameter.kind is inspect.Parameter.KEYWORD_ONLY, (name, parameter.name)
    for name, method in inspect.getmembers(merkmal.Registry, inspect.isfunction):
        if name.startswith("_"):
            continue
        assert method.__doc__, name
        for parameter in inspect.signature(method).parameters.values():
            if parameter.name in {"system", "node_weights", "missing", "unknown", "inapplicable"}:
                assert parameter.kind is inspect.Parameter.KEYWORD_ONLY, (name, parameter.name)
    with pytest.raises(TypeError):
        merkmal.distance("p", "b", "phoible")  # type: ignore[misc]
    with pytest.raises(TypeError):
        merkmal.get_features("p", "phoible")  # type: ignore[misc]
    with pytest.raises(TypeError):
        merkmal.Registry().distance("p", "b", "phoible")  # type: ignore[misc]
    for removed in (
        "compatibility_dissimilarity",
        "geometry_distance",
        "load_geometry",
        "Geometry",
        "GeometryError",
    ):
        assert not hasattr(merkmal, removed), removed


def test_weight_presets_are_listed() -> None:
    presets = merkmal.weight_presets()
    assert "flat" in presets and "ignore-tone" in presets
    for preset in presets:
        assert merkmal.distance("p", "b", node_weights=preset) >= 0.0


def test_errors_name_what_failed() -> None:
    with pytest.raises(ValueError, match=r"^distance: unknown grapheme 'xx%' \(second argument\)"):
        merkmal.distance("p", "xx%")
    with pytest.raises(ValueError, match=r"^compare: unknown grapheme 'xx%' \(first argument\)$"):
        merkmal.compare("xx%", "p")
    with pytest.raises(
        ValueError, match=r"^distance_with_coverage: unknown grapheme 'xx%' \(second argument\)$"
    ):
        merkmal.distance_with_coverage("p", "xx%")
    with pytest.raises(KeyError, match="unknown system 'nope'; valid systems: descriptive, "):
        merkmal.distance("p", "b", system="nope")
    with pytest.raises(ValueError, match="unknown weight preset 'nope'; valid presets: "):
        merkmal.distance_matrix(["p"], node_weights="nope")
    with pytest.raises(ValueError, match=r"unknown grapheme 'xx%' \(other\[0\]\)"):
        merkmal.distance_matrix(["p"], ["xx%"])
    with pytest.raises(ValueError, match=r"^matching: unknown column 'voiced'$"):
        merkmal.matching("voiced=+")
    with pytest.raises(merkmal.ParseError, match=r"^matching: column 'voice' given twice$"):
        merkmal.matching("voice=+;voice=-")
    with pytest.raises(merkmal.ParseError, match="column 'voice' given twice"):
        merkmal.AbstractSegment("voice=+; voice = +")
    with pytest.raises(merkmal.ParseError, match="cell voice='x' does not parse"):
        merkmal.AbstractSegment.from_grapheme("p").with_cells(voice="x")
    with pytest.raises(ValueError, match=r"unknown grapheme 'xx%' \(graphemes\[1\]\)"):
        merkmal.shared_features(["p", "xx%"])
    with pytest.raises(ValueError, match=r"unknown grapheme 'xx%' \(anchor\)"):
        merkmal.AbstractSegment("voice=+").compatible_graphemes(anchor="xx%")
    with pytest.raises(ValueError, match=r"unknown grapheme 'xx%' \(candidates\)"):
        merkmal.CandidateSet(["p", "xx%"])
    # Blanks around names, cells and separators are not part of a query.
    assert merkmal.matching(" vocoid = - ; voice=- ") == merkmal.matching("vocoid=-;voice=-")


@requires_full_data
def test_error_messages_come_from_the_c_library() -> None:
    """Error messages begin with mk_status_string's text and name the input."""
    with pytest.raises(KeyError, match="unknown system"):
        merkmal.get_features("p", system="no-such-system")
    with pytest.raises(ValueError, match="unknown grapheme"):
        merkmal.get_features("not-ipa")
    with pytest.raises(merkmal.SourceMarkerError, match="source markup"):
        merkmal.get_features("<?>")
    with pytest.raises(ValueError, match="unknown weight preset 'no-such-preset'"):
        merkmal.distance("p", "b", node_weights="no-such-preset")
    with pytest.raises(NotImplementedError, match="unsupported grapheme 'a⁵⁵'"):
        merkmal.get_features("a⁵⁵", system="phoible")


def test_normalization_is_the_same_in_every_build() -> None:
    # Normalization is compiled in, so a build with or without libutf8proc
    # returns the same strings; it is checked against Python's own unicodedata
    # wherever the Unicode versions agree.
    import unicodedata

    from merkmal import _native

    assert merkmal.UNICODE_VERSION == _native.UNICODE_VERSION
    assert not hasattr(merkmal, "HAVE_UTF8PROC")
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
    assert not report.ok and report.offset <= 257

    # A long run of marks is put in canonical order, as unicodedata does.
    run = "a" + "\u0301\u0323\u0308" * 200
    assert "".join(merkmal.segment_ipa(run)) == unicodedata.normalize("NFD", run)
