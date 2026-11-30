#!/usr/bin/env python3
"""Archived exhibit of exact interval distances over underspecified segments.

Point-imputation heuristics replace a reconstructed proto-segment or
archiphoneme (`*H`, `*N`, `*T`) with one concrete symbol (`h`, `n`, `t`), which
makes that arbitrary choice sit at distance 0.0 while every other valid
completion pays a substitution penalty. `AbstractSegment` instead scores the
bundle directly on its specified dimensions and solves the exact `[minimum,
maximum]` completion bounds by Dinkelbach iteration (src/bundle.c).

    bench/bench_abstract_bounds.py [--record]
"""

from __future__ import annotations

import argparse
from pathlib import Path

import merkmal

ROOT = Path(__file__).resolve().parent.parent
BASELINE = ROOT / "bench" / "abstract_bounds_baseline.txt"

CASES: list[tuple[str, str, list[str], str, list[str]]] = [
    (
        "*H (guttural laryngeal)",
        "descriptive",
        ["ħ", "ʕ", "h"],
        "h",
        ["ħ", "ʕ", "h", "x", "k", "a"],
    ),
    (
        "*N (archiphonemic nasal)",
        "distinctive",
        ["m", "n", "ŋ"],
        "n",
        ["m", "n", "ŋ", "p", "s", "a"],
    ),
    (
        "*T (voicing-neutralized coronal stop)",
        "distinctive",
        ["t", "d"],
        "t",
        ["t", "d", "n", "s", "k"],
    ),
]


def render() -> str:
    lines = [
        "# Exact interval distances over underspecified / reconstructed segments.",
        "#",
        "# Regenerate with: bench/bench_abstract_bounds.py --record",
        "",
    ]
    seen_systems: list[str] = []
    for _, system, _, _, _ in CASES:
        if system not in seen_systems:
            seen_systems.append(system)
    lines.append("Operation fingerprints (default weights):")
    for system in seen_systems:
        _, op_sha = merkmal.operation_fingerprint(system=system)
        lines.append(f"  {system:14} {op_sha}")
    lines.append("")

    for label, system, members, stand_in, targets in CASES:
        bundle = merkmal.AbstractSegment.covering(members, system=system)
        lines.append(
            f"{label}  [system={system}, covering={','.join(members)}, "
            f"stand-in={stand_in}]"
        )
        lines.append(
            f"  {'target':8} {'compat':>8} {'point':>8} {'cov':>7} "
            f"{'[min, max]':>19} {'stand-in d':>12}"
        )
        for target in targets:
            cmp = bundle.compare(target)
            compat = "yes" if bundle.compatible(target) else "no"
            point_imput = merkmal.distance(stand_in, target, system=system)
            interval = f"[{cmp.minimum:.4f}, {cmp.maximum:.4f}]"
            lines.append(
                f"  {target:8} {compat:>8} {cmp.distance:8.4f} {cmp.coverage:7.3f} "
                f"{interval:>19} {point_imput:12.4f}"
            )
        lines.append("")
    return "\n".join(lines).rstrip() + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--record",
        action="store_true",
        help="write output to bench/abstract_bounds_baseline.txt",
    )
    args = parser.parse_args()
    text = render()
    print(text, end="")
    if args.record:
        BASELINE.write_text(text, encoding="utf-8")
        print(f"Wrote {BASELINE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
