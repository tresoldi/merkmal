"""Registries and runtime models."""

from __future__ import annotations

import math

import merkmal
import pytest
from conftest import requires_native

pytestmark = requires_native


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
                "@geometry merkmal-default",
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
    # The same labels as descriptive's p and b, so the same distance: class
    # features are derived for runtime rows as for built-in ones.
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


def test_runtime_model_rejects_unavailable_geometry() -> None:
    registry = merkmal.Registry()
    with pytest.raises(NotImplementedError, match="unsupported runtime geometry"):
        registry.add_model_text(
            "@model toy\n@type categorical\n@geometry merkmal-deep\n"
            "grapheme X consonant stop\n"
        )


def test_registry_and_module_share_one_implementation() -> None:
    """A Registry method is the module-level call pointed at that registry.

    Both go through one C function that differs only in the registry pointer
    it reads, so the two cannot drift apart.
    """
    registry = merkmal.Registry()

    # Omitting the system uses the same default on both paths.
    assert registry.get_features("p") == merkmal.get_features("p")
    assert registry.is_segment("a") == merkmal.is_segment("a")
    assert registry.inventory() == merkmal.inventory()
    assert "p" in merkmal.inventory(system="descriptive")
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
    assert not diag.ok and diag.offending == "q"
    cmp = registry.distance_with_coverage("p", "b", system="toy")
    assert cmp.distance > 0.0 and 0.0 < cmp.coverage <= 1.0 and cmp.comparability == "ok"
    assert not hasattr(registry, "compatibility_dissimilarity")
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
                "@geometry merkmal-default",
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


def test_a_duplicate_system_name_is_refused() -> None:
    """A second system under an existing name is refused.

    `mk_registry_get_system` returns the first match, so a second `descriptive`
    would be unreachable for the rest of the registry's life while the caller
    was told it had been registered.

    The exception type is `ValueError` because it comes from the status, not
    from whether the C library produced a diagnostic string.
    """
    model = (
        "@model toy\n"
        "@type categorical\n"
        "@geometry merkmal-default\n"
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


def test_runtime_model_header_is_unambiguous() -> None:
    body = "@type categorical\ngrapheme X consonant voiceless bilabial stop\n"
    for text in (
        "@model a\n@model b\n" + body,  # a second name would replace the first
        "@model a b\n" + body,  # a second word would be dropped
        "@model a\n" + body + "grapheme + consonant voiced bilabial stop\n",
    ):
        with pytest.raises(merkmal.ParseError):
            merkmal.Registry().add_model_text(text)


def test_runtime_model_geometry_validation() -> None:
    rows = (
        "grapheme X consonant voiceless bilabial stop\n"
        "grapheme Y consonant voiced bilabial stop\n"
    )
    registry = merkmal.Registry()
    registry.add_model_text(f"@model toy\n@type categorical\n@geometry merkmal-default\n{rows}")
    assert registry.distance("X", "Y", system="toy") > 0.0
    with pytest.raises(NotImplementedError):
        merkmal.Registry().add_model_text(
            f"@model toy\n@type categorical\n@geometry clements-hume\n{rows}"
        )


def test_candidate_set_compare_rejects_different_registries() -> None:
    rows = (
        "grapheme X consonant voiceless bilabial stop\n"
        "grapheme Y consonant voiced bilabial stop\n"
    )
    reg_a = merkmal.Registry()
    reg_b = merkmal.Registry()
    reg_a.add_model_text(f"@model toy\n@type categorical\n{rows}")
    reg_b.add_model_text(f"@model toy\n@type categorical\n{rows}")
    set_a = merkmal.CandidateSet(["X"], system="toy", registry=reg_a)
    set_b = merkmal.CandidateSet(["Y"], system="toy", registry=reg_b)
    with pytest.raises(ValueError, match="different systems"):
        set_a.compare(set_b)


def test_runtime_model_text_may_start_with_a_byte_order_mark() -> None:
    """A file saved with a UTF-8 byte order mark and read as plain UTF-8
    starts with U+FEFF, which is not part of the first directive."""
    text = "@model marked\n@type categorical\ngrapheme X consonant voiceless bilabial stop\n"
    marked, plain = merkmal.Registry(), merkmal.Registry()
    assert marked.add_model_text("\ufeff" + text) == "marked"
    plain.add_model_text(text)
    assert marked.system_fingerprint(system="marked") == plain.system_fingerprint(system="marked")
