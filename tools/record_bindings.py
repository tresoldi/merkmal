#!/usr/bin/env python3
"""Record what the public functions return in tests/golden/bindings.tsv.

The record pins, for a fixed set of inputs, the result of every public
function that the Python package and the R package both have: distances and
comparisons of graphemes, abstract segments and candidate sets, feature
vectors and labels, readings and diagnoses, the tokenizers and tone
functions, natural classes, fingerprints, distance matrices and the system
listings, in every built-in system and in two runtime models. The Python
suite (python/tests/test_bindings.py) and the R suite
(r/tests/testthat/test-bindings.R) replay it, so the two bindings are held to
one record; the feature queries have their own record, queries.tsv.

The file is written from the case list below through the installed package:

    python tools/record_bindings.py --check   # fail if the file would change
    python tools/record_bindings.py           # rewrite it

A change of a recorded result is a change of behavior, reviewed as data and
recorded in CHANGELOG.md.

Each line is tab-separated: kind, system, a, b, options, then the result
fields. `options` is `name=value` items joined by `;` (an `opt.` prefix marks
a caller's own operation-fingerprint option; an integer-looking value is an
integer). In a result field, numbers are separated by blanks, `NaN` is a
valued system's unknown, and `true`/`false` are booleans; graphemes are separated
by blanks, labels and free text items (vector labels, features, reading steps,
the classes of natural_classes) by `|`, and cells and columns of abstract segments by `;`. A result `!error` means that Python raises and R
signals an error, or returns NA with a warning where its function is
vectorized. A `model` row registers a runtime model, its text in `a` with
newlines written `\\n`, under the name in `system`; later rows of that system
use its registry. A blank `system` is the default registry's listing.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path
from typing import TYPE_CHECKING, Any

import merkmal

if TYPE_CHECKING:
    from collections.abc import Callable, Iterator, Sequence

ROOT = Path(__file__).resolve().parent.parent
FIXTURE = ROOT / "tests" / "golden" / "bindings.tsv"
HEADER = "kind\tsystem\ta\tb\toptions\texpected"

BUILTIN = [
    "descriptive",
    "distinctive",
    "phoible",
    "pbase-hc",
    "pbase-jfh",
    "pbase-spe",
    "pbase-uftc",
]
CATEGORICAL = ["descriptive", "distinctive"]

MODELS = {
    "toy": "\n".join(
        [
            "@format_version 1",
            "@model toy",
            "@type categorical",
            "grapheme p consonant voiceless bilabial stop",
            "grapheme t consonant voiceless alveolar stop",
            "grapheme b consonant voiced bilabial stop",
            "grapheme a vowel open front unrounded",
        ]
    ),
    "toy-val": "\n".join(
        [
            "@format_version 1",
            "@model toy-val",
            "@type valued",
            "@feature voice Laryngeal",
            "@feature labial Labial",
            "grapheme p voice=- labial=+",
            "grapheme b voice=+ labial=+",
            "grapheme t voice=- labial=?",
            "grapheme m voice=+ labial=0",
        ]
    ),
}

# Pairs that every built-in system reads, and some that only some do (a
# tone, a cluster): a pair a system refuses is recorded as an error.
PAIRS = [
    ("p", "b"),
    ("p", "p"),
    ("t", "s"),
    ("k", "ŋ"),
    ("a", "i"),
    ("tʃ", "ʃ"),
    ("pʰ", "kʷ"),
    ("aː", "ã"),
    ("ai", "au"),
    ("p", "a"),
    ("pt", "p"),
    ("a˥˩", "a"),
    ("˥", "a"),
    ("p", "xx%"),
]
OPTIONS = [
    "",
    "node_weights=flat",
    "missing=joint",
    "missing=full;unknown=half",
    "inapplicable=full",
    "node_weights=ignore-tone;missing=half",
]
GRAPHEMES = ["p", "b", "tʃ", "a", "ã", "aː", "pʰ", "kʷ", "ŋ͡m", "ai", "pt", "a˥˩", "˥", "xx%"]
MATRICES = [["p", "b", "t", "d", "a"], ["k", "ŋ", "s", "i", "u", "pʰ"]]
CANDIDATES = [
    (["m", "n", "ŋ"], "p"),
    (["p", "b", "p"], "a"),
    (["t", "d", "s"], "k g"),
    (["i", "e"], "a o u"),
]
INVENTORIES = [["p", "b", "t", "d"], ["p", "t", "k", "m", "n", "a", "i", "u"]]
BUNDLES = {
    "descriptive": [
        "",
        "voice=+",
        "vocoid=-;voice=-;continuant=+",
        "nasal=+;voice=*",
        "duration=long|0",
    ],
    "distinctive": ["", "voice=+", "syllabic=+;nasal=+"],
    "phoible": ["", "periodicGlottalSource=+;nasal=-", "syllabic=+;round=?|0"],
    "pbase-spe": ["", "voice=+"],
}
EDITS = {
    "descriptive": [("p", "voice=+"), ("a", "nasal=+"), ("t", "coronal_place=*;anterior=*")],
    "phoible": [("p", "periodicGlottalSource=+"), ("i", "round=+")],
    "distinctive": [("k", "voice=+")],
}


def cases() -> Iterator[tuple[str, str, str, str, str]]:
    """Every row's inputs: kind, system, a, b, options."""
    for name, text in MODELS.items():
        yield "model", name, text.replace("\n", "\\n"), "", ""
    yield "list_systems", "", "", "", ""
    yield "weight_presets", "", "", "", ""
    for name in MODELS:
        yield "list_systems", name, "", "", ""
    for text in ["ʧ", "ts͡", "a\u0303", "g", "ɡʷ", "ʦʰ"]:
        yield "normalize", "", text, "", ""
    for text in ["ma55", "ta35pa21", "a0", "x9"]:
        yield "ascii_chao_digits", "", text, "", ""
    for text in ["tʃa", "tʰoŋ⁵⁵", "kpa", "t͡sa˥˩", "aⁿda", "taːk", "ma²¹⁴"]:
        yield "segment_ipa", "", text, "", ""
        yield "segment_ipa_merged", "", text, "", ""
    for segments in ["m a ⁵ ⁵", "t o ŋ ³ ¹", "˥ a", "a ⁰ ⁵", "p a + ¹ ³"]:
        yield "merge_tone_digits", "", segments, "", ""
    for text in ["o⁵⁵", "kʰ", "a˥˩", "˥˩a", "a¹²³⁴", "³¹", "a˥b", "a˥a", ""]:
        yield "split_tone", "", text, "", ""
    for a, b in [
        ("voiced", "voiceless"),
        ("voiced", "nasal"),
        ("labial", "coronal"),
        ("voiced", "bilabial"),
        ("x", "nasal"),
    ]:
        yield "feature_distance", "", a, b, ""
    for a, b, options in [
        ("consonant voiceless bilabial stop", "consonant voiced bilabial stop", ""),
        ("consonant voiceless bilabial stop", "vowel open front unrounded", "node_weights=flat"),
        ("vowel close front unrounded", "vowel close back rounded", "node_weights=segmental"),
    ]:
        yield "sound_distance", "", a, b, options

    for system in [*BUILTIN, *MODELS]:
        model = system in MODELS
        yield "system_fingerprint", system, "", "", ""
        yield "operation_fingerprint", system, "", "", ""
        yield "operation_fingerprint", system, "", "", "node_weights=flat;missing=joint"
        yield (
            "operation_fingerprint",
            system,
            "",
            "",
            ("unknown=half;inapplicable=full;tokenization=system;opt.gap=3;opt.corpus=lexibank"),
        )
        yield "inventory", system, "", "", ""
        yield "vector_labels", system, "", "", ""
        pairs = [("p", "b"), ("p", "t"), ("b", "t"), ("p", "x")] if model else PAIRS
        graphemes = ["p", "b", "t", "x"] if model else GRAPHEMES
        for a, b in pairs:
            for options in ["", "missing=full"] if model else OPTIONS:
                yield "distance", system, a, b, options
                yield "compare", system, a, b, options
            yield "distance_with_coverage", system, a, b, ""
            yield "distance_with_coverage", system, a, b, "missing=half;inapplicable=skip"
            yield "fixed_space_distance", system, a, b, ""
        for g in graphemes:
            yield "is_segment", system, g, "", ""
            yield "get_features", system, g, "", ""
            yield "feature_vector", system, g, "", ""
            yield "diagnose", system, g, "", ""
            yield "reading", system, g, "", ""
        for text in ["pat", "tʃa kpa", "aⁿda"]:
            yield "system_segment_ipa", system, text, "", ""
        for segments in [["p", "b", "t"]] if model else MATRICES:
            yield "distance_matrix", system, " ".join(segments), "", ""
            yield (
                "distance_matrix",
                system,
                " ".join(segments),
                "",
                "node_weights=flat;missing=full",
            )
        for candidates, other in [(["p", "b"], "t")] if model else CANDIDATES:
            kind = "candidate_compare_set" if " " in other else "candidate_compare"
            yield "candidate_set", system, " ".join(candidates), "", ""
            yield kind, system, " ".join(candidates), other, ""
            yield kind, system, " ".join(candidates), other, "node_weights=flat;missing=joint"
        for inventory in [["p", "b", "t"]] if model else INVENTORIES:
            yield "natural_classes", system, " ".join(inventory), "", ""
        if model:
            yield "bundle_from_grapheme", system, "p", "", ""
            yield "bundle_compare_grapheme", system, "", "b", ""
            continue
        yield "bundle_columns", system, "", "", ""
        # What each binding refuses: an unreadable grapheme in a list, a
        # cluster or a tone as a bundle, text that does not parse.
        yield "distance_matrix", system, "p xx% a", "", ""
        yield "candidate_set", system, "p xx%", "", ""
        yield "natural_classes", system, "p xx% t", "", ""
        yield "bundle_text", system, "nonesuch=+", "", ""
        yield "bundle_text", system, "voice=+;voice=-", "", ""
        for g in ["p", "a", "ŋ", "pt", "˥", "xx%"]:
            yield "bundle_from_grapheme", system, g, "", ""
        texts = BUNDLES.get(system, [""])
        for text in texts:
            yield "bundle_text", system, text, "", ""
            yield "cells", system, text, "", ""
            yield "compatible", system, text, "p b a m s ã", ""
            for other in texts:
                yield "bundle_compare", system, text, other, ""
            yield "bundle_compare", system, text, "", "node_weights=flat"
            for g in ["p", "a"]:
                yield "bundle_compare_grapheme", system, text, g, ""
        for g, cells in EDITS.get(system, []):
            yield "with_cells", system, g, cells, ""
            yield "compatible_graphemes", system, g, cells, ""


