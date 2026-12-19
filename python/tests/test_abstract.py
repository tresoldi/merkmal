"""Abstract segments: feature bundles with unspecified values."""

from __future__ import annotations

import math
import random
from pathlib import Path

import merkmal
import pytest
from conftest import requires_checkout, requires_full_data, requires_native

pytestmark = requires_native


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
    assert cmp.comparability == "no-shared-dimension"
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
    """The legal values of a cell: a privative column (whose only value is
    `+`) has none but `+` and `0`, so `?` there is `+|0`."""
    applicable = [v for v in values if not (binary and v == "n")]
    if values == ["+"]:
        assert cell in ("+", "0", "*"), cell  # canonical text of a privative cell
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
            g
            for g in _inventory(system)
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
            # The bounds run over the completions that compare something.
            results = [
                segment.with_cells(**dict(zip(names, combo, strict=True))).compare(other)
                for combo in itertools.product(*options)
            ]
            scores = [r.distance for r in results if r.coverage > 0.0]
            if not scores:
                assert got.minimum == got.maximum == 0.0
                assert got.comparability == "no-shared-dimension"
                checked += 1
                continue
            assert math.isclose(got.minimum, min(scores), abs_tol=1e-12), (system, edits, other)
            assert math.isclose(got.maximum, max(scores), abs_tol=1e-12), (system, edits, other)
            checked += 1


def test_abstract_segment_bounds_need_a_compared_dimension() -> None:
    """A completion that compares nothing is not a candidate for the bounds.

    One column may be "+" (against "-") or may not apply; every other column
    does not apply. The only completion that compares anything differs on its
    one dimension, so both bounds are 1, not the 0 of the empty comparison.
    """
    if merkmal.DATA_PROFILE != "full":
        return
    columns = dict(merkmal.AbstractSegment.columns(system="phoible"))
    p = merkmal.AbstractSegment.from_grapheme("p", system="phoible").cells
    name = next(k for k, v in p.items() if v == "-")
    text = ";".join(f"{k}=0" for k in columns if k != name) + f";{name}=+|0"
    got = merkmal.AbstractSegment(text, system="phoible").compare("p")
    assert got.minimum == 1.0 and got.maximum == 1.0
    nothing = merkmal.AbstractSegment(";".join(f"{k}=0" for k in columns), system="phoible")
    empty = nothing.compare("p")
    assert empty.minimum == empty.maximum == 0.0 and empty.comparability == "no-shared-dimension"


def test_abstract_segment_bounds_exact_on_sparse_bundles() -> None:
    """Brute force on bundles that leave most columns inapplicable, where
    completions comparing nothing are common: the bounds match the extremes
    over the completions that compare at least one dimension."""
    import itertools
    import random

    rng = random.Random(11)
    for system in merkmal.list_systems():
        columns = dict(merkmal.AbstractSegment.columns(system=system))
        if not all(set(v) <= {"+", "-", "n"} for v in columns.values()):
            continue  # valued systems only: binary columns, where 0 skips
        graphemes = []
        for g in _inventory(system)[:300]:
            try:  # fully specified segments only: a cluster is not one bundle
                cells = merkmal.AbstractSegment.from_grapheme(g, system=system).cells
            except Exception:  # noqa: BLE001
                continue
            if all(v not in ("?", "*") for v in cells.values()):
                graphemes.append(g)
        for _ in range(25):
            names = rng.sample(sorted(columns), 4)
            cells = {k: "0" for k in columns}
            for name in names:
                cells[name] = rng.choice(["+|0", "-|0", "+|-|0", "+", "0"])
            segment = merkmal.AbstractSegment(
                ";".join(f"{k}={v}" for k, v in cells.items()), system=system
            )
            other = rng.choice(graphemes)
            got = segment.compare(other)
            options = [cells[n].replace("|", "") for n in names]
            results = [
                segment.with_cells(**{n: v for n, v in zip(names, combo, strict=True)}).compare(
                    other
                )
                for combo in itertools.product(*options)
            ]
            scores = [r.distance for r in results if r.coverage > 0.0]
            if not scores:
                assert got.minimum == got.maximum == 0.0, (system, cells, other)
            else:
                assert math.isclose(got.minimum, min(scores), abs_tol=1e-12), (
                    system,
                    names,
                    other,
                )
                assert math.isclose(got.maximum, max(scores), abs_tol=1e-12), (
                    system,
                    names,
                    other,
                )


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


