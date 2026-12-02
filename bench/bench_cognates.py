#!/usr/bin/env python3
"""Score merkmal's segment distance against expert cognate judgments.

The alignment benchmark (bench/bench_alignment.py) asks whether a distance,
used as a substitution cost, reproduces expert alignments. It rests on one
benchmark, BDPA: 750 alignments from five families, mostly Indo-European, and
several of merkmal's choices were made while looking at it. This benchmark
asks a different question of different data: within one concept, are words
that experts judge cognate closer than words that are not?

The data are the CogCore datasets of Lexibank, the wordlists with expert
cognate judgments, at the versions listed in bench/corpus/cogcore.tsv. Those
that share a source with BDPA are listed there as excluded, with the reason.

For each dataset and concept, pairs of forms from different languages are
drawn (at most PAIRS_PER_CONCEPT, seeded). Each pair is aligned with each
scorer as the substitution cost, with the gap cost that scorer has in the
alignment benchmark (bench/alignment_baseline.txt), so that nothing is fitted
on these data. The distance of a pair is the alignment cost divided by the
length of the longer form. Two forms are cognate if they share a cognate set;
in datasets that judge cognacy per morpheme (partial cognates), sharing one
set suffices. The score of a concept is the probability that a cognate pair is
closer than a non-cognate pair of the same concept, ties counting one half
(the AUC), and the score of a dataset is the mean over the concepts that have
both kinds of pair. A pair a scorer cannot read in full is left out for that
scorer, and the share left out is reported. Because leaving pairs out
changes the sample rather than penalizing the scorer, the scorers are also
compared on the pairs every one of them reads.

Datasets are summarized by the mean over datasets, with a 95% bootstrap
interval over datasets, and each scorer is compared with SCA by the mean
difference over datasets, with its interval, and the number of datasets in
which it is higher.

    bench/bench_cognates.py --data <dir>              # report
    bench/bench_cognates.py --data <dir> --record     # write the baseline
    bench/bench_cognates.py --data <dir> --fetch      # clone the datasets first

<dir> holds one clone per dataset, named by its ID, each with cldf/.
"""

from __future__ import annotations

import argparse
import csv
import itertools
import random
import re
import statistics
import subprocess
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import bench_alignment as bench  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DATASETS = ROOT / "bench" / "corpus" / "cogcore.tsv"
BASELINE = ROOT / "bench" / "cognates_baseline.txt"
SEED = 1
PAIRS_PER_CONCEPT = 40
BOOTSTRAP = 2000
SCORERS = [
    "identity",
    "consonant/vowel",
    "lingpy-SCA",
    "merkmal:distinctive",
    "merkmal:descriptive",
    "merkmal:phoible",
    "merkmal:pbase-spe",
]
SKIP_TOKENS = {"+", "_", "#", "-", "0", "∅"}

csv.field_size_limit(10**8)


def datasets() -> list[dict[str, str]]:
    with DATASETS.open(encoding="utf-8", newline="") as handle:
        return list(csv.DictReader(handle, delimiter="\t"))


def fetch(target: Path) -> None:
    target.mkdir(parents=True, exist_ok=True)
    for row in datasets():
        if row["STATUS"] != "use" or (target / row["ID"]).exists():
            continue
        url = f"https://github.com/{row['ORGANIZATION']}/{row['ID']}.git"
        subprocess.run(
            [
                "git",
                "clone",
                "-q",
                "--depth",
                "1",
                "--branch",
                row["VERSION"],
                "--filter=blob:none",
                "--sparse",
                url,
                str(target / row["ID"]),
            ],
            check=True,
        )
        subprocess.run(
            ["git", "-C", str(target / row["ID"]), "sparse-checkout", "set", "cldf"], check=True
        )


def tokens(segments: str) -> list[str]:
    """The segments of a form: the standardized side of `source/standard`,
    without morpheme and word boundaries."""
    out = []
    for token in segments.split():
        token = token.split("/")[-1]
        if token and token not in SKIP_TOKENS:
            out.append(token)
    return out


