# C API

The public C API is declared in [`include/merkmal.h`](../../include/merkmal.h).
It is strict ISO C99 (usable directly from C++ through its `extern "C"` guard),
has no external runtime dependencies, and reports failure through explicit
`mk_status` codes rather than `errno` or process termination. Public functions
are annotated with `MK_API`, so a shared-library build exports only the
supported interface. From 1.0 the API and ABI are stable within a major
version: a 1.x release adds functions, statuses and struct fields but removes
or changes none, and the shared library's SONAME carries the major version
(`libmerkmal.so.1`) ([release policy](../development/release-policy.md#stability)).
Changes between releases are recorded in [CHANGELOG.md](../../CHANGELOG.md).

For phonological background and how the operations fit together across
workflows, see [overview.md](overview.md). For a complete, self-contained C
program that segments an IPA string, looks up features, computes distances with
coverage, diagnoses a malformed token, and frees every allocation, see
[`examples/transcribe.c`](../../examples/transcribe.c).

## Ownership, lifetimes, and concurrency

Objects returned through `T **` output parameters are owned by the caller unless
documented otherwise:

- Registries are freed with `mk_registry_free`, resolved segments with
  `mk_segment_free`, bundles with `mk_bundle_free`, string lists with
  `mk_string_list_free`, and returned `char *` strings with `mk_string_free`.
  Every destructor tolerates `NULL`.
- On any non-`MK_OK` return, the library leaves nothing for the caller to free.
- Strings returned by `mk_string_list_get` and `mk_system_name`, and `const
  mk_system *` handles from `mk_registry_get_system`, are borrowed and remain
  valid until their owning list or registry is freed. Adding a runtime model to
  a registry does not invalidate existing `const mk_system *` pointers.
- `mk_system_kind`, `mk_status_string` and the build-identity functions return
  static storage, which must not be freed.
- **Concurrency:** the library keeps no mutable global state. Once a registry is
  populated, `const mk_registry *` and `const mk_system *` operations are
  read-only and safe to call concurrently from multiple threads, as are those
  on an `mk_segment`, which never changes after `mk_segment_new`. Mutating a
  registry (`mk_registry_add_model_text`, `mk_registry_free`) or mutating an
  individual `mk_bundle *` (`mk_bundle_set`) requires external synchronization
  if shared across threads.

`mk_string_list` is the library's only collection type. Feature sets are
string lists whose order carries no meaning.

## Structs the caller allocates

Seven structs are allocated by the caller and read or filled by the library:
`mk_score_options`, `mk_segment_comparison`, `mk_bundle_comparison`,
`mk_candidate_comparison`, `mk_diagnosis`, `mk_reading` and
`mk_natural_class_similarity`. Each begins with `size_t struct_size`, and each
has an `_init` function, defined in the header, that zeroes the struct and sets
`struct_size` to its size as the caller's header declares it:

```c
mk_score_options options;
mk_segment_comparison comparison;

mk_score_options_init(&options);       /* all defaults */
mk_segment_comparison_init(&comparison);
options.missing = MK_MISSING_HALF;
mk_system_segment_compare(system, "p", "a", &options, &comparison);
```

The size is what lets these structs grow after 1.0 without breaking a compiled
program. A field is only ever appended, and the library reads and writes the
fields it knows that fit in `struct_size`: a program built against an older
header passes a smaller struct, whose later fields the library then neither
reads nor writes, and one built against a newer header passes a larger struct
whose extra fields an older library leaves as `_init` set them. A
`struct_size` of zero (a struct that was never initialized, or was cleared
with `memset`) or one smaller than the first released layout returns
`MK_ERR_INVALID_ARGUMENT` and the struct is left untouched. So a struct is
initialized once, before its first use, and can then be reused; a library
call that zeroes it on failure keeps `struct_size`. Options passed as `NULL`
select every default, as before.

`mk_feature_view`, a borrowed array passed by value, is the one public struct
without a size: it will not grow, and a richer view would be a new type.

## System identity

```c
char *payload = NULL;
char *digest = NULL;

mk_system_semantic_fingerprint(system, &payload, &digest);
/* Store both with the result, then: */
mk_string_free(payload);
mk_string_free(digest);
```

The payload is canonical UTF-8 `key=value` text and the digest is its
lowercase SHA-256 hash. It identifies the selected model, scorer, geometry and
diacritic data, resolver, tone grammar, and baseline comparison policy. It
does not identify choices made by a particular calculation, such as a
non-default node-weight preset or the caller's tokenization policy; these are
to be recorded with the fingerprint. Either output may be `NULL`, but not both.
See [docs/method/semantic-fingerprint.md](../method/semantic-fingerprint.md).

## Diagnosing a refusal

```c
typedef struct mk_diagnosis {
    size_t struct_size;            /* mk_diagnosis_init */
    mk_status status;
    size_t valid_prefix_bytes;
    size_t offending_offset;
    char offending[8];
} mk_diagnosis;

mk_status mk_system_diagnose(const mk_system *system, const char *utf8_grapheme,
                             mk_diagnosis *out);
```

The diagnosis supports the checking of transcriptions. A bare
`MK_ERR_UNKNOWN_GRAPHEME` does not distinguish a mistyped combining mark, a
convention the library does not read, and a segment the system does not
contain. `mk_system_diagnose` reports the status, the longest prefix (cut at a
character boundary) that does resolve, and the character that follows it:

| input | status | valid prefix | offending |
| --- | --- | --- | --- |
| `pʰ` | `ok` | `pʰ` | — |
| `pʰ̳zz` | unknown grapheme | `pʰ` | `̳` |
| `¹²³⁴` | parse error | `¹²³` | `⁴` |
| `<?>` | source markup, not a sound | — | `<` |

The prefix localizes the problem and is often the intended segment.
`mk_system_diagnose` returns `MK_OK` unless its arguments are unusable (NULL
arguments or a struct not prepared with `mk_diagnosis_init` return
`MK_ERR_INVALID_ARGUMENT`, a failed allocation `MK_ERR_OOM`):
a refused grapheme is the normal case and is reported in `out->status`.

The library does not suggest a "nearest valid grapheme". An edit-distance
search over the inventory would present a guess as an answer; the prefix is
cheaper to compute and does not claim more than is known.

## How a grapheme was read

```c
typedef struct mk_reading {
    size_t struct_size;    /* mk_reading_init */
    mk_status status;      /* as in mk_diagnosis */
    unsigned kinds;        /* OR of mk_reading_kind */
    const char *path;      /* static */
    char *read_as;         /* owned */
    mk_string_list *steps; /* owned */
} mk_reading;

mk_status mk_system_reading(const mk_system *system, const char *utf8_grapheme,
                            mk_reading *out);
void mk_reading_clear(mk_reading *reading);
const char *mk_reading_kind_string(mk_reading_kind kind);
```

The struct is prepared with `mk_reading_init` and its owned fields are
released with `mk_reading_clear`, which keeps `struct_size` so that the struct
can be filled again.

Before a grapheme is scored it is normalized, looked up and, when no row
matches, synthesized from its parts. `mk_system_reading` reports what happened:
`path` says how it resolved (`inventory`, `tie-stripped` or
`affricate-retracted` for an attested row; `diacritics`, `vowel-cluster`,
`complex`, `consonant-cluster` or `tone` for a synthesized reading; `none` for
a refusal), `read_as` is the spelling that was looked up, and `steps` lists
every transformation on the way, each classified as one of four kinds:

| kind | what it is | examples |
| --- | --- | --- |
| `encoding` | the same symbol written with other code points | `ǎ` decomposed; `ʧ` read as `tʃ`; `ɡ` as `g`; `ε` as `ɛ` |
| `alias` | another notation of the same segment, by a convention CLTS documents | `:` as `ː`; Chao tone digits (`a⁵⁵`) read as tone levels; the macron below as retraction (`a̱` as `a̠`); `tˢ` as `ts`; `ɫ` as `lˠ`; `tʃ` matched to a retracted row |
| `policy` | a decision of this library about what a spelling means | several marks read as a set, whatever their order (`tʰʷ` and `tʷʰ`); two letters read as one complex segment (`ts`, `nd`, `tʃʰ`), or a tie bar removed to match a row (`t͡s`); a doubled letter read as a long segment (`aa`); an apostrophe before the letter as glottalization (`’w` as `ˀw`) |
| `projection` | information set aside, on purpose or because the system's scorer cannot read it | a leading stress mark dropped; the form after the last `/` read (`ˈt̪/t̪` as `t̪`); a label of the reading that no dimension of the system compares, directly or through a class label derived from it |

```
ʧ    inventory     tʃ   encoding: 'ʧ' is read as 'tʃ'
tˢ   inventory     ts   alias: 'tˢ' is read as 'ts'
’w   diacritics    ˀw   policy: an apostrophe before the letter is read as glottalization (ˀ)
ts   inventory     ts   policy: two letters are read as one complex segment
ˈa   inventory     a    projection: a leading stress mark is dropped
ai   vowel-cluster ai   (none)
```

Encoding and alias steps do not change what is compared; policy and projection
steps do, and a user who disagrees with one should rewrite the input instead. A source
convention applies only when the written form matches no row of the system, so
the same grapheme can read differently in two systems: `tʃ` is a row of the
categorical systems and an alias of the retracted row `t̠ʃ` in `phoible`.
The unread labels of a projection are reported for single segments of the
categorical systems. A
valued system refuses a mark it has no effect for, so its readings report
none; an effect on a feature the base row leaves without a value is not applied
and is not reported.

Python has `merkmal.reading(grapheme, *, system=None)`, returning a `Reading`
named tuple with the same fields and `kinds` and `steps` as tuples, and R has `reading()`, returning a
data frame with `kinds` and `steps` as list columns.

## Comparing segments

```c
mk_status mk_system_segment_compare(const mk_system *system,
                                    const char *utf8_a, const char *utf8_b,
                                    const mk_score_options *options,
                                    mk_segment_comparison *out);
mk_status mk_system_segment_distance(const mk_system *system,
                                     const char *utf8_a, const char *utf8_b,
                                     const mk_score_options *options, double *out);
const char *mk_comparability_string(mk_comparability comparability);
```

`mk_system_segment_compare` is the comparison: it fills an
`mk_segment_comparison` (see [Comparison detail and missing
values](#comparison-detail-and-missing-values)) with the dissimilarity, its
coverage, its comparability, the two terms of the ratio and the dimension
counts. `mk_system_segment_distance` returns the dissimilarity alone and is
cheaper, since it computes no coverage: two spellings of one segment return
`0.0` without being scored. `options` is `NULL` or an `mk_score_options`
prepared with `mk_score_options_init`, and selects the weight preset and the
missing-value policy for both. On failure `*out` is zeroed (`0.0`, or every
field of the comparison but `struct_size`). To compare the same segments many
times, resolve them once ([Resolved segments and distance
matrices](#resolved-segments-and-distance-matrices)).

A valued system skips any dimension on which either segment has no value (`0`
or `?` in PHOIBLE, `.` in the P-base systems), so a distance of `0.0` does not
distinguish "identical" from "nothing in common to compare". In `phoible`,
for example, `ae̯` and `ɹ̪̹̩` have no dimension on which both have a value, and
score `0.0`. (PHOIBLE's tone rows have a value only on `tone`; a tone row
against a segment is cross-tier, not a zero.)

`coverage` is the share of the system's declared dimensions that the score
compared, in `[0, 1]`, for every system. It is measured against the system, not the
segments, so a segment compared with itself reports less than 1.0 whenever it
leaves a dimension without a value: `("p", "p")` in
`phoible` is 27/38. `d(ae̯, ɹ̪̹̩)` in `phoible` is `(0.0, 0.0)`; `d(e, i)` in
`pbase-uftc`, which that table does not distinguish, is `(0.0, 0.75)`. The
library sets no threshold: what counts as too weak a comparison depends on the
application.

Categorical systems weigh every dimension that either segment specifies, and a
segment specifies few of the declared dimensions: `("p", "b")` in
`descriptive` compares 7 of 65 (`0.108`). A pair that reaches no scored
dimension at all reports `0.0`.

For a synthesized cluster (a diphthong, an untied consonant sequence), coverage
combines the coverage of each part comparison with the weights the distance
gives that part: nucleus and offglides, then components and the whole segment.
The length penalties that place `ai` further from `a` than `a` is from itself
measure no dimension and do not enter the coverage. Only categorical systems
synthesize clusters.

`comparability` reports whether the pair was comparable at all:

| value | meaning |
| --- | --- |
| `MK_CMP_OK` | same tier, shared dimensions; the score is a measurement |
| `MK_CMP_CROSS_TIER` | a tone against a segment, in any system (in PHOIBLE, a row valued `tone=+`). The score is the geometry file's declared `tier_policy.cross_tier_cost`, not a measurement, and coverage is `0.0` |
| `MK_CMP_NO_SHARED_DIMENSION` | same tier, no dimension on which both have a value. A `0.0` here means "nothing to compare", not "identical" |

The cross-tier cost is part of the data, not of the code: it is
`tier_policy.cross_tier_cost` in
[`data/geometries/merkmal-default.json`](../../data/geometries/merkmal-default.json),
so a change to it is a versioned data change. Its value is 1.0, meaning
incomparable. The reasons are given in the note beside it in that file: expert
alignments never place a tone in the same column as a segment, the alignment
sweep in `bench/sweep_tone_distance.py` does not distinguish costs above about
0.7 from refusing to compare, and a cost computed through the geometry would
depend on how many features the other segment has rather than on any property
of tone.

## Comparison detail and missing values

```c
typedef enum mk_missing_policy {
    MK_MISSING_DEFAULT = 0, MK_MISSING_JOINT, MK_MISSING_HALF, MK_MISSING_FULL
} mk_missing_policy;

typedef struct mk_score_options {
    size_t struct_size;             /* mk_score_options_init */
    const char *node_weights;       /* NULL for the default weights */
    mk_missing_policy missing;      /* MK_MISSING_DEFAULT for the system's own rule */
    mk_missing_policy unknown;      /* MK_MISSING_DEFAULT to follow `missing` */
    mk_missing_policy inapplicable; /* MK_MISSING_DEFAULT to follow `missing` */
} mk_score_options;
```

A distance is a ratio: the weighted differences over the weight of the
dimensions compared. `mk_system_segment_compare` returns both terms with the
counts they rest on, so that a caller can see what a score was computed from,
and lets the caller choose how a dimension with a value on one side only (a
missing value) is scored. `options` may be NULL for the defaults. Every
comparison of segments takes the same options: the distance functions, the
resolved segments, the distance matrices and the candidate sets.

| policy | label | a dimension with a value on one side only |
| --- | --- | --- |
| `MK_MISSING_DEFAULT` | `default` (`system`) | the system's own rule: categorical systems charge half the weight of a binary dimension (one pole against neither) and the full weight of a privative leaf or a node group; valued systems do not compare it |
| `MK_MISSING_JOINT` | `joint` (`skip`) | not compared: only dimensions both segments specify enter the ratio |
| `MK_MISSING_HALF` | `half` | half its weight |
| `MK_MISSING_FULL` | `full` | its full weight |

An ordered scale (vowel height, tone level) that does not apply to one of the
two segments is never compared, under any policy, and is not counted as
specified on one side: a consonant has no vowel height, and the major class
already carries that difference. Abstract segments keep unknown values open and
report bounds instead; they ignore the policy.
`mk_missing_policy_string` and `mk_missing_policy_from_string` convert between
a policy and its label; the parser also accepts the two spellings in
parentheses, which the Python and R bindings use (`missing="system"`,
`unknown="skip"`).

`missing` treats every one-sided dimension alike. `unknown` and `inapplicable`
refine it by the reason the other side has no value. An *unknown* cell is one
whose value exists but is not recorded: a valued system's `?` and `.`, or a
feature its row does not list. An *inapplicable* cell is one where the
dimension does not apply: a valued system's `0`, and, in a categorical system,
any dimension one segment leaves unset, since its rows mark every dimension
that applies. Each takes the same values as `missing`: `MK_MISSING_DEFAULT`
(here: follow `missing`), `MK_MISSING_JOINT` (not compared),
`MK_MISSING_HALF` or `MK_MISSING_FULL` (half or all of the weight). The
defaults change no score. Categorical systems have no unknown cells, so `unknown` changes nothing
there. The complete table, for one dimension of weight *w* and difference *d*
in `[0, 1]`:

| side a | side b | contributes to the ratio |
| --- | --- | --- |
| value | value | *w·d* over *w* |
| value | unknown | as `unknown`: nothing, *w/2* over *w*, or *w* over *w* |
| value | inapplicable | as `inapplicable`: nothing, *w/2* over *w*, or *w* over *w* |
| unknown | unknown | nothing |
| inapplicable | inapplicable | nothing |
| unknown | inapplicable | nothing |

Under `MK_MISSING_DEFAULT` a row takes the `missing` rule instead: for
`MK_MISSING_DEFAULT`, nothing in a valued system and the half or full charge of
the table above in a categorical one. P-base's third value `n` counts as a
value against `+` or `-` (difference 1/2) and as no value against an empty
cell. Coverage is `dimensions_compared` over `dimensions_declared` for every
system and every policy.

`mk_segment_comparison` holds:

| field | meaning |
| --- | --- |
| `distance` | the score, `numerator / denominator` for a pair of single segments |
| `numerator`, `denominator` | the weighted differences and the weight of the dimensions compared |
| `dimensions_declared` | the dimensions the system's scorer can read (as many as an abstract segment of the system has columns) |
| `dimensions_either` | those with a value on at least one side |
| `dimensions_both` | those with a value on both sides |
| `dimensions_compared` | those in the denominator: `dimensions_both` under `joint`, `dimensions_either` under `half` and `full` |
| `joint_specification` | `dimensions_both / dimensions_either`: how much of what the two segments specify is specified by both |
| `coverage`, `comparability` | as in [Comparing segments](#comparing-segments) |
| `composite` | true for a cluster, a cross-tier pair or an abstract segment, whose score combines several comparisons; the terms and counts are then 0 |

The three shares answer different questions. `coverage` (`dimensions_compared`
over the system's declared dimensions) says how much of
the system a comparison reached; `joint_specification` says how much of what
the segments themselves specify both of them specify; `dimensions_compared`
over `dimensions_either` says how much of that the score rests on, which is
what the policy changes. In `phoible`, `p` against itself has coverage 27/38
and joint specification 1.

The Python binding exposes the same as `merkmal.compare(a, b, *, system=None,
node_weights=None, missing=None, unknown=None, inapplicable=None)`, returning
a `SegmentComparison`, and takes `missing=`, `unknown=`, and `inapplicable=` in
`merkmal.distance`, `merkmal.distance_with_coverage` and
`merkmal.distance_matrix`; R has `compare()` and `missing`, `unknown`, and
`inapplicable` arguments in `distance()`, `distance_with_coverage()`, and
`distance_matrix()`.

## Resolved segments and distance matrices

```c
mk_status mk_segment_new(const mk_system *system, const char *utf8_grapheme, mk_segment **out);
void mk_segment_free(mk_segment *segment);
const mk_system *mk_segment_system(const mk_segment *segment);
const char *mk_segment_grapheme(const mk_segment *segment);
const char *mk_segment_normalized(const mk_segment *segment);
mk_status mk_segment_features(const mk_segment *segment, mk_string_list **out);
mk_status mk_segment_compare(const mk_segment *a, const mk_segment *b,
                             const mk_score_options *options, mk_segment_comparison *out);
mk_status mk_segment_distance(const mk_segment *a, const mk_segment *b,
                              const mk_score_options *options, double *out);
mk_status mk_segment_distance_matrix(const mk_segment *const *rows, size_t row_count,
                                     const mk_segment *const *columns, size_t column_count,
                                     const mk_score_options *options,
                                     double *distances, double *coverage);
mk_status mk_system_distance_matrix(const mk_system *system,
                                    const char *const *utf8_graphemes, size_t count,
                                    const mk_score_options *options,
                                    double *distances, double *coverage,
                                    size_t *failed_index);
```

Every comparison of two graphemes normalizes both, looks them up and, when no
row matches, synthesizes them, before it scores anything. An `mk_segment` is a
grapheme resolved once: `mk_segment_new` does that work and keeps the result,
and `mk_segment_compare` and `mk_segment_distance` score two of them exactly
as `mk_system_segment_compare` and `mk_system_segment_distance` score the same
graphemes, without resolving them again. It returns the statuses of
`mk_system_grapheme_features` for a grapheme the system does not read. The
segment borrows its system (both segments compared must share it, or the call
returns `MK_ERR_INVALID_ARGUMENT`) and is freed with `mk_segment_free` before
the registry. `mk_segment_grapheme` is the grapheme as written,
`mk_segment_normalized` the spelling the system resolved (the inventory row,
or the normalized form a segment was synthesized from), and
`mk_segment_features` its features, as `mk_system_grapheme_features` lists
them.

`mk_segment_distance_matrix` scores every row against every column into a
caller-allocated row-major array: `distances[i * column_count + j]` is
`mk_segment_distance(rows[i], columns[j])`, and the optional `coverage` array
receives the coverage of `mk_segment_compare` in the same layout. With
`columns == NULL` the columns are the rows; the comparison is symmetric, so
each unordered pair is scored once and mirrored. `mk_system_distance_matrix`
resolves `count` graphemes once each and builds the square matrix, reporting
the index of a grapheme it cannot read in `*failed_index`. A pair that the
system refuses to score, two different tones of a valued system (which
`mk_segment_compare` refuses with `MK_ERR_UNSUPPORTED_MODEL`), is `NaN` in the
matrix rather than a failure of the whole call.

```c
const char *stops[4] = {"p", "b", "t", "d"};
double matrix[16];
size_t failed_index = 0;

if (mk_system_distance_matrix(system, stops, 4, NULL, matrix, NULL, &failed_index) == MK_OK) {
    /* matrix[0 * 4 + 1] is d(p, b); matrix[1 * 4 + 0] is the same value */
}
```

[`examples/abstract_and_compare.c`](../../examples/abstract_and_compare.c)
builds and runs this matrix and a comparison of two resolved segments.

Resolving once is what the repetition saves; the scoring itself costs the
same. On the descriptive system, 1,000 comparisons of `p` and `b` take about
13 ms as strings and 9 ms as resolved segments, and the matrix of all 790
inventory segments takes about 4.6 s, against 16 s for a loop over every
ordered pair of strings. Python has `merkmal.distance_matrix(segments,
other=None, ...)`, returning a list of rows and scoring without holding the
GIL; R's `distance_matrix()` calls `mk_segment_distance_matrix`.

## Feature vectors

```c
mk_status mk_system_vector_width(const mk_system *system, size_t *out);
mk_status mk_system_vector_labels(const mk_system *system, mk_string_list **out);
mk_status mk_system_feature_vector(const mk_system *system, const char *utf8_grapheme,
                                   double *values, size_t capacity, size_t *written);
```

The other lookup functions return feature *labels*. These functions return a
fixed-width numeric vector, for statistical and machine-learning models that
require numbers. `values` must have room for `mk_system_vector_width` entries;
when the buffer is too small the call returns `MK_ERR_INVALID_ARGUMENT` and
`*written` reports the width needed. A grapheme that does not resolve returns
its refusal status with `*written` set to 0.

The encoding follows `soundvectors` (Rubehn et al. 2024):

| value | meaning |
| ---: | --- |
| `+1` | the feature is present |
| `-1` | it applies to this kind of segment and is absent |
| `0` | it does not apply (or, in a table that does not distinguish the two, the source does not say) |
| `NaN` | a valued system's `?`: the value is not known |

The distinction between the last three rows is the reason the mapping is part
of the library: a valued system separates "does not apply" (`0` in PHOIBLE),
"unknown" (`?`) and "absent" (`-`), and a mapping written by each caller can
easily conflate them.

**Ordered scales** cannot use `0` for a middle level, since `0` already means
that the scale does not apply. A scale of *n* levels maps level *i* to *i/n*,
so scale columns lie in `(0, 1]`. In `distinctive`, `vowel_height` is 0.14 for
`i`, 0.43 for `e`, 1.0 for `a`, and 0 for `p`.

**The basis differs by system.** The columns are exactly the dimensions the
system's scorer reads, so graphemes with equal vectors are at distance zero. A
valued system's columns are its own inventory columns. A system that declares
`scalar_dimensions` uses those, followed by the geometry's ordered scales. The
remaining systems use the geometry's leaves, its ordered scales, and one-hot
node-group columns named `Node=label` (+1 when the label is present, −1 when
the node is set by another label, 0 when the node is unset).

A synthesized cluster (a diphthong or a consonant cluster) is scored from its
parts as well as from its own features, so in a categorical system the segment
columns are followed by cluster columns: `components`, the number of parts (0
for a single segment), then one block of segment columns per part, up to three
(`c1:voice`, ..., `c3:...`), zero where there is no part. The segment columns
lead every vector and are those of the grapheme itself, so a caller that only
compares segments can read them alone. With the cluster columns, graphemes with
equal vectors are at distance zero, clusters included. Valued systems
synthesize no clusters and have the segment columns only. The widths in the
built-in data are 273 for `distinctive` (68 segment columns), 281 for
`descriptive` (70), 38 for `phoible` and 23 for `pbase-hc`. Callers should obtain the width and order from
`mk_system_vector_width` and `mk_system_vector_labels` rather than assume them;
the labels are unique within a system, so a column can be addressed by name.

There is no function that vectorizes a token list: that is a loop over
`mk_system_feature_vector`. The library provides segment-level operations
only.

## Abstract segments

```c
typedef struct mk_bundle_comparison {
    size_t struct_size;     /* mk_bundle_comparison_init */
    double distance;
    double coverage;
    double minimum;
    double maximum;
    mk_comparability comparability;
} mk_bundle_comparison;

mk_status mk_bundle_new(const mk_system *system, mk_bundle **out);
mk_status mk_bundle_from_grapheme(const mk_system *system, const char *utf8_grapheme, mk_bundle **out);
mk_status mk_bundle_from_text(const mk_system *system, const char *text, mk_bundle **out,
                              char **diagnostic_out);
mk_status mk_bundle_copy(const mk_bundle *bundle, mk_bundle **out);
void mk_bundle_free(mk_bundle *bundle);
mk_status mk_bundle_to_text(const mk_bundle *bundle, char **out);
mk_status mk_bundle_column_count(const mk_bundle *bundle, size_t *out);
mk_status mk_bundle_column_name(const mk_bundle *bundle, size_t index, const char **out);
mk_status mk_bundle_column_values(const mk_bundle *bundle, const char *column, mk_string_list **out);
mk_status mk_bundle_set(mk_bundle *bundle, const char *column, const char *cell);
mk_status mk_bundle_get(const mk_bundle *bundle, const char *column, char **cell_out);
mk_status mk_bundle_compare(const mk_bundle *a, const mk_bundle *b,
                            const mk_score_options *options, mk_bundle_comparison *out);
mk_status mk_bundle_compatible(const mk_bundle *bundle, const char *utf8_grapheme, bool *out);
mk_status mk_bundle_compatible_graphemes(const mk_bundle *bundle, const char *const *utf8_anchors,
                                         size_t anchor_count, mk_string_list **out);
mk_status mk_bundle_covering(const mk_system *system, const char *const *utf8_graphemes,
                             size_t count, mk_bundle **out, size_t *failed_index);
```

A bundle is a feature specification without a grapheme: one cell per dimension
the system's scorer reads, each holding the values the segment may have (`+`,
`-`, an ordinal level or range `lo..hi`, alternatives `a|b`, `?` when the
dimension applies with unknown value, `*` when applicability is also open, or
`0` when inapplicable). A comparison reports the scorer's point distance over
the dimensions both sides specify, its coverage, and the exact `minimum` and
`maximum` over every valid completion:

```c
mk_bundle *proto_t = NULL;
mk_bundle *reflex_d = NULL;
mk_bundle_comparison cmp;

mk_bundle_comparison_init(&cmp);
/* Voicing-neutralized alveolar stop: start from /t/, leave voicing open. */
if (mk_bundle_from_grapheme(system, "t", &proto_t) == MK_OK &&
    mk_bundle_set(proto_t, "voice", "?") == MK_OK &&
    mk_bundle_from_grapheme(system, "d", &reflex_d) == MK_OK &&
    mk_bundle_compare(proto_t, reflex_d, NULL, &cmp) == MK_OK) {
    /* cmp.distance == 0.0, cmp.minimum == 0.0, cmp.maximum ~= 0.1027 */
}
mk_bundle_free(reflex_d);
mk_bundle_free(proto_t);
```

`mk_bundle_column_count`, `mk_bundle_column_name` (borrowed from the registry)
and `mk_bundle_column_values` (owned list) inspect the system's column schema;
`mk_bundle_to_text` and `mk_bundle_get` return owned strings freed with
`mk_string_free`. Both bundles passed to `mk_bundle_compare` must belong to the
same `mk_system` pointer. Of its options only the weight preset applies: the
bounds range over the completions of what a bundle leaves open, so a
missing-value policy other than the default returns `MK_ERR_INVALID_ARGUMENT`. Synthesized clusters and bare tones cannot be turned
into bundles (`MK_ERR_UNSUPPORTED_MODEL`). The cell grammar and semantics are
described in [docs/method/abstract-segments.md](../method/abstract-segments.md).
A bundle borrows its system and must be freed before the registry.

`mk_bundle_compatible_graphemes` lists the inventory graphemes that are
completions of a bundle, without tones and placeholder consonants. They are
ranked by their mean plain distance (`mk_segment_distance`, default options) to the
anchors passed, ties broken by inventory order; with no anchor they are in
inventory order. The anchor is an argument, not part of the bundle, so a
bundle's identity stays its cells and text round trips carry nothing hidden;
the Python and R bindings remember the anchor of a bundle made from a grapheme
(that grapheme, kept through edits) or by `mk_bundle_covering` (its members),
and pass it. `mk_bundle_covering` builds the smallest bundle whose completions
include every grapheme given.

## Feature queries

```c
#define MK_MINIMAL_MATRIX_EXACT_LIMIT 40
#define MK_MINIMAL_MATRIX_NODE_BUDGET 500000

mk_status mk_system_matching(const mk_system *system, const char *query, bool exact,
                             mk_string_list **out, char **diagnostic_out);
mk_status mk_system_shared_features(const mk_system *system, const char *const *utf8_graphemes,
                                    size_t count, mk_string_list **out, size_t *failed_index);
mk_status mk_minimal_matrix_new(const mk_system *system, const char *const *utf8_graphemes,
                                size_t count, mk_minimal_matrix **out, size_t *failed_index);
void mk_minimal_matrix_free(mk_minimal_matrix *matrix);
size_t mk_minimal_matrix_segment_count(const mk_minimal_matrix *matrix);
const char *mk_minimal_matrix_segment(const mk_minimal_matrix *matrix, size_t index);
size_t mk_minimal_matrix_column_count(const mk_minimal_matrix *matrix);
const char *mk_minimal_matrix_column(const mk_minimal_matrix *matrix, size_t index);
const char *mk_minimal_matrix_cell(const mk_minimal_matrix *matrix, size_t segment, size_t column);
const char *mk_minimal_matrix_method(const mk_minimal_matrix *matrix);
size_t mk_minimal_matrix_group_count(const mk_minimal_matrix *matrix);
mk_status mk_minimal_matrix_group(const mk_minimal_matrix *matrix, size_t index,
                                  mk_string_list **out);
```

`mk_system_matching` lists the inventory graphemes whose features agree with a
query written as bundle text; columns left out are `*`, or `0` with `exact`.
Bundle text, here and in `mk_bundle_from_text`, ignores blanks around names,
cells, `=` and `;` (`" vocoid = - "` is `vocoid=-`) and empty items, and
refuses a column given twice (`MK_ERR_PARSE`) rather than keep the last
value. On a parse failure the optional `diagnostic_out` receives an owned
message naming what failed, to free with `mk_string_free`:
`unknown column 'voiced'`, `column 'voice' given twice`,
`cell voice='x' does not parse`, or for `-` on a privative column
`cell nasal='-' does not parse; nasal is privative: its segments have it (+)
or lack it (0), and '-' is not one of its values`.
`mk_system_shared_features` returns the single-valued cells of the covering
bundle as `column=value`, in column order. `mk_minimal_matrix_new` finds a
smallest set of columns on which every distinguishable pair of segments
differs: exactly, and the first such set in column order, for up to 40
distinct segments; greedily beyond that or past the node budget, which
`mk_minimal_matrix_method` reports. Pairs that differ in no column are grouped
as maximal cliques (`mk_minimal_matrix_group`). The functions taking a list of
graphemes report the index of the first one that fails in `failed_index`, as
`mk_candidates_new` does. The Python and R functions `matching`,
`shared_features` and `minimal_matrix`, and the browser demonstration's
queries, are these calls; see [feature-queries.md](feature-queries.md).

## Candidate sets

```c
typedef struct mk_candidate_comparison {
    size_t struct_size;  /* mk_candidate_comparison_init */
    double minimum, maximum, mean;
    size_t argmin_a, argmin_b, argmax_a, argmax_b;
    size_t pairs;
} mk_candidate_comparison;

mk_status mk_candidates_new(const mk_system *system, const char *const *utf8_graphemes,
                            size_t count, mk_candidates **out, size_t *failed_index);
void mk_candidates_free(mk_candidates *candidates);
size_t mk_candidates_size(const mk_candidates *candidates);
const char *mk_candidates_get(const mk_candidates *candidates, size_t index);
mk_status mk_candidates_compare_segment(const mk_candidates *candidates, const char *utf8_segment,
                                        const mk_score_options *options,
                                        mk_candidate_comparison *out);
mk_status mk_candidates_compare(const mk_candidates *a, const mk_candidates *b,
                                const mk_score_options *options,
                                mk_candidate_comparison *out);
```

A candidate set is a finite list of segments a position may stand for: the
reflexes a reconstruction allows, the alternatives of an uncertain
transcription, or the realizations of an archiphoneme such as a homorganic
nasal. Where an abstract segment keeps a value open and bounds the distance
over every completion, a candidate set bounds it over the listed segments only:
its `minimum` and `maximum` are attained by actual candidates, named by the
`argmin_*` and `argmax_*` indexes, and are never wider than the bounds of the
abstract segment that covers the same list. `mean` is the unweighted mean over
the `pairs` compared.

Every candidate must resolve in the system; `mk_candidates_new` returns the
status of the first that does not, with its index in `*failed_index`. A
repeated candidate is kept once, in first-seen order. Each candidate is
resolved once, as an `mk_segment`, and the comparisons are those of
`mk_segment_distance`, so `options` selects the weights and the missing-value
policy as there; a set compared with an identical set is scored as a symmetric
matrix. Two sets compared with `mk_candidates_compare`
must belong to the same system. A set borrows its system and must be freed
before the registry.

In the descriptive system, the nasals {m, n, ŋ} against `p` range from 0.5
(`m`) to 0.683 (`ŋ`); the abstract nasal covering all three, with place left
open, bounds the same comparison at 0.5 to 0.711, because it also admits
places none of the candidates has.

Python has `merkmal.CandidateSet(graphemes, system=None, registry=None)`,
whose `compare(other, node_weights=None, missing=None, unknown=None,
inapplicable=None)` takes a segment or another set and returns a
`CandidateComparison` (minimum, maximum, mean, nearest and farthest pair,
pairs). R has `candidate_set(graphemes, system, registry)` and
`compare(set, other, node_weights, missing, unknown, inapplicable)`, with
`other` a grapheme or another candidate set.

## Natural classes

```c
typedef struct mk_natural_class_similarity {
    size_t struct_size;  /* mk_natural_class_similarity_init */
    double similarity;
    size_t shared, only_a, only_b;
} mk_natural_class_similarity;

mk_status mk_natural_classes_new(const mk_system *system, const char *const *utf8_graphemes,
                                 size_t count, mk_natural_classes **out, size_t *failed_index);
void mk_natural_classes_free(mk_natural_classes *classes);
size_t mk_natural_classes_segment_count(const mk_natural_classes *classes);
const char *mk_natural_classes_segment(const mk_natural_classes *classes, size_t index);
size_t mk_natural_classes_count(const mk_natural_classes *classes);
mk_status mk_natural_classes_members(const mk_natural_classes *classes, size_t class_index,
                                     mk_string_list **out);
mk_status mk_natural_classes_features(const mk_natural_classes *classes, size_t class_index,
                                      mk_string_list **out);
mk_status mk_natural_classes_similarity(const mk_natural_classes *classes, const char *utf8_a,
                                        const char *utf8_b, mk_natural_class_similarity *out);
```

Segment distances do not depend on the inventory a segment belongs to.
Natural-class similarity does: two segments are similar to the extent that the
classes of the inventory that contain one also contain the other. Following
Frisch, Pierrehumbert and Broe (2004), the similarity is the number of classes
containing both, over the number containing both or exactly one. Adding a
segment to an inventory can create or split classes and change every
similarity, which is the point of the measure.

Each segment is read as a fully specified abstract segment of the system
(`mk_bundle_from_grapheme`), and each value it specifies is an *atom*:

- a binary column gives `+` or `-` (P-base's third value and "does not apply"
  give no atom);
- a node group gives one atom per label (`Manner=fricative`);
- an ordered scale gives threshold atoms, "at or below level t" and "above
  level t" for every cut, as binary features such as [high] and [low] do. Their
  conjunctions are the ranges of the scale, so classes keep its order.

The natural classes are the distinct non-empty sets of inventory segments that
a conjunction of one or more atoms picks out. They are found by closing the atom
extensions under intersection; more than 2^20 classes returns
`MK_ERR_UNSUPPORTED_MODEL`. `mk_natural_classes_features` describes a class by
the atoms all its members share (for a scale, their range, unless it is the
whole range the inventory uses); the class is exactly the set of inventory
segments with those values.

The measure is sensitive to the feature system as well as to the inventory. In
`phoible`, /i u a/ places /i/ and /a/ equally far from /u/ (1/3 each); adding
/e/ makes /i/ closer to /u/ than /a/ is (0.375 against 0.25), the effect that
Gopal (2018) discusses. A segment that is not a single segment (a cluster, a
tone) is refused with its index.

Python has `merkmal.NaturalClasses(inventory, system=None, registry=None)`,
with `segments`, `classes` (members and features), `similarity(a, b)` returning
a `NaturalClassSimilarity` and `matrix()`. R has `natural_classes(inventory,
system, registry)`, returning the segments, the classes, and the similarity and
shared-class matrices.

## Status codes

`mk_status` values are:

- `MK_OK`
- `MK_ERR_INVALID_ARGUMENT`
- `MK_ERR_UNKNOWN_SYSTEM`
- `MK_ERR_UNKNOWN_GRAPHEME`
- `MK_ERR_UNSUPPORTED_MODEL`
- `MK_ERR_PARSE`
- `MK_ERR_OOM`
- `MK_ERR_SOURCE_MARKER`
- `MK_ERR_DUPLICATE_SYSTEM`: a registry already holds a system by that name
- `MK_ERR_NO_TREE_PATH`: `mk_feature_distance` on a feature with no path in the geometry tree
- `MK_ERR_UNKNOWN_FEATURE`: `mk_sound_distance` or a bundle given a label or column the geometry does not know

New values are appended, so existing values keep their numbers. A `switch`
with a `default` label is unaffected by an addition; one that enumerates every
value will warn until it handles the new one.

Three statuses mean "not a segment", and a caller checking transcriptions will
usually treat them differently:

| status | meaning |
| --- | --- |
| `MK_ERR_UNKNOWN_GRAPHEME` | no path recognized the input; the system may lack the segment, or the spelling may be wrong |
| `MK_ERR_PARSE` | a path recognized the *shape* and rejected the content, as with a Chao run of four or more digits, three length marks, or a mark written twice on one letter (`tʰʰ`) |
| `MK_ERR_SOURCE_MARKER` | not a transcription: CLTS's `<?>`, CLDF's `<<...>>`, or a `+`, `_` or `#` boundary marker. The gap is in the source, not in the library |

A fourth refusal, `MK_ERR_UNSUPPORTED_MODEL`, is returned for a tone-bearing
grapheme in a system without tone support (see
[Systems without tone support](#systems-without-tone-support)).

`mk_system_is_segment` reports `false` for the three statuses in the table and
returns `MK_OK`; `mk_system_grapheme_features` or `mk_system_diagnose` gives
the reason.

`mk_status_string(status)` returns a stable English label suitable for logs
and error messages, in static storage that must not be freed. A value outside
the enumeration gives `"unknown status"`.

```c
const char *mk_status_string(mk_status status);
```

## Build identity

```c
#define MK_VERSION_MAJOR 1
#define MK_VERSION_MINOR 0
#define MK_VERSION_PATCH 0
#define MK_VERSION_STRING "1.0.0"

const char *mk_version_string(void);   /* the linked library's version */
const char *mk_data_profile(void);     /* "full" or "cc-by" */
const char *mk_unicode_version(void);  /* Unicode version of the NFC/NFD tables */
const char *mk_default_system(void);   /* default system name ("descriptive") */
```

The macros describe the header a caller compiled against and the functions
the library actually linked; the two can differ after a shared-library
upgrade. All four functions return static storage and cannot fail. The
version is that of the API. The data profile and the Unicode version can also
change a result between builds of one version, and
`mk_system_semantic_fingerprint` is the value to store with any result that is
kept.

## Registry

```c
mk_status mk_registry_new_builtin(mk_registry **out);
void mk_registry_free(mk_registry *registry);
mk_status mk_registry_list_systems(const mk_registry *registry, mk_string_list **out);
mk_status mk_registry_get_system(const mk_registry *registry, const char *name, const mk_system **out);
mk_status mk_registry_add_model_text(mk_registry *registry, const char *model_text,
                                     size_t model_text_length, const char **name_out,
                                     char **diagnostic_out);
```

`mk_registry_new_builtin` creates a registry containing the compiled-in
systems; `mk_registry_list_systems` lists them in registration order,
compiled-in systems first. `mk_registry_add_model_text` adds a caller-supplied
runtime model in the format described in
[runtime-model-format.md](runtime-model-format.md). The model text is copied
into the registry and need not outlive the call. On any failure the registry
is unchanged.

A name already in the registry, including the name of a compiled-in system, is
refused with `MK_ERR_DUPLICATE_SYSTEM`. Since `mk_registry_get_system` looks a
system up by name, a second system under an existing name would be
unreachable; the caller can instead rename the model and retry. A runtime
model therefore cannot replace a built-in system by reusing its name.

Runtime models (`@type categorical` or `@type valued`) are validated strictly
unless they declare `@validation permissive`: every categorical feature must be
known to the geometry (and every `@feature` in a valued model must name a real
geometry node), every grapheme must carry a feature that is scored, graphemes
must be unique, and unrecognized lines are rejected. Without this check, a
model whose features the geometry does not know would register and then return
`0.0` for every comparison, which cannot be told apart from "these segments are
identical".
When `diagnostic_out` is not `NULL`, a failure may return an owned diagnostic
naming the offending line and token; it is freed with `mk_string_free`. When
`name_out` is not `NULL`, `MK_OK` writes the registered system name to it,
borrowed from the registry.

The text is a pointer and a byte count, so a buffer without a terminator, such
as a mapped file or a Python `bytes` object, can be passed as it is; nothing
past `model_text_length` is read. For a C string the count is
`strlen(model_text)`. An embedded NUL byte returns `MK_ERR_PARSE` rather than
truncating the text: the format is line-oriented, and a NUL would otherwise
end the model early and register the part before it as the whole model.

System pointers returned by `mk_registry_get_system` remain valid until the
registry is freed. Adding a model does not invalidate an existing system
pointer.

## Systems

```c
mk_status mk_system_name(const mk_system *system, const char **out);
mk_status mk_system_kind(const mk_system *system, const char **out);
mk_status mk_system_inventory(const mk_system *system, mk_string_list **out);
mk_status mk_system_is_segment(const mk_system *system, const char *utf8_grapheme, bool *out);
mk_status mk_system_grapheme_features(const mk_system *system, const char *utf8_grapheme, mk_string_list **out);
mk_status mk_weight_presets(mk_string_list **out);
bool mk_weight_preset_valid(const char *node_weights);
```

`mk_system_name` and `mk_system_kind` serve a caller that holds a system
pointer but not the name under which it was looked up. The kind is
`categorical` or `valued`. The kind determines what coverage means: it is a fraction of the declared
dimensions in both, but a categorical system declares many dimensions that a
given segment leaves unset. The two functions have the same
signature but different lifetimes: the name is owned by the registry, the kind
is static.

`mk_system_inventory` lists the graphemes of the system's own table (in UTF-8
byte order for a compiled-in system, in file order for a runtime model).
Graphemes the resolver derives from a base segment and diacritics are not
included, since that set is unbounded.

`mk_score_options::node_weights` may be `NULL` (the default weights) or one of the presets
`"flat"`, `"ignore-length"`, `"ignore-prosodic"`, `"ignore-secondary"`,
`"ignore-tone"`, `"segmental"`, `"tone-heavy"`, `"tone-only"` and `"balanced"`,
defined in
[`data/geometries/merkmal-default.json`](../../data/geometries/merkmal-default.json).
An unknown preset returns `MK_ERR_INVALID_ARGUMENT`. `mk_weight_presets` lists
the compiled-in preset names in table order, and `mk_weight_preset_valid` tests
whether a name (or `NULL` for default) is valid.

In the categorical systems (among the built-in ones, `distinctive` and
`descriptive`), lookup and distance also accept segments that are not listed in the table but
are synthesized from listed ones, as they occur in lexical datasets: vowel
sequences such as `ai`, `aːi`, `əi³¹` and `ɛï³³`, precomposed vowels with
modifiers such as `ṵː`, affricates written without a tie bar such as `tʂʰ` and
`kɣ`, prenasalized consonants such as `ᵐb`, `ⁿdʳ`, `mb` and `nd`, labial-velar
stops such as `kpʷ` and `ɡb`, and tone-bearing syllabic consonants such as
`ŋ̀`. An affricate, labial-velar or prenasalized stop written without a tie
bar is derived only when the system lists both of its letters, so a runtime
model listing `t` but not `ʃ` does not accept `tʃ`. The valued systems do not
synthesize segments; they accept only the sequences their source tables list.

A synthesized vowel sequence carries position-qualified and movement features
rather than the contradictory unqualified qualities of its components:

```text
vowel
diphthong
n1-open
n2-close
move-height-open-close
```

`mk_system_is_segment` is a predicate for screening untrusted source data
before feature lookup; `mk_system_grapheme_features` returns the refusal
status for input it does not accept. A token that is only tone, such as `³¹`
or `˦˨`, is accepted by the categorical systems as a tone segment carrying the
unscored feature `tonal-autosegment`; source markup is refused with
`MK_ERR_SOURCE_MARKER`.

## Geometry and Unicode

```c
mk_status mk_feature_distance(const char *feature_a, const char *feature_b, int *out);
mk_status mk_sound_distance(mk_feature_view a, mk_feature_view b, const mk_score_options *options,
                            double *out);
mk_status mk_normalize_grapheme(const char *utf8_in, char **utf8_out);
mk_status mk_unicode_normalize(const char *utf8_in, mk_normalization_form form, char **utf8_out);
mk_status mk_tokenize_ipa(const char *utf8_in, mk_string_list **out);
mk_status mk_system_tokenize_ipa(const mk_system *system, const char *utf8_in, mk_string_list **out);
mk_status mk_ascii_chao_digits(const char *utf8_in, char **utf8_out);
mk_status mk_merge_tone_digits(const mk_string_list *segments, mk_string_list **out);
mk_status mk_tokenize_ipa_merged(const char *utf8_in, mk_string_list **out);
mk_status mk_split_tone(const char *segment, char **base_out, char **tone_out);
```

`mk_feature_distance` counts the edges between two features along the
geometry tree, and is defined only for the 110 features the tree contains.
Many features that a system returns are reached by the scorer in another way
and have no tree path: `bilabial` and `velar` are mapped to the `Place` node
rather than being leaves under it, and an ordered-scale level such as
`tone-onset-1` is a position on a scale. If either feature is off the tree,
the function returns `MK_ERR_NO_TREE_PATH` and leaves `*out` unwritten.

A status is used rather than a sentinel distance because the real results are
small integers, and a sentinel such as `999` would be indistinguishable from
an ordinary value to a caller that sums or thresholds them. The domain is
checked before identity: a feature the tree does not contain, including a
misspelt one, returns `MK_ERR_NO_TREE_PATH` even when compared with itself.

The result is a tree measurement, not a phonological distance. Segments are
compared with `mk_system_segment_distance`, which also reads node groups and
ordered scales and is defined for every feature a system returns.

`mk_sound_distance` scores two caller-supplied feature sets against the
compiled geometry, without a system. Both views are borrowed for the duration
of the call: the array and the strings belong to the caller. A label that the
geometry knows neither as a scored nor as a metadata feature returns
`MK_ERR_UNKNOWN_FEATURE` rather than being skipped, since a skipped label
(`foo`, or a misspelling) would score exactly like an absent one. Labels are
privative: a negative value is expressed by the opposite label (`voiceless`),
never by a sign (`-voice`). The options are those of a segment comparison.

```c
mk_feature_view a;
mk_feature_view b;

a.features = features_a;
a.count = feature_a_count;
b.features = features_b;
b.count = feature_b_count;
mk_sound_distance(a, b, NULL, &distance);
```

There are two tokenization policies, and the choice affects the results.
`mk_tokenize_ipa` is orthographic: a token starts at each new base code point
unless a tie bar joins it to the previous one, and a stress mark (`ˈ`, `ˌ`)
ends a token and is dropped. It is stable and language-neutral, but it does not agree with what a system accepts: it splits
`tʃa` into `t`, `ʃ`, `a`, although the categorical systems recognize untied
`tʃ` as one segment. `mk_system_tokenize_ipa` instead takes the longest match
against the selected system, giving `[tʃ, a]` and `[kp, a]`.

A space in the input is a boundary that no merge crosses, so a caller's
segmentation (`t s a`, a CLDF `Segments` column) is kept. Only the last token
of a merged run may carry marks: `tʰs` is an aspirated stop and a fricative,
not the affricate `tsʰ`. A modifier letter that can precede a consonant (`ⁿ`,
`ʰ`, `ʲ`, `ʷ`, `ˀ`) and ends a vowel token moves to the following consonant
when the system reads both results, so `aⁿda` gives `[a, ⁿd, a]` rather than a
vowel with nasal release.

Longest match is a policy, not an analysis: `kp` may be /k.p/ in a language
without labial-velars, and `mb`, `nd`, `ŋg` are always read as prenasalized
stops; write a space (`m b`) where they are sequences. Results depend on the selected system and its
inventory version, and both should be recorded with any stored tokenization.
Input the system does not recognize is passed through as its orthographic
token rather than dropped, so the function is total over its input.

`mk_merge_tone_digits` attaches each token consisting only of Chao tone
characters to the nearest preceding syllabic segment (one containing a vowel
letter or U+0329) within the same `+`-delimited word, so that `tʰ`, `o`, `ŋ`,
`⁵⁵` becomes `tʰ`, `o⁵⁵`, `ŋ`. A tone token with no such segment before it is
kept as a token of its own, joined with any unattached tone token immediately
before it, so `ŋ`, `²`, `¹` becomes `ŋ`, `²¹`; in a categorical system such a
token resolves as a tone (`tonal-autosegment`) and is compared with a segment
as cross-tier. A token consisting only of `⁰`, the neutral tone, is kept as a
token of its own and never attached, since it is not bound to a nucleus; a
pitch tone after it does not join it.
`mk_tokenize_ipa_merged` is `mk_tokenize_ipa` followed by this merge.

`mk_split_tone` is the inverse of the merge: `"a¹³"` becomes `("a", "¹³")`. It
serves consumers that model tone as a separate dimension, since the merged
form joins the nucleus and its tone in one string. The tone is one run of
Chao characters at the end of the segment, where the merge puts it, or at its
start, where the resolver also reads it: `"˥˩a"` becomes `("a", "˥˩")`.
`*tone_out` is `NULL` for an untoned segment, which is not an error. A token
that consists only of tone characters, and the empty string, return
`MK_ERR_UNKNOWN_GRAPHEME`, since there is no base to split off; Chao
characters inside the segment or at both ends (`"a˥b"`, the second vowel's
tone in `"a˥a"`, `"˥a˩"`) are not one tone of the whole segment and return
`MK_ERR_PARSE`. Both outputs are owned by the caller and freed with
`mk_string_free`, and neither is set on an error.

The split is orthographic, like `mk_tokenize_ipa`: it finds the run without
reading it. `"a¹²³⁴"` splits into `("a", "¹²³⁴")` and
returns `MK_OK`, although a run of four levels is not a valid contour and
`mk_system_is_segment` reports `false` for that token. Its errors concern
shape (no base, or no single run at an edge), never the content of the run.
Callers that need the content checked use `mk_system_is_segment` or
`mk_system_grapheme_features`, which return `MK_ERR_PARSE` for that token.

`mk_normalize_grapheme` returns merkmal's NFC form of a grapheme together with
its IPA rewrites, which every lookup also applies. Among them, two follow the
transcription conventions of CLDF datasets: a slash pair `x/y` (source
spelling and its standard form) is read as `y`, and a leading stress mark is
removed, so `b/p` and `ˈpa` look up as `p` and `pa`. Others follow CLTS 2.3.1:
the macron below (U+0331) is read as retraction (U+0320), the tie bar below
(U+035C) is dropped, and the affricates CLTS writes with a superscript release
letter (`tˢ`, `dᶻ`, `pᶠ`, `bᵛ`, `kˣ`, `qᵡ`) are read as `ts`, `dz`, `pf`, `bv`,
`kx` and `qχ`; after any other consonant `ˢ` is a sibilant release. An
apostrophe before the first letter marks glottalization and is read as `ˀ`
(`’w` as `ˀw`); after a letter it marks ejection. `mk_unicode_normalize` applies plain Unicode canonical
normalization (NFC or NFD, UAX #15) without IPA rewrites, and passes malformed
bytes through unchanged. The tokenizers work in NFD. All of these use compiled
Unicode tables and normalize identically in every build; see
[installation.md](installation.md#unicode-normalization).

### Chao digits are pitch, not tone-category numbers

Tone is recognized in two notations: the **superscript** Chao digits (`⁰`–`⁵`)
used in Sinological transcription, and the IPA tone letters U+02E5–U+02E9
(`˥˦˧˨˩`), which are the primary IPA notation. The tone letters run from high
to low: `˥` is level 5. There is no tone letter for level 0. No other digits
are read as tone.

A Chao digit is a pitch level, and a sequence of digits is a contour: `a⁵⁵` is
high level, `a³¹` mid falling. The feature system expands them into
`tone-onset-*`, `tone-mid-*` and `tone-offset-*` features.

ASCII digits in transcriptions usually denote something else: a tone
*category* in a romanization. Jyutping `ji6`, Vietnamese `mot6`, Yoruba `ori3`
and Pinyin `i1` number contrastive tone categories, and these numbers encode no
pitch: Jyutping tone 6 is not Chao level 6, which does not exist. Reading them
as Chao digits would assert pitch features that the notation does not assert,
so ASCII digits are not recognized and a token containing them is an unknown
grapheme; the tokenizers leave them as written (`ji6` is `j`, `i`, `6`). A
corpus that uses category numbers should carry tone in a separate column and
leave its interpretation to the consumer. A corpus that writes Chao levels in
ASCII (`ma55` for `ma⁵⁵`) can convert them with `mk_ascii_chao_digits`, which
rewrites `0`–`5` as superscripts and nothing else, before tokenizing.

`⁰` denotes Chao's neutral tone, a syllable without tone in a language that
otherwise has tone. It is not a pitch level: as a tone token of its own it
carries `tone-present` and `tone-neutral` and none of the ordered levels. It is
not combined with pitch levels in one run (`MK_ERR_PARSE`), and it is not
accepted bound to a nucleus (`a⁰` is `MK_ERR_UNKNOWN_GRAPHEME`).

#### Level-to-feature mapping

Every tone-bearing form carries `tone-present`, which distinguishes a mid level
tone from the absence of tone. Each of the three positions then carries one
ordered level, from `tone-onset-1` to `tone-offset-5`:

| notation | onset | mid | offset |
| --- | --- | --- | --- |
| `a⁵` / `a˥` | 5 | 5 | 5 |
| `a⁵¹` / `a˥˩` | 5 | 3 | 1 |
| `a¹²` | 1 | 1.5 | 2 |
| `a⁵³¹` | 5 | 3 | 1 |

One digit sets all three positions. Two digits name the endpoints and the mid
position takes the exact midpoint on the nine-point half-step `tone_mid_level`
scale (`1`, `1.5`, …, `5`), so `a¹`, `a¹¹` and `a¹¹¹` are the same segment while
`a¹²` (`1.5`) stays distinct from both `a¹¹²` (`1`) and `a¹²²` (`2`). Three
digits set the positions directly. Combining contour marks (`◌᷄`, `◌᷅`, `◌᷆`,
`◌᷇`, `◌᷈`, `◌᷉`) map onto the same three-slot scale.

Because the levels form an ordered scale rather than independent features, the
cost of a difference grows with the difference in pitch:
`d(a¹¹, a²²) < d(a¹¹, a³³) < d(a¹¹, a⁵⁵)`.

**A run of four or more levels is rejected as a whole.** No resampling policy
is defined, and reading the run in parts would assign contradictory levels to
one position. `mk_tokenize_ipa` keeps the run in a single token and the
recognizer rejects that token, so tokenization, `mk_system_is_segment` and
feature lookup share one tone grammar. `mk_system_is_segment` reports `false`;
`mk_system_grapheme_features` returns `MK_ERR_PARSE`, so that malformed tone
can be told apart from an unknown grapheme.

#### Systems without tone support

The valued systems (`pbase-*`, `phoible`) define no dimension that a tone mark
on a segment can set, so a tone-bearing segment would score as if it carried
no tone, and `a¹¹` would compare equal to `a⁵⁵`. These systems therefore return
`MK_ERR_UNSUPPORTED_MODEL` for a tone-bearing segment and for a bare tone token
that their table does not list, rather than a zero that would read as tonal
identity.

## Containers and string memory

```c
mk_status mk_string_list_new(const char *const *items, size_t count, mk_string_list **out);
size_t mk_string_list_size(const mk_string_list *list);
const char *mk_string_list_get(const mk_string_list *list, size_t index);
void mk_string_list_free(mk_string_list *list);
void mk_string_free(char *s);
mk_status mk_sha256_hex(const char *data, size_t length, char **digest_out);
```

`mk_string_list_new` copies caller-provided UTF-8 strings into an owned list.
It serves functions such as `mk_merge_tone_digits` when the segments do not
come from `mk_tokenize_ipa`. `mk_sha256_hex` computes the lowercase 64-character
hexadecimal SHA-256 digest of `length` bytes at `data` (used by bindings to
hash operation fingerprints). `mk_string_free` releases individual `char *`
buffers allocated by the library (`mk_normalize_grapheme`,
`mk_unicode_normalize`, `mk_ascii_chao_digits`, `mk_split_tone`,
`mk_system_semantic_fingerprint`, `mk_sha256_hex`, `mk_registry_add_model_text`,
`mk_bundle_to_text`, `mk_bundle_get`).

## References

- Rubehn, Arne, Jessica Nieder, Robert Forkel and Johann-Mattis List. 2024.
  Generating feature vectors from phonetic transcriptions in cross-linguistic
  data formats. In *Proceedings of the Society for Computation in Linguistics
  2024*, 205–216. Irvine, CA: Association for Computational Linguistics.
