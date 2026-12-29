# Evaluation

This document reports how the library's output compares with external
references. The figures are taken from the committed baselines in `bench/`
(`alignment_baseline.txt`, `coverage_baseline.txt` and
`corpus/coverage-floors.json`, `cross_theory_baseline.txt`,
`fit_pair_costs_baseline.txt`, `abstract_bounds_baseline.txt`,
`cognates_baseline.txt`, `system_fingerprints.tsv`),
which are regenerated only together with a change intended to move them; each
section names the script that reproduces its result. Internal consistency
checks (golden fixtures, the contrast baseline, the generated-data check) are
described in [../development/release-policy.md](../development/release-policy.md)
and are not repeated here.

## 1. Segment substitution cost in pairwise alignment

**Question.** As a substitution cost inside a standard aligner, does a merkmal
distance reproduce expert alignments as well as the sound-class scoring of
LingPy (SCA; List 2012)?

**Data and procedure.** 2,250 gold pairwise alignments drawn from the 750
multiple alignments of the BDPA benchmark (three pairs per alignment, seed 1),
as distributed in [lexibank/bdpa](https://github.com/lexibank/bdpa) (commit
`e1e3aea`), with LingPy 2.6.14 for the SCA classes. Each scorer is used as the
substitution cost of the same Needleman–Wunsch implementation; the gap cost is
tuned per scorer on half of the alignments and evaluated on the other half.
The split, and the bootstrap of the differences, are by alignment rather than
by pair, because the pairs drawn from one alignment share its words and
doculects and are not independent. The comparison concerns the substitution
cost alone: LingPy as a system also uses prosodic strings, swap detection and
secondary alignment, which are not part of this comparison. Two references
bound the result from below: an identity scorer (0 for equal segments, 1
otherwise), and a consonant/vowel scorer (0 for equal segments, 0.5 for two
vowels or two consonants, 1 otherwise) that knows nothing but that split.

**Results** (`bench/alignment_baseline.txt`; column accuracy and proportion of
perfectly reproduced alignments on the evaluation half):

| Population | Scorer | Gap | Column accuracy | Perfect |
| --- | --- | ---: | ---: | ---: |
| All pairs (2,250) | identity | 0.70 | 85.27% | 76.89% |
| | consonant/vowel | 0.80 | 92.66% | 88.36% |
| | LingPy SCA | 0.30 | 96.24% | 94.13% |
| | merkmal `distinctive` | 0.40 | 95.73% | 93.33% |
| | merkmal `descriptive` | 0.40 | 95.42% | 91.82% |
| | merkmal `phoible` | 0.60 | 92.09% | 87.91% |
| | merkmal `pbase-spe` | 0.60 | 92.03% | 88.00% |
| Pairs fully readable by `distinctive` (2,165; 96.2%) | LingPy SCA | 0.40 | 96.16% | 94.17% |
| | merkmal `distinctive` | 0.40 | 95.86% | 93.72% |
| | merkmal `descriptive` | 0.40 | 95.49% | 92.26% |

Bootstrap 95% intervals for the difference in pooled column accuracy from SCA
(the quantity in the table, so each point estimate is the difference of two
rows), over all pairs: `distinctive` −0.51 [−1.26, +0.24], `descriptive`
−0.82 [−1.57, −0.04], `phoible` −4.15 [−5.60, −2.75], `pbase-spe` −4.21
[−5.65, −2.89] points; on the readable pairs, `distinctive` −0.30
[−1.04, +0.38], `descriptive` −0.67 [−1.45, +0.08]. Making every vowel
`dorsal` as well, as classic feature geometry does, would give `distinctive`
95.52%; it is not done. The bootstrap resamples alignments and recomputes the
pooled accuracy; the mean of per-pair accuracy differences would weight a
short pair as much as a long one and would not match the table.

**Interpretation.** The categorical systems are slightly below SCA as point
estimates; for `distinctive` the difference is not resolved at this sample
size, and `descriptive` is just below SCA's interval over all pairs: an interval
that includes zero shows that no difference is detectable, not that the
scorers are equivalent. Most of what any of them achieves is already reached
by the consonant/vowel split, which leaves about 3.6 points between it and
SCA. The valued systems are clearly worse as alignment costs, worse than the
consonant/vowel scorer, and are meant for comparing feature theories rather
than for alignment. In the 3.8% of pairs that contain a segment `distinctive`
does not recognize (a coverage limitation, section 2), that segment costs 1.0
against any other segment, which lowers the figure over all pairs; neither
figure should be reported without the other.

The tuned gap costs are specific to each scorer, because the distributions of
distances differ between systems. Several of the library's choices were made
while looking at this benchmark (the default system, the cross-tier cost, the
vowel/consonant dimension of `distinctive`), so it is not an independent test
of them. Note also that the committed baseline here sweeps gap costs on a
0.10-step grid (`0.20..1.00`), whereas finer evaluation grids (such as the
0.05-step grid `0.05..2.00` used in the accompanying manuscript) select
slightly different gap thresholds for individual scorers (for example, `0.35`
vs. `0.30` for SCA) and therefore shift pooled column accuracy and CogCore
AUC point estimates by a few hundredths of a point without any change to
merkmal's underlying distances.