def read_dataset(path: Path) -> tuple[dict[str, list], str, bool]:
    """Forms by concept as (language, segments, cognate sets); the most common
    family; whether cognacy is partial (a form in more than one set)."""
    cldf = path / "cldf"
    families: Counter[str] = Counter()
    language_family = {}
    with (cldf / "languages.csv").open(encoding="utf-8", newline="") as handle:
        for row in csv.DictReader(handle):
            language_family[row["ID"]] = row.get("Family") or ""
    sets: dict[str, set[str]] = defaultdict(set)
    if (cldf / "cognates.csv").exists():
        with (cldf / "cognates.csv").open(encoding="utf-8", newline="") as handle:
            for row in csv.DictReader(handle):
                if row.get("Cognateset_ID"):
                    sets[row["Form_ID"]].add(row["Cognateset_ID"])
    else:
        # Some datasets keep the judgments in forms.csv: per morpheme in
        # Partial_Cognacy (space-separated set identifiers), or per form in
        # Cognacy. "0" and the empty string mean no judgment.
        with (cldf / "forms.csv").open(encoding="utf-8", newline="") as handle:
            for row in csv.DictReader(handle):
                ids = (
                    (row.get("Partial_Cognacy") or row.get("Cognacy") or "")
                    .replace(",", " ")
                    .split()
                )
                for cognate in ids:
                    if cognate not in ("0", "?"):
                        sets[row["ID"]].add(f"{row['Parameter_ID']}:{cognate}")
    partial = any(len(v) > 1 for v in sets.values())
    by_concept: dict[str, list] = defaultdict(list)
    with (cldf / "forms.csv").open(encoding="utf-8", newline="") as handle:
        for row in csv.DictReader(handle):
            if row["ID"] not in sets:
                continue
            segs = tokens(row.get("Segments") or "")
            if not segs:
                continue
            by_concept[row["Parameter_ID"]].append(
                (row["Language_ID"], segs, frozenset(sets[row["ID"]]))
            )
            families[language_family.get(row["Language_ID"], "")] += 1
    family = families.most_common(1)[0][0] if families else ""
    return by_concept, family, partial


def sample_pairs(by_concept: dict[str, list], rng: random.Random) -> dict[str, list]:
    out = {}
    for concept in sorted(by_concept):
        forms = by_concept[concept]
        pairs = [(a, b) for a, b in itertools.combinations(forms, 2) if a[0] != b[0]]
        rng.shuffle(pairs)
        pairs = pairs[:PAIRS_PER_CONCEPT]
        labelled = [(a[1], b[1], bool(a[2] & b[2])) for a, b in pairs]
        if any(c for *_, c in labelled) and not all(c for *_, c in labelled):
            out[concept] = labelled
    return out


def alignment_cost(s1: list[str], s2: list[str], sub, gap: float) -> float:
    """The cost of the optimal global alignment, without its traceback."""
    previous = [j * gap for j in range(len(s2) + 1)]
    for i in range(1, len(s1) + 1):
        current = [i * gap] + [0.0] * len(s2)
        a = s1[i - 1]
        for j in range(1, len(s2) + 1):
            current[j] = min(
                previous[j - 1] + sub(a, s2[j - 1]), previous[j] + gap, current[j - 1] + gap
            )
        previous = current
    return previous[-1]


def auc(cognate: list[float], other: list[float]) -> float:
    """P(a cognate pair is closer than a non-cognate one), ties counting half."""
    wins = 0.0
    for x in cognate:
        for y in other:
            wins += 1.0 if x < y else (0.5 if x == y else 0.0)
    return wins / (len(cognate) * len(other))


def gap_costs() -> dict[str, float]:
    text = (ROOT / "bench" / "alignment_baseline.txt").read_text(encoding="utf-8")
    block = text.split("READABLE UNDER")[0]
    return {
        name: float(gap)
        for name, gap in re.findall(r"^\s+(\S+)\s+([\d.]+)\s+[\d.]+%\s+[\d.]+%$", block, re.M)
    }


def scorers() -> dict:
    out = {
        "identity": bench.identity_sub(),
        "consonant/vowel": bench.cv_sub(),
        "lingpy-SCA": bench.sca_sub(),
    }
    for name in SCORERS:
        if name.startswith("merkmal:"):
            out[name] = bench.merkmal_sub(name.split(":")[1])
    return out


def readers() -> dict:
    """For each merkmal scorer, whether it reads a token; the others read all."""
    import merkmal

    out = {}
    for name in SCORERS:
        if not name.startswith("merkmal:"):
            continue
        system = name.split(":")[1]
        cache: dict[str, bool] = {}

        def reads(token: str, system: str = system, cache: dict = cache) -> bool:
            if token not in cache:
                try:
                    cache[token] = merkmal.is_segment(token, system=system)
                except Exception:  # noqa: BLE001 - unreadable
                    cache[token] = False
            return cache[token]

        out[name] = reads
    return out


