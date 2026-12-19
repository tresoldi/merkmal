#!/usr/bin/env python3
"""Record the results of the feature queries in tests/golden/queries.tsv.

The fixture pins what matching, covering, shared_features, minimal_matrix and
the anchor ranking of compatible_graphemes return for a fixed set of inputs
in every built-in system. The Python and R suites replay it, so the bindings
are checked against one record. It was first recorded from the Python
implementation the C functions replaced (the order of `matching` is the
inventory order the C function defines), and the C functions reproduced it.

As tools/regenerate_golden.py does, this keeps the inputs of the existing
rows and rewrites only the results, through the installed package:

    python tools/record_queries.py --check   # fail if a result would change
    python tools/record_queries.py           # rewrite the results

A change is a change of behavior, reviewed as data and recorded in
CHANGELOG.md.

Columns: kind, system, input, argument, expected, method, table, groups.

- matching: input is the query text, argument `exact` or empty; expected the
  graphemes, space-separated.
- covering: input the graphemes, space-separated; expected the canonical text.
- shared: input the graphemes; expected `column=value` items joined by `;`.
- minimal: input the graphemes; expected the columns, space-separated;
  method; table the rows, space-separated, each its cells joined by `,`;
  groups joined by `;`, each its members space-separated.
- ranked: input the bundle text, argument the anchors, space-separated;
  expected the compatible graphemes in ranked order.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import merkmal

ROOT = Path(__file__).resolve().parent.parent
FIXTURE = ROOT / "tests" / "golden" / "queries.tsv"
HEADER = ["kind", "system", "input", "argument", "expected", "method", "table", "groups"]


def result(kind: str, system: str, data: str, argument: str) -> list[str]:
    """The expected, method, table and groups fields for one row."""
    if kind == "matching":
        found = merkmal.matching(data, system=system, exact=argument == "exact")
        return [" ".join(found), "", "", ""]
    if kind == "ranked":
        segment = merkmal.AbstractSegment(data, system=system)
        return [" ".join(segment.compatible_graphemes(anchor=argument.split(" "))), "", "", ""]
    graphemes = data.split(" ")
    if kind == "covering":
        return [merkmal.AbstractSegment.covering(graphemes, system=system).text, "", "", ""]
    if kind == "shared":
        shared = merkmal.shared_features(graphemes, system=system)
        return [";".join(f"{k}={v}" for k, v in shared.items()), "", "", ""]
    if kind == "minimal":
        m = merkmal.minimal_matrix(graphemes, system=system)
        table = " ".join(",".join(row) for row in m.table.values())
        groups = ";".join(" ".join(g) for g in m.indistinguishable)
        return [" ".join(m.columns), m.method, table, groups]
    raise SystemExit(f"unknown kind {kind!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail if a result would change")
    args = parser.parse_args()

    lines = FIXTURE.read_text(encoding="utf-8").splitlines()
    if lines[0].split("\t") != HEADER:
        raise SystemExit(f"{FIXTURE}: unexpected header")
    rows = [line.split("\t") for line in lines[1:] if line]
    systems = set(merkmal.list_systems())
    out = []
    changed = 0
    for row in rows:
        kind, system, data, argument = row[:4]
        if system not in systems:
            # A cc-by build lacks PHOIBLE and P-base: keep the row as it is.
            out.append(row)
            continue
        new = [kind, system, data, argument, *result(kind, system, data, argument)]
        if new != row:
            changed += 1
            if args.check:
                print(f"would change: {kind} {system} {data[:60]!r}", file=sys.stderr)
        out.append(new)
    if args.check:
        if changed:
            print(f"{changed} of {len(rows)} rows would change", file=sys.stderr)
            return 1
        print(f"tests/golden/queries.tsv: {len(rows)} rows up to date")
        return 0
    body = "".join("\t".join(row) + "\n" for row in out)
    FIXTURE.write_text("\t".join(HEADER) + "\n" + body, encoding="utf-8")
    print(f"rewrote {changed} of {len(rows)} rows")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