**Reproduction.** `bench/bench_alignment.py --bdpa <BDPA checkout> [--record]`.
The benchmark requires a local BDPA checkout and is therefore not run in CI.

### Choice of the default system

`distinctive` and `descriptive` recognize exactly the same graphemes over the
corpus of section 2 (7,396 segment types, no disagreement), so the choice
between them rests on scoring alone. On BDPA the two are not distinguishable
from each other (`distinctive` ahead by 0.31 points, interval [−0.08, +0.70]),
and several of `distinctive`'s choices were made on BDPA. On the expert cognate
judgments of section 6, on which nothing was tuned, `descriptive` is higher in
51 of 56 wordlists (+0.0090, [+0.0073, +0.0108]). `descriptive` is therefore
the default.

## 2. Coverage of published transcriptions

**Question.** For a segment that occurs in the `Segments` column of a published
CLDF wordlist, does the library have defined behaviour?

**Data.** `bench/corpus/lexibank-segments.tsv`, an aggregate table of segment
types and token counts from 152 Lexibank datasets (7,396 segment types). It
contains no forms, glosses or language identifiers; its provenance is recorded
in `bench/corpus/provenance.json`.

**Results.** Recognition floors per system are recorded in
`bench/corpus/coverage-floors.json`, and the check fails if coverage falls below
them. For `distinctive` and `descriptive` the floors are 96.07% of segment types
and 99.72% of tokens; for `phoible` 78.61% and 95.79%, and for the P-base
systems 63.45-67.13% and 95.02-95.32%. A valued system refuses a mark whose
effect it cannot learn from its own table rather than read the segment as its
base (`kˀ`, `ä`, `i̠` in P-base), and every system refuses a mark written twice
on one letter (six segment types in the corpus: `ts̠̠`, `ɑ̠̠`, `ao̠̠̠`, `õ̃i`,
`ẽː̃`, `⁵/ẽː̃`).

Token coverage overstates usability: a form can be used only if every one of its
segments is recognized, and unrecognized segments cluster by dataset and family.
`bench/coverage_baseline.txt` therefore records, for each dataset, the
proportion of forms whose segments are all recognized. Of the 152 datasets, 143
reach at least 99%; eight lie between 74.4% and 98.7%; and one
(`williamsonbenuecongo`) has no fully readable form, although 62.4% of its
tokens are recognized.

**Reproduction.** `bench/bench_coverage.py` reports, `--check` compares with the
floors (run in CI), and `--regenerate <directory of Lexibank clones>` rebuilds
the per-dataset table.

## 3. Dependence of orderings on the feature theory

**Question.** How often does a statement of the form "A is closer to B than to
C" hold regardless of which feature system is used?

**Procedure.** Every such ordering over a set of 41 segments on which at least
six systems give a judgement, evaluated in each of the seven built-in systems:
`distinctive`, `descriptive`, PHOIBLE's binary table, and the four P-base
feature sets, among them the acoustic features of Jakobson, Fant and Halle.

**Result** (`bench/cross_theory_baseline.txt`). Of 29,053 orderings, 66.5%
are unanimous and 33.5% differ between systems. On BDPA alignment accuracy, the
seven systems span 4.47 points (`distinctive` 95.35% and `descriptive` 94.88%
at 96.4% readable pairs, down to `pbase-uftc` 90.87% at 74.9% readable). A
conclusion drawn from one feature system is therefore in part a conclusion
about that system, and the system used should be reported.

**Reproduction.** `bench/cross_theory.py [--bdpa <BDPA checkout>]`.

## 4. Fitted pair costs

**Question.** Would substitution costs estimated from aligned data improve on
the geometry's costs?

**Procedure.** Leave-one-family-out cross-validation over the BDPA alignments,
with segment-pair costs estimated by pointwise mutual information and shrunk
towards the geometry's costs.

**Result** (`bench/fit_pair_costs_baseline.txt`). No detectable difference:
mean +0.27 points of column accuracy, 95% interval [−0.70, +1.24], improvement
in two of five folds. BDPA covers five
families and is 65% Indo-European, which suffices to detect a large effect but
not to resolve a small one. No fitted costs are distributed with the library.

**Reproduction.** `bench/fit_pair_costs.py --bdpa <BDPA checkout>`.

## 5. Underspecified and reconstructed segments

**Question.** How much epistemic spread is hidden when an underspecified
proto-segment or archiphoneme is replaced by a concrete stand-in grapheme?