def evaluate(pairs: dict[str, list], subs: dict, gaps: dict, read: dict) -> dict[str, dict]:
    result = {}
    for name in SCORERS:
        sub, gap = subs[name], gaps[name]
        reads = read.get(name)
        concept_aucs = {}
        kept = total = 0
        for concept, labelled in pairs.items():
            cognate, other = [], []
            for s1, s2, is_cognate in labelled:
                total += 1
                if reads and not all(reads(t) for t in (*s1, *s2)):
                    continue
                kept += 1
                d = alignment_cost(s1, s2, sub, gap) / max(len(s1), len(s2))
                (cognate if is_cognate else other).append(d)
            if cognate and other:
                concept_aucs[concept] = auc(cognate, other)
        result[name] = {
            "concepts": concept_aucs,
            "unread_pct": 100.0 * (total - kept) / total if total else 0.0,
        }
    return result


def bootstrap_mean(values: list[float], rng: random.Random) -> tuple[float, float, float]:
    means = sorted(statistics.fmean(rng.choices(values, k=len(values))) for _ in range(BOOTSTRAP))
    return statistics.fmean(values), means[int(0.025 * BOOTSTRAP)], means[int(0.975 * BOOTSTRAP)]


def run(data: Path, record: bool) -> int:
    subs, gaps, read = scorers(), gap_costs(), readers()
    missing = [n for n in SCORERS if n not in gaps]
    if missing:
        sys.exit(f"no gap cost in bench/alignment_baseline.txt for {missing}")
    rows = []
    excluded = []
    for row in datasets():
        if row["STATUS"] != "use":
            excluded.append(row)
            continue
        path = data / row["ID"]
        if not (path / "cldf" / "forms.csv").exists():
            sys.exit(f"missing {path}/cldf; run with --fetch")
        by_concept, family, partial = read_dataset(path)
        pairs = sample_pairs(by_concept, random.Random(f"{SEED}:{row['ID']}"))
        if len(pairs) < 10:
            excluded.append(
                {
                    **row,
                    "REASON": "fewer than 10 concepts with both cognate and non-cognate "
                    f"pairs ({len(pairs)})",
                }
            )
            continue
        result = evaluate(pairs, subs, gaps, read)
        # The pairs every scorer reads: leaving pairs out changes the sample,
        # so the scorers are also compared on one sample.
        common = {}
        for concept, labelled in pairs.items():
            kept = [
                p for p in labelled if all(r(t) for r in read.values() for t in (*p[0], *p[1]))
            ]
            if any(c for *_, c in kept) and not all(c for *_, c in kept):
                common[concept] = kept
        common_result = evaluate(common, subs, gaps, {}) if common else None
        means = {
            n: statistics.fmean(result[n]["concepts"].values())
            if result[n]["concepts"]
            else float("nan")
            for n in SCORERS
        }
        rows.append(
            {
                "id": row["ID"],
                "family": family,
                "partial": partial,
                "concepts": len(pairs),
                "pairs": sum(len(v) for v in pairs.values()),
                "auc": means,
                "unread": {n: result[n]["unread_pct"] for n in SCORERS},
                "common_pairs": sum(len(v) for v in common.values()),
                "common_auc": {
                    n: statistics.fmean(common_result[n]["concepts"].values())
                    for n in SCORERS
                }
                if common_result and len(common) >= 10
                else None,
            }
        )
        print(
            f"  {row['ID']:24} {family[:18]:18} " + " ".join(f"{means[n]:.3f}" for n in SCORERS),
            flush=True,
        )

    out: list[str] = []

    def emit(line: str = "") -> None:
        print(line)
        out.append(line)

    short = {
        "identity": "ident",
        "consonant/vowel": "C/V",
        "lingpy-SCA": "SCA",
        "merkmal:distinctive": "dist",
        "merkmal:descriptive": "desc",
        "merkmal:phoible": "phoib",
        "merkmal:pbase-spe": "spe",
    }
    emit(
        f"Lexibank CogCore cognate benchmark ({len(rows)} datasets; seed {SEED}, at most "
        f"{PAIRS_PER_CONCEPT} pairs per concept; gap costs from bench/alignment_baseline.txt)"
    )
    emit("")
    emit("Per dataset: mean over concepts of P(cognate pair closer than non-cognate pair)")
    emit(
        f"  {'dataset':24} {'family':18} {'conc':>4} {'pairs':>6} {'P':>1} "
        + " ".join(f"{short[n]:>6}" for n in SCORERS)
        + "  unread% (dist)"
    )
    for r in rows:
        emit(
            f"  {r['id']:24} {r['family'][:18]:18} {r['concepts']:4} {r['pairs']:6} "
            f"{'p' if r['partial'] else '-'} "
            + " ".join(f"{r['auc'][n]:6.3f}" for n in SCORERS)
            + f"  {r['unread']['merkmal:distinctive']:.1f}"
        )
    emit("")
    emit("Across datasets: mean AUC [95% bootstrap interval over datasets]")
    rng = random.Random(SEED)
    for n in SCORERS:
        values = [r["auc"][n] for r in rows if r["auc"][n] == r["auc"][n]]
        m, lo, hi = bootstrap_mean(values, rng)
        unread = statistics.fmean(r["unread"][n] for r in rows)
        emit(
            f"  {n:22} {m:.4f} [{lo:.4f}, {hi:.4f}]  datasets {len(values)}, "
            f"mean unread {unread:.1f}%"
        )
    emit("")
    emit(
        "Difference from SCA: mean over datasets [95% bootstrap interval]; "
        "datasets higher than SCA"
    )
    for n in SCORERS:
        if n == "lingpy-SCA":
            continue
        diffs = [r["auc"][n] - r["auc"]["lingpy-SCA"] for r in rows if r["auc"][n] == r["auc"][n]]
        m, lo, hi = bootstrap_mean(diffs, rng)
        higher = sum(1 for d in diffs if d > 0)
        verdict = "not significant" if lo < 0 < hi else "significant"
        emit(
            f"  {n:22} {m:+.4f} [{lo:+.4f}, {hi:+.4f}]  {verdict}; "
            f"higher in {higher} of {len(diffs)}"
        )
    emit("")
    common_rows = [r for r in rows if r["common_auc"]]
    shared = sum(r["common_pairs"] for r in common_rows)
    total_pairs = sum(r["pairs"] for r in rows)
    emit(
        f"Common pairs (read by every scorer): {len(common_rows)} datasets with at least 10 "
        f"concepts, {shared} of {total_pairs} pairs; mean AUC and difference from SCA"
    )
    for n in SCORERS:
        values = [r["common_auc"][n] for r in common_rows]
        diffs = [r["common_auc"][n] - r["common_auc"]["lingpy-SCA"] for r in common_rows]
        m = statistics.fmean(values)
        if n == "lingpy-SCA":
            emit(f"  {n:22} {m:.4f}")
            continue
        d, lo, hi = bootstrap_mean(diffs, rng)
        verdict = "not significant" if lo < 0 < hi else "significant"
        emit(f"  {n:22} {m:.4f}  {d:+.4f} [{lo:+.4f}, {hi:+.4f}]  {verdict}")
    emit("")
    emit("By family (most common family of each dataset): mean AUC, distinctive and SCA")
    by_family: dict[str, list] = defaultdict(list)
    for r in rows:
        by_family[r["family"] or "(none)"].append(r)
    for family in sorted(by_family, key=lambda f: -len(by_family[f])):
        group = by_family[family]
        emit(
            f"  {family[:28]:28} {len(group):3}  "
            f"{statistics.fmean(r['auc']['merkmal:distinctive'] for r in group):.4f}  "
            f"{statistics.fmean(r['auc']['lingpy-SCA'] for r in group):.4f}"
        )
    emit("")
    emit("Excluded:")
    for row in excluded:
        emit(f"  {row['ID']:24} {row['REASON']}")

    if record:
        import merkmal

        header = [
            "# Lexibank CogCore cognate benchmark, recorded from a deliberate run.",
            "#",
            "# Expert cognate judgments, not alignments: within a concept, is a",
            "# cognate pair closer than a non-cognate pair? Nothing is fitted on these",
            "# data; gap costs come from the BDPA alignment benchmark.",
            "#",
            "# Operation fingerprints (default weights):",
            *[
                f"#   {s:14} {merkmal.operation_fingerprint(system=s)[1]}"
                for s in ("distinctive", "descriptive", "phoible", "pbase-spe")
            ],
            "#",
            "# Regenerate with: bench/bench_cognates.py --data <dir> --record",
            "",
        ]
        BASELINE.write_text("\n".join(header + out) + "\n", encoding="utf-8")
        print(f"\nWrote {BASELINE.relative_to(ROOT)}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--data", type=Path, required=True, help="directory of dataset clones")
    parser.add_argument("--fetch", action="store_true", help="clone missing datasets first")
    parser.add_argument("--record", action="store_true", help="write bench/cognates_baseline.txt")
    args = parser.parse_args()
    if args.fetch:
        fetch(args.data)
    return run(args.data, args.record)


if __name__ == "__main__":
    raise SystemExit(main())