def test_compatible_graphemes_are_ranked_by_the_anchor() -> None:
    """A bundle edited from a segment lists the segments nearest that segment
    first; a covering bundle, those nearest its members on average; one parsed
    from text, the table's order. An explicit anchor overrides all three."""
    table = {g: i for i, g in enumerate(merkmal.inventory())}

    def ranked(found: list[str], anchors: list[str]) -> bool:
        keys = [
            (
                math.floor(
                    math.fsum(merkmal.distance(a, g) for a in anchors) / len(anchors) * 1e12 + 0.5
                ),
                table[g],
            )
            for g in found
        ]
        return keys == sorted(keys)

    voiced = merkmal.AbstractSegment("voice=+;vocoid=-")
    unranked = voiced.compatible_graphemes()
    assert unranked == sorted(unranked, key=table.__getitem__)
    by_p = voiced.compatible_graphemes(anchor="p")
    assert by_p[0] == "b" and sorted(by_p) == sorted(unranked) and ranked(by_p, ["p"])
    by_pt = voiced.compatible_graphemes(anchor=["p", "t"])
    assert ranked(by_pt, ["p", "t"])
    assert voiced.compatible_graphemes(anchor=[]) == unranked

    p = merkmal.AbstractSegment.from_grapheme("p")
    edited = p.with_cells(voice="+", labial_place="*", Manner="*")
    assert edited.compatible_graphemes() == edited.compatible_graphemes(anchor="p")
    assert edited.compatible_graphemes()[0] == "b"
    assert edited == merkmal.AbstractSegment(edited.text)  # the anchor is not identity

    cover = merkmal.AbstractSegment.covering(["t", "d", "s", "t"])
    assert cover.compatible_graphemes() == cover.compatible_graphemes(anchor=["t", "d", "s"])
    assert ranked(cover.compatible_graphemes(), ["t", "d", "s"])

    with pytest.raises(ValueError):
        voiced.compatible_graphemes(anchor="not-a-segment")
    with pytest.raises(TypeError):
        voiced.compatible_graphemes(node_weights="ignore-length")  # type: ignore[call-arg]


def test_abstract_segment_errors() -> None:
    blank = merkmal.AbstractSegment(system="distinctive")
    assert set(blank.cells.values()) == {"*"}
    with pytest.raises(ValueError):
        blank.with_cells(no_such_column="+")
    with pytest.raises(merkmal.NativeError):
        blank.with_cells(voice="maybe")
    with pytest.raises(NotImplementedError):
        merkmal.AbstractSegment.from_grapheme("ai", system="descriptive")


def test_abstract_segments_take_node_weights_like_distance() -> None:
    a = merkmal.AbstractSegment.from_grapheme("a")
    preset = a.compare("aː", node_weights="ignore-length")
    assert preset.distance == merkmal.distance("a", "aː", node_weights="ignore-length")
    with pytest.raises(TypeError):
        a.compare("aː", weights="ignore-length")  # type: ignore[call-arg]


def _privative(system: str) -> list[str]:
    return [c for c, v in merkmal.AbstractSegment.columns(system=system) if v == ["+"]]


def test_privative_columns_have_no_minus() -> None:
    """A privative column is present (+) or absent (0): `-` does not parse,
    `?` and `*` are `+|0`, and + against 0 is the largest difference."""
    assert len(_privative("descriptive")) == 39
    assert len(_privative("distinctive")) == 42
    for system in merkmal.list_systems():
        if system not in ("descriptive", "distinctive"):
            assert _privative(system) == [], system
    seg = merkmal.AbstractSegment
    with pytest.raises(merkmal.ParseError, match="spread_glottis is privative"):
        seg("spread_glottis=-")
    with pytest.raises(merkmal.ParseError, match="nasal is privative"):
        seg(system="distinctive").with_cells(nasal="+|-")
    with pytest.raises(ValueError):
        seg("spread_glottis=-|0")
    assert seg("spread_glottis=?").cells["spread_glottis"] == "*"
    assert seg("spread_glottis=+|0") == seg("spread_glottis=*")
    assert seg("voice=-").cells["voice"] == "-"
    assert seg("spread_glottis=+").compare(seg("spread_glottis=0")).distance == 1.0
    assert seg().compare(seg()).maximum == 1.0
    assert seg().compare("p").maximum <= 1.0