**Procedure.** Three common comparative-method cover symbols are constructed via
`AbstractSegment.covering` and compared against compatible reflexes and
out-of-class segments (`bench/abstract_bounds_baseline.txt`): a guttural
laryngeal `*H` covering `{ħ, ʕ, h}` (`descriptive`, stand-in `h`), an
archiphonemic nasal `*N` covering `{m, n, ŋ}` (`distinctive`, stand-in `n`),
and a voicing-neutralized coronal stop `*T` covering `{t, d}` (`distinctive`,
stand-in `t`). Exact `[minimum, maximum]` bounds over all valid completions of
the coverage-normalized ratio are solved via Dinkelbach's fractional algorithm
([abstract-segments.md](abstract-segments.md)).

**Result** (`bench/abstract_bounds_baseline.txt`). For every compatible reflex,
the abstract bundle has point distance `0.0000` and exact lower bound `0.0000`,
while the upper bound records the worst-case realization cost (`[0.0000, 0.2500]`
for `*H`, `[0.0000, 0.2706]` for `*N`, `[0.0000, 0.1027]` for `*T`). A concrete
stand-in assigns an arbitrary `0.0000` to itself and positive point distances to
its sister reflexes (`d(h, ʕ) = 0.2500`, `d(n, m) = d(n, ŋ) = 0.2152`,
`d(t, d) = 0.1027`), and collapses non-zero intervals against out-of-class
segments (`*N` vs. `s` spans `[0.4712, 0.6800]`, whereas stand-in `n` reports a
single `0.4712`).

**Reproduction.** `bench/bench_abstract_bounds.py [--record]`.

## 6. Expert cognate judgments across families

**Question.** Within one concept, are words that experts judge cognate closer
than words that are not, and does the comparison with SCA hold outside BDPA?
BDPA has five families, is 65% Indo-European, and several of the library's
choices were made while looking at it (section 1); this test uses other data
and fits nothing on them.

**Data and procedure.** The CogCore datasets of Lexibank (wordlists with
expert cognate judgments) at the versions pinned in `bench/corpus/cogcore.tsv`,
of which the four sharing a source with BDPA are excluded. For each concept, at
most 40 seeded pairs of forms from different languages are aligned with each
scorer as substitution cost and the gap cost it has in section 1; a pair's
distance is its alignment cost over the length of the longer form. A concept's
score is the probability that a cognate pair is closer than a non-cognate pair
(AUC, ties counting one half), a dataset's score the mean over its concepts
with both kinds of pair; five datasets with fewer than 10 such concepts are
excluded, which leaves 56 datasets from 23 families. Forms are read on the
standardized side of Lexibank's slash notation; a pair a scorer cannot read
in full is left out for that scorer.

**Results** (`bench/cognates_baseline.txt`; mean over datasets, 95% bootstrap
interval over datasets): SCA 0.8639 [0.8460, 0.8816]; `distinctive` 0.8602
[0.8417, 0.8781]; `descriptive` 0.8692 [0.8509, 0.8876]; identity 0.8343;
consonant/vowel 0.8188; `phoible` 0.7497 (52 datasets, 18.1% of pairs
unread); `pbase-spe` 0.8038 (51 datasets, 22.2% unread). Against SCA, dataset
by dataset: `distinctive` −0.0036 [−0.0113, +0.0037], higher in 30 of 56;
`descriptive` +0.0053 [−0.0009, +0.0114], higher in 34 of 56; the valued
systems and the references are clearly below. Because a pair a scorer cannot
read is left out rather than charged, those means are taken over different
samples; on the pairs every scorer reads (51 datasets), SCA has 0.8694,
`distinctive` 0.8701 (+0.0007 [−0.0056, +0.0066]), `descriptive` 0.8768
(+0.0074 [+0.0022, +0.0125]), `phoible` 0.7653 and `pbase-spe` 0.8038, so the
valued systems are lower on the same pairs, not because of the ones they
cannot read. `descriptive` is above `distinctive` in 51 of 56 datasets
(+0.0090 [+0.0073, +0.0108]).

**Interpretation.** On data on which nothing was tuned, the categorical systems
separate cognates from non-cognates as well as SCA does, and `descriptive`
slightly better on a common sample of pairs. The identity scorer is not far behind, so much of what separates
cognates is exact identity of segments, and the margin a feature system adds is
a few hundredths. The valued systems are lower on the same pairs as well.

**Reproduction.** `bench/bench_cognates.py --data <dir> --fetch [--record]`.

## 7. Provenance fingerprints

Every baseline above was recorded at `behavior_version=8` and Unicode `16.0.0`; versions 9 and 10 change no distance between graphemes, so they hold for them unchanged. `abstract_bounds_baseline.txt` is re-recorded at version 10: its bounds are unchanged, and its coverage column follows the definition of version 9.
The exact `merkmal-system-fingerprint-v2` and default-weight
`merkmal-operation-fingerprint-v1` SHA-256 digests of all seven built-in
systems are recorded in `bench/system_fingerprints.tsv` and checked with
`bench/record_provenance.py --check`.

## References

List, Johann-Mattis. 2012. SCA: Phonetic alignment based on sound classes. In
Marija Slavkovik and Dan Lassiter (eds.), *New directions in logic, language,
and computation*, 32–51. Berlin, Heidelberg: Springer.
