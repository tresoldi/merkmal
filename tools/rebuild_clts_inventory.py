#!/usr/bin/env python3
"""Rewrite the CLTS-based inventories from the pinned CLTS release.

`distinctive` and `descriptive` share one table of graphemes and CLTS names
(`data/models/{distinctive,descriptive}/inventory.tsv`). Which segments it
lists is merkmal's choice and is kept; what each one is called, and how it is
spelled, is taken from `data/sounds.tsv` of the CLTS release that
`provenance.json` pins (v2.3.1). For each row:

1. the row is matched to an upstream sound: by its grapheme (NFC) if upstream
   lists it, otherwise by its feature set, the set of words of its name, so
   that a row upstream respells (diacritics in canonical order, `ʼ` for `’`,
   `ɹ̪` for `ð̞`) is still found;
2. the row takes the upstream grapheme and name, except where merkmal records
   a divergence below;
3. rows listed in ADDITIONS, upstream base sounds that merkmal cannot derive
   from its rows and diacritics, are appended.

The feature words are those of the name. Upstream renamed one between the
releases, `with-frication` (v1.4.1) to `with-friction` (v2.0.0 and later),
which the geometry and the feature tables follow.

A row that upstream's table does not list under any spelling keeps its
grapheme and name, and is reported: upstream's parser generates such segments
on demand rather than listing them (with merkmal's names, for the rows kept at
v2.3.1). A row with more than one upstream match, or a duplicate row, stops the
script, since the table and the release then disagree about a segment.

With --check, nothing is written and the exit status is 1 if a row would
change.

    tools/rebuild_clts_inventory.py <path-to-clts/data/sounds.tsv>
    tools/rebuild_clts_inventory.py <path> --check
"""

from __future__ import annotations

import argparse
import csv
import sys
import unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SYSTEMS = ("distinctive", "descriptive")

# Rows whose upstream name merkmal does not take, and why. The key is the
# grapheme (NFC).
DIVERGENCES = {
    "ç": (
        "voiceless palatal fricative consonant",
        "a palatal fricative is not a sibilant; upstream marks ç sibilant but not "
        "its voiced counterpart ʝ",
    ),
    "ⁿgǃ": (
        "pre-nasalized voiced alveolar click consonant",
        "named a click, as the other prenasalized clicks are; upstream calls this "
        "one a nasal-click",
    ),
}

# Upstream base sounds appended to the table, in this order, because merkmal
# cannot derive them from its rows and diacritics. Each is taken with its
# upstream name. The whistled sibilants carry ◌̫, which upstream lists only on
# these rows rather than as a diacritic; the raised fricatives carry ◌˔ and the
# retroflex letters a dot below, likewise only on these rows. The lenis ◌͉ and
# the friction ◌͓ are diacritics instead (data/diacritics/ipa-clts.json), so the
# sounds that carry them are derived and not listed here.
ADDITIONS: list[str] = [
    "s̫", "z̫", "ts̫", "dz̫", "ʃ̫", "ʒ̫", "t̠ʃ̫", "d̠ʒ̫",
    "ɹ̠̊˔", "ɹ̠˔", "tɹ̠̊˔", "dɹ̠˔",
    "ṛ", "ɺ̣", "ɺ̪̪",
    # Placeholders for a consonant a source does not identify; read as abstract
    # segments whose unspecified columns are open (src/bundle.c).
    "Ø", "Ø̥", "Ø̬", "Øʷ", "Øʲ", "Øˠ",
]


def nfc(text: str) -> str:
    return unicodedata.normalize("NFC", text)


def features(name: str) -> frozenset[str]:
    return frozenset(name.replace("with-frication", "with-friction").split())


def read_upstream(path: Path) -> tuple[dict[str, tuple[str, str]], dict[frozenset[str], list[tuple[str, str]]]]:
    by_grapheme: dict[str, tuple[str, str]] = {}
    by_features: dict[frozenset[str], list[tuple[str, str]]] = {}
    with path.open(encoding="utf-8", newline="") as handle:
        for row in csv.DictReader(handle, delimiter="\t"):
            if row["TYPE"] not in ("consonant", "vowel"):
                continue
            grapheme, name = nfc(row["GRAPHEME"]), row["NAME"]
            by_grapheme.setdefault(grapheme, (grapheme, name))
            by_features.setdefault(features(name), []).append((grapheme, name))
    return by_grapheme, by_features


def rebuild(current: list[tuple[str, str]], upstream_path: Path,
            unlisted: list[str] | None = None) -> list[tuple[str, str]]:
    by_grapheme, by_features = read_upstream(upstream_path)
    out: list[tuple[str, str]] = []
    problems: list[str] = []
    added = {nfc(g) for g in ADDITIONS}
    for grapheme, name in current:
        key = nfc(grapheme)
        if key in added:
            continue  # rebuilt below, from the list
        if key in by_grapheme:
            match = by_grapheme[key]
        else:
            candidates = {g for g, _ in by_features.get(features(name), [])}
            if not candidates:
                if unlisted is not None:
                    unlisted.append(grapheme)
                out.append((grapheme, name.replace("with-frication", "with-friction")))
                continue
            if len(candidates) > 1:
                problems.append(f"{grapheme} ({name}): {len(candidates)} upstream matches")
                continue
            match = next((g, n) for g, n in by_features[features(name)] if g in candidates)
        new_grapheme, new_name = match
        if new_grapheme in DIVERGENCES:
            new_name = DIVERGENCES[new_grapheme][0]
        out.append((new_grapheme, new_name))
    for grapheme in ADDITIONS:
        key = nfc(grapheme)
        if key not in by_grapheme:
            problems.append(f"addition {grapheme}: not in the upstream table")
            continue
        out.append(by_grapheme[key])
    seen: dict[str, int] = {}
    for grapheme, _ in out:
        seen[grapheme] = seen.get(grapheme, 0) + 1
    problems += [f"{g}: {n} rows" for g, n in seen.items() if n > 1]
    if problems:
        sys.exit("rebuild_clts_inventory: " + "; ".join(problems))
    return out


def read_inventory(path: Path) -> list[tuple[str, str]]:
    with path.open(encoding="utf-8", newline="") as handle:
        return [(row["GRAPHEME"], row["NAME"]) for row in csv.DictReader(handle, delimiter="\t")]


def render(rows: list[tuple[str, str]]) -> str:
    return "GRAPHEME\tNAME\n" + "".join(f"{g}\t{n}\n" for g, n in rows)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("sounds", type=Path, help="data/sounds.tsv of the pinned CLTS release")
    parser.add_argument("--check", action="store_true", help="fail if a row would change")
    args = parser.parse_args()

    stale = []
    unlisted: list[str] = []
    for system in SYSTEMS:
        path = ROOT / "data" / "models" / system / "inventory.tsv"
        text = render(rebuild(read_inventory(path), args.sounds, unlisted))
        if path.read_text(encoding="utf-8") != text:
            stale.append(system)
            if not args.check:
                path.write_text(text, encoding="utf-8")
    kept = sorted(set(unlisted))
    if kept:
        print(f"kept as they are, not listed upstream: {' '.join(kept)}")
    if args.check:
        if stale:
            print(f"would change: {', '.join(stale)}", file=sys.stderr)
            return 1
        print("the CLTS inventories match the pinned release")
        return 0
    print(f"rewrote {len(stale)} inventories" + (f": {', '.join(stale)}" if stale else ""))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
