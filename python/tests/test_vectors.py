"""Fixed-width feature vectors."""

from __future__ import annotations

from pathlib import Path

import merkmal
import pytest
from conftest import requires_checkout, requires_full_data, requires_native

pytestmark = requires_native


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


@requires_checkout
def test_feature_vectors_are_lossless() -> None:
    """Graphemes with equal vectors are at distance zero, in every system.

    So a vector carries every dimension the scorer reads: without the vowel
    dimensions, /a/ and /e/ in `distinctive` would share one.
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