def number(x: float) -> str:
    if math.isnan(x):
        return "NaN"
    return repr(float(x))


def numbers(values: Sequence[float]) -> str:
    return " ".join(number(v) for v in values)


def boolean(x: bool) -> str:
    return "true" if x else "false"


def words(items: Sequence[str]) -> str:
    for item in items:
        if " " in item or "\t" in item or "\n" in item or item == "":
            raise SystemExit(f"cannot record {item!r} in a blank-separated field")
    return " ".join(items)


def texts(items: Sequence[str], sep: str = "|") -> str:
    for item in items:
        if sep in item or "\t" in item or "\n" in item:
            raise SystemExit(f"cannot record {item!r} in a {sep}-separated field")
    return sep.join(items)


def parse_options(text: str) -> tuple[dict[str, str], dict[str, Any]]:
    """The binding's options, and the caller's own fingerprint options."""
    named: dict[str, str] = {}
    extra: dict[str, Any] = {}
    for item in filter(None, text.split(";")):
        key, value = item.split("=", 1)
        if key.startswith("opt."):
            extra[key[4:]] = int(value) if value.lstrip("-").isdigit() else value
        else:
            named[key] = value
    return named, extra


def result(
    kind: str, system: str, a: str, b: str, options: str, registries: dict[str, merkmal.Registry]
) -> list[str]:
    """The result fields of one row."""
    registry = registries.get(system)
    api: Any = registry if registry is not None else merkmal
    sys_arg = system or None
    named, extra = parse_options(options)
    if kind == "model":
        new = merkmal.Registry()
        name = new.add_model_text(a.replace("\\n", "\n"))
        registries[name] = new
        return [name]
    if kind == "list_systems":
        return [words(api.list_systems())]
    if kind == "weight_presets":
        return [words(merkmal.weight_presets())]
    if kind == "normalize":
        return [merkmal.normalize(a)]
    if kind == "ascii_chao_digits":
        return [merkmal.ascii_chao_digits(a)]
    if kind in ("segment_ipa", "segment_ipa_merged"):
        return [words(getattr(merkmal, kind)(a))]
    if kind == "merge_tone_digits":
        return [words(merkmal.merge_tone_digits(a.split(" ")))]
    if kind == "split_tone":
        base, tone = merkmal.split_tone(a)
        return [base, "<none>" if tone is None else tone]
    if kind == "feature_distance":
        return [str(merkmal.feature_distance(a, b))]
    if kind == "sound_distance":
        return [number(merkmal.sound_distance(a.split(" "), b.split(" "), **named))]
    if kind == "system_fingerprint":
        return [api.system_fingerprint(system=sys_arg)[1]]
    if kind == "operation_fingerprint":
        return [api.operation_fingerprint(system=sys_arg, **named, **extra)[1]]
    if kind == "inventory":
        rows = api.inventory(system=sys_arg)
        return [str(len(rows)), words(rows[::37])]
    if kind == "vector_labels":
        return [texts(api.vector_labels(system=sys_arg))]
    if kind == "distance":
        return [number(api.distance(a, b, system=sys_arg, **named))]
    if kind == "compare":
        c = api.compare(a, b, system=sys_arg, **named)
        return [
            numbers(
                [
                    c.distance,
                    c.numerator,
                    c.denominator,
                    c.dimensions_declared,
                    c.dimensions_either,
                    c.dimensions_both,
                    c.dimensions_compared,
                    c.joint_specification,
                    c.coverage,
                ]
            ),
            c.comparability,
            boolean(c.composite),
        ]
    if kind == "distance_with_coverage":
        c = api.distance_with_coverage(a, b, system=sys_arg, **named)
        return [numbers([c.distance, c.coverage]), c.comparability]
    if kind == "fixed_space_distance":
        return [number(api.fixed_space_distance(a, b, system=sys_arg))]
    if kind == "is_segment":
        return [boolean(api.is_segment(a, system=sys_arg))]
    if kind == "get_features":
        return [texts(sorted(api.get_features(a, system=sys_arg)))]
    if kind == "feature_vector":
        return [numbers(api.feature_vector(a, system=sys_arg))]
    if kind == "diagnose":
        d = api.diagnose(a, system=sys_arg)
        return [d.status, boolean(d.ok), d.valid_prefix, str(d.offset), d.offending]
    if kind == "reading":
        r = api.reading(a, system=sys_arg)
        return [
            r.status,
            boolean(r.ok),
            r.path,
            "<none>" if r.read_as is None else r.read_as,
            words(r.kinds),
            texts(r.steps),
        ]
    if kind == "system_segment_ipa":
        return [words(api.system_segment_ipa(a, system=sys_arg))]
    if kind == "distance_matrix":
        rows = api.distance_matrix(a.split(" "), system=sys_arg, **named)
        return [numbers([x for row in rows for x in row])]
    if kind == "candidate_set":
        found = merkmal.CandidateSet(a.split(" "), system=sys_arg, registry=registry)
        return [words(found.candidates)]
    if kind in ("candidate_compare", "candidate_compare_set"):
        found = merkmal.CandidateSet(a.split(" "), system=sys_arg, registry=registry)
        other: str | merkmal.CandidateSet = b
        if kind == "candidate_compare_set":
            other = merkmal.CandidateSet(b.split(" "), system=sys_arg, registry=registry)
        c = found.compare(other, **named)
        return [
            numbers([c.minimum, c.maximum, c.mean, c.pairs]),
            words(c.nearest),
            words(c.farthest),
        ]
    if kind == "natural_classes":
        nc = merkmal.NaturalClasses(a.split(" "), system=sys_arg, registry=registry)
        n = len(nc.segments)
        sims = [nc.similarity(x, y) for x in nc.segments for y in nc.segments]
        return (
            [
                words(nc.segments),
                texts([words(members) for members, _ in nc.classes]),
                texts([" ".join(features) for _, features in nc.classes]),
                numbers([s.similarity for s in sims]),
                numbers([s.shared for s in sims]),
            ]
            if n
            else ["", "", "", "", ""]
        )
    if kind == "bundle_columns":
        columns = merkmal.AbstractSegment.columns(system=sys_arg, registry=registry)
        return [texts([f"{name}={','.join(values)}" for name, values in columns], ";")]
    if kind == "bundle_from_grapheme":
        return [merkmal.AbstractSegment.from_grapheme(a, system=sys_arg, registry=registry).text]
    if kind == "bundle_text":
        return [merkmal.AbstractSegment(a, system=sys_arg, registry=registry).text]
    if kind == "cells":
        cells = merkmal.AbstractSegment(a, system=sys_arg, registry=registry).cells
        return [texts([f"{k}={v}" for k, v in cells.items()], ";")]
    if kind == "compatible":
        segment = merkmal.AbstractSegment(a, system=sys_arg, registry=registry)
        return [" ".join(boolean(segment.compatible(g)) for g in b.split(" "))]
    if kind in ("bundle_compare", "bundle_compare_grapheme"):
        segment = merkmal.AbstractSegment(a, system=sys_arg, registry=registry)
        target: str | merkmal.AbstractSegment = b
        if kind == "bundle_compare":
            target = merkmal.AbstractSegment(b, system=sys_arg, registry=registry)
        c = segment.compare(target, **named)
        return [numbers([c.distance, c.coverage, c.minimum, c.maximum]), c.comparability]
    if kind in ("with_cells", "compatible_graphemes"):
        edits = dict(item.split("=", 1) for item in b.split(";"))
        edited = merkmal.AbstractSegment.from_grapheme(
            a, system=sys_arg, registry=registry
        ).with_cells(**edits)
        if kind == "with_cells":
            return [edited.text]
        return [words(edited.compatible_graphemes()[:25])]
    raise SystemExit(f"unknown kind {kind!r}")