def _random_bundle(rng: random.Random, system: str, rows: list[str]) -> merkmal.AbstractSegment:
    """A random bundle: all open, or a row's bundle with random columns
    widened to `*`, `?` or `0`, or set to a random legal value."""
    if rng.random() < 0.1:
        return merkmal.AbstractSegment(system=system)
    segment = merkmal.AbstractSegment.from_grapheme(rng.choice(rows), system=system)
    domains = dict(merkmal.AbstractSegment.columns(system=system))
    edits = {}
    for column, values in domains.items():
        draw = rng.random()
        if draw < 0.15:
            edits[column] = rng.choice(["*", "?", "0"])
        elif draw < 0.25:
            edits[column] = rng.choice(values)
    return segment.with_cells(**edits)


def test_scores_and_bounds_lie_in_the_unit_interval() -> None:
    """Every point score and both bounds lie in [0, 1], in every system."""
    rng = random.Random(20261219)
    for system in merkmal.list_systems():
        rows = []
        for g in merkmal.inventory(system=system):
            try:
                merkmal.AbstractSegment.from_grapheme(g, system=system)
            except NotImplementedError:
                continue
            rows.append(g)
        for _ in range(150):
            a = _random_bundle(rng, system, rows)
            other = _random_bundle(rng, system, rows) if rng.random() < 0.5 else rng.choice(rows)
            got = a.compare(other)
            assert 0.0 <= got.distance <= 1.0 + 1e-12, (system, a.text, other)
            assert 0.0 <= got.minimum <= got.maximum + 1e-12, (system, a.text, other)
            assert got.maximum <= 1.0 + 1e-12, (system, a.text, other)


def _bundle_rows(system: str) -> list[str]:
    out = []
    for g in merkmal.inventory(system=system):
        try:
            merkmal.AbstractSegment.from_grapheme(g, system=system)
        except NotImplementedError:
            continue
        out.append(g)
    return out


@pytest.mark.parametrize("system", ["descriptive", "distinctive", "pbase-jfh"])
def test_widening_one_cell_keeps_the_row(system: str) -> None:
    """A row's bundle, widened to `*` in any one column, still admits the row.
    `*` on duration once dropped the marked levels, so long segments failed."""
    if system not in merkmal.list_systems():
        pytest.skip(f"{system} is not in this data profile")
    for g in _bundle_rows(system):
        segment = merkmal.AbstractSegment.from_grapheme(g, system=system)
        for column in segment.cells:
            assert segment.with_cells(**{column: "*"}).compatible(g), (system, g, column)


def test_open_duration_admits_long_segments() -> None:
    seg = merkmal.AbstractSegment
    assert seg().compatible("sː")
    assert seg("duration=long|0").compatible("tː") and seg("duration=long|0").compatible("t")
    assert not seg("duration=long").compatible("t")


def test_covering_admits_every_member() -> None:
    """covering(S) is compatible with every member of S, over random sets."""
    rng = random.Random(3)
    for system in merkmal.list_systems():
        rows = _bundle_rows(system)
        for _ in range(60):
            members = rng.sample(rows, rng.randint(1, 6))
            cover = merkmal.AbstractSegment.covering(members, system=system)
            assert all(cover.compatible(g) for g in members), (system, members)


def test_an_abstract_segment_is_immutable_and_hashable() -> None:
    p = merkmal.AbstractSegment.from_grapheme("p")
    for name in ("text", "system", "anchor", "_text", "_anchor", "other"):
        with pytest.raises(AttributeError, match="immutable"):
            setattr(p, name, "x")
    with pytest.raises(AttributeError):
        del p.text  # type: ignore[misc]
    assert p.anchor == ("p",)
    voiced = p.with_cells(voice="+")
    assert p.cells["voice"] == "-" and voiced.cells["voice"] == "+"
    assert voiced.anchor == ("p",)
    assert {p, merkmal.AbstractSegment.from_grapheme("p"), voiced} == {p, voiced}
    import pickle

    assert pickle.loads(pickle.dumps(voiced)) == voiced