def record(
    row: tuple[str, str, str, str, str], registries: dict[str, merkmal.Registry]
) -> list[str]:
    """The row with its result, or `!error` where the call raises."""
    if row[0] == "model":
        return [*row, *result(*row, registries)]
    try:
        fields = result(*row, registries)
    except (ValueError, KeyError, NotImplementedError, merkmal.NativeError):
        fields = ["!error"]
    for field in [*row, *fields]:
        if "\t" in field or "\n" in field:
            raise SystemExit(f"cannot record {field!r}: tab or newline")
    return [*row, *fields]


def rows(available: Callable[[str], bool]) -> list[list[str]]:
    registries: dict[str, merkmal.Registry] = {}
    return [record(case, registries) for case in cases() if available(case[1])]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail if the file would change")
    args = parser.parse_args()
    if merkmal.DATA_PROFILE != "full":
        raise SystemExit("record_bindings.py needs the full data profile")
    text = HEADER + "\n" + "".join("\t".join(row) + "\n" for row in rows(lambda _: True))
    if args.check:
        old = FIXTURE.read_text(encoding="utf-8") if FIXTURE.exists() else ""
        if old != text:
            old_lines, new_lines = old.splitlines(), text.splitlines()
            changed = [n for n in new_lines if n not in set(old_lines)]
            for line in changed[:20]:
                print(f"would change: {line[:120]}", file=sys.stderr)
            print(
                f"{len(changed)} of {len(new_lines) - 1} rows would change; "
                "run tools/record_bindings.py",
                file=sys.stderr,
            )
            return 1
        print(f"tests/golden/bindings.tsv: {len(text.splitlines()) - 1} rows up to date")
        return 0
    FIXTURE.write_text(text, encoding="utf-8")
    print(f"wrote {len(text.splitlines()) - 1} rows to tests/golden/bindings.tsv")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
