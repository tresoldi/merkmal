# Changelog

Changes that a user of the library can notice, by release. **Breaking** marks a
change to the interface or to the numbers a caller receives; results computed
before it must be recomputed. The behavior version, part of every semantic
fingerprint, changes whenever results do. The reasons for each change are in
the commit history and in [docs/](docs/README.md).

## 1.0.0 (2026-12-19)

The first stable release. From 1.0 the C API and ABI, and the Python and R
interfaces, change incompatibly only in a new major version, and a release
that changes any result says so with a new behavior version
([docs/development/release-policy.md](docs/development/release-policy.md),
Stability). Getting there, the C API is consolidated (one comparison entry
point, sized structs, resolved segments and distance matrices), the feature
queries moved into the C core, and the Python and R interfaces share one
vocabulary and one set of names, checked against one record of results
(`tests/golden/bindings.tsv`). Every change of interface is listed below with
its replacement.

Behavior version 10. What changes in results: the bounds and compatibility of
abstract segments (a privative column is `+` or `0`, so every bound lies in
`[0, 1]`; an open duration cell keeps its marked levels), and the groups of
`minimal_matrix` (pairwise indistinguishable segments). No dissimilarity
between graphemes, coverage or feature set changes: plain distances are those
of 0.22 and 0.23.

### Results and feature queries

- **Breaking** (all bindings): a privative column of a categorical system
  (`descriptive`, `distinctive`, runtime categorical models), a label with no
  opposite such as `nasal` or `spread_glottis`, now has the values `+` and `0`
  only. `-` there is a parse error (`MK_ERR_PARSE`; `ParseError` in Python,
  with a message naming the column), `?` and `*` both mean `+|0`, and the
  column's values (`mk_bundle_column_values`, `AbstractSegment.columns`,
  `column_values()` in R, the WebAssembly adapter) list only `+`. No segment
  has `-` there, and the scorer charged `+` against `-` twice the largest
  difference, so a bound or a point score could exceed 1: an all-open bundle
  against itself had maximum 2.0, and against `p` 1.125. Every score and
  bound now lies in `[0, 1]`.
- **Breaking**, fixed: on a scale with a default level (`duration`), a cell
  that may be unmarked (`*`, `long|0`) lost its marked levels in the
  compatibility test, so it was incompatible with every long segment.
  `AbstractSegment("").compatible("sː")` and
  `AbstractSegment("duration=long|0").compatible("tː")` are now true,
  `AbstractSegment.covering(["tː", "t"])` admits `tː`, and `matching({})`
  returns every segment of the table but placeholders and tones (784 rows of
  `descriptive`, not 636).
- **Breaking**, fixed (Python, R, browser demo): `minimal_matrix` reported as
  one indistinguishable group segments its own table tells apart. With an
  unknown cell, "differs in no column" is not transitive, so groups are now
  the maximal sets of pairwise indistinguishable segments (maximal cliques),
  in input order: for PHOIBLE's `N`, `ɹ̪̹̩`, `R` (`anterior` `0`, `?`, `+`) they
  are `(N, ɹ̪̹̩)` and `(ɹ̪̹̩, R)`, not one group of three.

- Added (C): the feature queries are functions of the library, so Python, R
  and the browser demo call one implementation:
  `mk_system_matching` (the inventory graphemes agreeing with a query, `exact`
  for columns left out as `0`), `mk_bundle_covering` (the covering bundle of
  a list of graphemes), `mk_system_shared_features` (its single-valued cells,
  as `column=value`) and `mk_minimal_matrix_new` with its accessors
  (`mk_minimal_matrix_segment`, `_column`, `_cell`, `_method`, `_group`, ...;
  exact up to `MK_MINIMAL_MATRIX_EXACT_LIMIT` = 40 segments, greedy beyond or
  past `MK_MINIMAL_MATRIX_NODE_BUDGET` search nodes). Their results equal the
  former Python implementation on 22,050 randomized cases over every built-in
  system; `tests/golden/queries.tsv` records 282 of them, replayed by the
  Python, R and WebAssembly suites (`tools/record_queries.py`).
- Changed (Python, R): `matching`, `shared_features`, `minimal_matrix`,
  `AbstractSegment.covering` and R's `abstract_segment_covering()` are thin
  calls to those functions, with the same signatures and results.
  `merkmal.queries.MINIMAL_MATRIX_EXACT_LIMIT` and `MINIMAL_MATRIX_NODE_BUDGET`
  are now the C library's constants (setting them has no effect).
- **Breaking** (C): `mk_bundle_compatible_graphemes(bundle, utf8_anchors,
  anchor_count, out)` replaces the `node_weights` argument with anchor
  segments. Compatible graphemes are ranked by their mean plain distance to
  the anchors, ties in inventory order, and come in inventory order with no
  anchor; bounds are no longer computed for every row. The former order,
  "nearest first", ranked by a point distance that is 0 for every compatible
  row, so it was the byte order of the graphemes. The anchor is an argument
  rather than part of the bundle, so a bundle's identity stays its cells.
- **Breaking** (Python, R): `compatible_graphemes` takes `anchor=` (a grapheme,
  or a list for the mean distance) instead of `node_weights=`. A bundle
  remembers its anchor: `from_grapheme` (R `abstract_segment_from_grapheme()`)
  anchors on the grapheme and `with_cells` keeps it, so an edited segment
  lists its nearest relatives first; `covering` anchors on its members; a
  bundle from text has none. `matching` returns the system's table order
  instead of byte order. The anchor is not part of equality.
- Changed (browser demo): the Queries & Edits tab calls the C queries
  (`merkmal_matching`, `merkmal_shared_features`, `merkmal_minimal_matrix`,
  `merkmal_bundle_covering`; `merkmal_bundle_matching` takes anchors instead
  of a weight preset). Its minimal matrix was always greedy and is now exact up
  to 40 segments, and its shared features no longer count a column where every
  segment has `0` or `?`, as in Python and R.

### C API consolidated before 1.0

No result changes: every distance, coverage, bound and fingerprint is the same
(the full inventory matrices of `descriptive`, `distinctive` and `phoible` are
bit for bit those of the former per-pair calls). The behavior version stays 10.

- **Breaking** (C): one comparison entry point. Removed, with their
  replacements:

  | removed | replacement |
  | --- | --- |
  | `mk_system_segment_distance(system, a, b, out)` | `mk_system_segment_distance(system, a, b, options, out)` (`options` may be `NULL`) |
  | `mk_system_segment_distance_with_weights(system, a, b, node_weights, out)` | `mk_system_segment_distance` with `options.node_weights` |
  | `mk_system_segment_distance_ex(system, a, b, node_weights, out, coverage, why)` | `mk_system_segment_compare`, fields `distance`, `coverage`, `why` |
  | `mk_comparison_detail` | `mk_segment_comparison` (same fields, after `struct_size`) |
  | `mk_bundle_compare(a, b, node_weights, out)` | `mk_bundle_compare(a, b, options, out)`; only `options.node_weights` applies, another policy is `MK_ERR_INVALID_ARGUMENT` |
  | `mk_sound_distance(a, b, node_weights, out)` | `mk_sound_distance(a, b, options, out)` |

- **Breaking** (C): one model-loading function.
  `mk_registry_add_model_text(registry, text, length, name_out,
  diagnostic_out)` takes the text's length (`strlen` for a C string) and two
  optional outputs; it replaces the former `mk_registry_add_model_text(registry,
  text)`, `mk_registry_add_model_text_ex`, `mk_registry_add_model_text_n` and
  `mk_registry_add_model_text_named`.
- **Breaking** (C): one vocabulary for the missing-value policies. The enum
  `mk_cell_policy` and its values `MK_CELL_DEFAULT`, `MK_CELL_SKIP`,
  `MK_CELL_HALF`, `MK_CELL_FULL` are removed, with `mk_cell_policy_string` and
  `mk_cell_policy_from_string`: `mk_score_options.unknown` and `.inapplicable`
  take an `mk_missing_policy` (`MK_MISSING_DEFAULT`, `MK_MISSING_JOINT`,
  `MK_MISSING_HALF`, `MK_MISSING_FULL`), as `.missing` does.
  `MK_MISSING_SYSTEM` is renamed `MK_MISSING_DEFAULT`, whose label is now
  `"default"`; `mk_missing_policy_from_string` also accepts `"system"` and
  `"skip"`, the spellings of the Python and R arguments, which are unchanged
  (`missing="system"`, `unknown="skip"`).
- **Breaking** (C): every struct the caller allocates and the library reads or
  fills begins with `size_t struct_size` and is prepared by an `_init`
  function defined in the header: `mk_score_options_init`,
  `mk_segment_comparison_init`, `mk_bundle_comparison_init`,
  `mk_candidate_comparison_init`, `mk_diagnosis_init`, `mk_reading_init`,
  `mk_natural_class_similarity_init`. A struct whose `struct_size` is zero or
  too small (one zeroed with `memset`, as before) returns
  `MK_ERR_INVALID_ARGUMENT`. Fields are only ever appended, so these structs
  can grow after 1.0 without breaking a compiled caller
  (`docs/guide/c-api.md`, Structs the caller allocates). `mk_reading_clear`
  keeps `struct_size`.
- **Breaking** (C): the tokenizers are renamed, freeing the `mk_segment_`
  prefix for the new handle: `mk_segment_ipa` is `mk_tokenize_ipa`,
  `mk_segment_ipa_merged` is `mk_tokenize_ipa_merged`, and
  `mk_system_segment_ipa` is `mk_system_tokenize_ipa`. Python's
  `segment_ipa`, `segment_ipa_merged` and `system_segment_ipa` and the R
  functions keep their names.
- Added (C): resolved segments. `mk_segment_new(system, grapheme, &segment)`
  normalizes, looks up or synthesizes a grapheme once, and
  `mk_segment_compare` and `mk_segment_distance` score two of them exactly as
  the string functions score their graphemes, without resolving them again;
  `mk_segment_free`, `mk_segment_system`, `mk_segment_grapheme`,
  `mk_segment_normalized` and `mk_segment_features` complete it. 1,000
  comparisons of `p` and `b` take 9 ms instead of 13 ms.
- Added (C): distance matrices. `mk_segment_distance_matrix(rows, row_count,
  columns, column_count, options, distances, coverage)` scores every row
  against every column into a row-major array (with `columns == NULL`, the
  rows against themselves, each unordered pair scored once), and
  `mk_system_distance_matrix(system, graphemes, count, options, distances,
  coverage, failed_index)` resolves the graphemes and builds the square
  matrix. A pair the system refuses to score (two different tones of a valued
  system) is NaN. The 790-segment inventory of `descriptive` takes 4.6 s
  instead of 16 s.
- Added (Python): `merkmal.distance_matrix(segments, other=None, *, system,
  node_weights, missing, unknown, inapplicable)` and
  `Registry.distance_matrix`, returning a list of rows; the scoring runs
  without the GIL, as do `compare` and `CandidateSet.compare`.
- Changed (R, browser demo): `distance_matrix()` and the Matrix tab call the C
  matrix instead of scoring every pair, with the same results.
- Changed (all bindings): a candidate set resolves each candidate once, and a
  set compared with an identical set is scored as a symmetric matrix:
  `CandidateSet(inventory).compare(inventory)` over `descriptive` takes 6.4 s
  instead of 28 s. Anchored `compatible_graphemes` resolves each anchor once.

### Python and R APIs aligned before 1.0

No result changes: every distance, coverage, bound, query and the
fingerprint of every configuration the former interface could express are the
same. The behavior version stays 10.

- **Breaking** (C): `mk_bundle_from_text(system, text, out, diagnostic_out)`
  and `mk_system_matching(system, query, exact, out, diagnostic_out)` take an
  optional diagnostic, an owned message naming what failed (`unknown column
  'voiced'`, `column 'voice' given twice`, `cell voice='x' does not parse`, and
  for `-` on a privative column why); free it with `mk_string_free`. Bundle and
  query text ignore blanks around names, cells, `=` and `;` and empty items
  (`" vocoid = - "` is `vocoid=-`), and a column given twice is
  `MK_ERR_PARSE`; it used to keep the last value.
- **Breaking** (C): the comparability field of `mk_segment_comparison` and
  `mk_bundle_comparison` is `comparability`, not `why` (same type and place).
- **Breaking** (Python): one result vocabulary, keyword-only options and typed
  results. Every public function is a Python function with a docstring and a
  signature; the options `system`, `node_weights`, `missing`, `unknown`,
  `inapplicable` (and `exact`, `tokenization`, `anchor`) are keyword-only in
  module functions and `Registry` methods, and no public function takes the
  native registry handle.

  | Python, before | Python, 1.0 |
  | --- | --- |
  | `Comparison(score, coverage, comparability)` | `Comparison(distance, coverage, comparability)` |
  | `BundleComparison(..., why)` | `BundleComparison(..., comparability)` |
  | `compatibility_dissimilarity(a, b, ...)`, `Registry.compatibility_dissimilarity` | `distance_with_coverage(a, b, ...)` |
  | `distance_with_coverage(a, b, system=, node_weights=)` | also `missing=`, `unknown=`, `inapplicable=`, as `compare` |
  | `diagnose(g)` -> `dict` | `Diagnosis(status, ok, valid_prefix, offset, offending)` |
  | `reading(g)` -> `dict` (`kinds`, `steps` lists) | `Reading(status, ok, path, read_as, kinds, steps)` (tuples) |
  | `distance(a, b, "phoible")`, `inventory("phoible")`, ... (positional options) | `distance(a, b, system="phoible")`, `inventory(system="phoible")` |
  | `_native.weight_preset_valid(name)` | `weight_presets()`, the names `node_weights` accepts |
  | `AbstractSegment.text`, `.system` assignable | read-only; the segment is immutable, hashable and picklable; `anchor` is a read-only property |
  | `Registry.add_model_text(...)` -> `None` | returns the registered name |
  | `operation_fingerprint(system=, geometry=, node_weights=, tokenization_policy=, tone_policy=, comparison_policy=, missingness_policy=, **options)` | `operation_fingerprint(*, system=, node_weights=, missing=, unknown=, inapplicable=, tokenization=, **options)` |
  | `load_geometry`, `geometry_distance`, `Geometry`, `GeometryError`, `merkmal.geometry` | removed |

  `operation_fingerprint` validates what it records: `node_weights` is a
  preset of `weight_presets()`, `missing` one of `MISSING_POLICIES`, `unknown`
  and `inapplicable` of `CELL_POLICIES`, and `tokenization` one of
  `TOKENIZATIONS` (`"orthographic"`, `"orthographic-merged"`, `"system"`: the
  segmenter that cut the input); anything else raises `ValueError`. Further
  keyword options are the caller's own (a gap cost) and are recorded verbatim,
  not validated. The payload keeps schema v1: a configuration that sets none
  of the options has the digest it had (`bench/system_fingerprints.tsv` is
  unchanged), and `tokenization="system"` records what `tokenization_policy=
  "system"` did. The pure-Python geometry scorer is removed because it
  re-implemented only the leaf scorer and silently disagreed with the library
  for clusters, tones, placeholders and valued systems, and needed a geometry
  file the wheel does not ship; `fixed_space_distance` stays (it reads the
  library's feature vectors).
- **Breaking** (R): the Python names win wherever the two bindings differed;
  the old names are removed. A Python class's constructors and methods are
  functions taking the object first, and `compare()` is an S3 generic that
  dispatches on graphemes, abstract segments and candidate sets.

  | R, before | R, 1.0 | Python |
  | --- | --- | --- |
  | `system_inventory()` | `inventory()` | `inventory()` |
  | `feature_vectors(x)` | `feature_vector(x)` (still vectorized: a matrix) | `feature_vector(g)` |
  | `mk_registry()` | `registry()` | `Registry()` |
  | `add_model(registry, text)` | `add_model_text(registry, text)` | `Registry.add_model_text(text)` |
  | `compare_abstract(a, b, node_weights)` | `compare(a, b, node_weights = )`; `b` may be a grapheme | `AbstractSegment.compare(other)` |
  | `is_compatible(segment, x)` | `compatible(segment, x)` | `AbstractSegment.compatible(g)` |
  | `segment_columns(segment)`, `column_values(segment, column)` | `abstract_segment_columns(system, registry)`, a named list of each column's values | `AbstractSegment.columns()` |
  | `compare_candidates(x, other, other_is_set = )` | `compare(candidate_set(x), other)`, `other` a grapheme or a `candidate_set()` | `CandidateSet(x).compare(other)` |
  | `compare_candidates(...)$candidates` | `candidate_set(x)$candidates` | `CandidateSet.candidates` |
  | `operation_fingerprint(system, node_weights, tokenization_policy, tone_policy, comparison_policy, missingness_policy, ..., registry)` | `operation_fingerprint(system, node_weights, missing, unknown, inapplicable, tokenization, ..., registry)` | `operation_fingerprint(...)` |

  Unchanged, and the same in both: `distance`, `distance_with_coverage`,
  `compare` (graphemes), `distance_matrix`, `fixed_space_distance`,
  `get_features`, `is_segment`, `diagnose`, `reading`, `vector_labels`,
  `feature_distance`, `sound_distance`, `normalize`, `ascii_chao_digits`,
  `segment_ipa`, `segment_ipa_merged`, `system_segment_ipa`,
  `merge_tone_digits`, `split_tone`, `list_systems`, `weight_presets`,
  `system_fingerprint`, `matching`, `shared_features`, `minimal_matrix`,
  `natural_classes` (`NaturalClasses`), `abstract_segment`
  (`AbstractSegment`), `abstract_segment_from_grapheme`
  (`AbstractSegment.from_grapheme`), `abstract_segment_covering`
  (`AbstractSegment.covering`), `cells`, `with_cells`,
  `compatible_graphemes`. R-only, with no Python counterpart: `system_kind`,
  `unicode_normalize`, `build_info` (Python has the constants).
- Changed (all bindings): errors name what failed. A grapheme is named with
  its argument (`distance: unknown grapheme 'xx%' (second argument)`, R
  warnings `'xx%' in `b` (unknown grapheme)`, `graphemes[2]` for a list), an
  unknown system with the valid systems, an unknown weight preset with the
  valid presets, and bundle and query text by the C diagnostic. Python, R and
  the browser demo use the same words (`tests/wasm/errors_test.cjs`).

### Parity and small fixes before 1.0

- Fixed (R): `fixed_space_distance()` averaged over the cluster columns for
  two segments, as it compared a named vector element with `identical()`, so
  it never dropped them: `fixed_space_distance("p", "b")` was 0.0071 and is
  now 1/35 = 0.0286, the Python value.

- **Breaking** (all bindings), fixed: `mk_split_tone` (`split_tone` in
  Python and R) cut at the first Chao digit, so `split_tone("a˥b")` gave
  `("a", "˥b")`, and refused `˥a`, which the resolver reads as `a˥`. The tone
  is now one run of Chao digits at the end of the segment (where
  `merge_tone_digits` puts it) or at its start: `"˥˩a"` gives `("a", "˥˩")`.
  Digits inside the segment or at both ends (`"a˥b"`, `"a˥a"`, `"˥a˩"`) are
  `MK_ERR_PARSE` (`ParseError` in Python, `NA` with a warning in R), and the
  empty string is `MK_ERR_UNKNOWN_GRAPHEME`, as documented (it returned an
  empty base).

- Changed (all bindings): runtime model text may start with a UTF-8 byte
  order mark, which is skipped (`mk_registry_add_model_text`); a file saved
  with one by an editor and read as UTF-8 was refused on its first line.
- Added (Python): `merkmal --version` prints the package and C library
  versions, the data profile and the Unicode version.

- Docs: the method note on abstract segments no longer says they are missing
  from the WebAssembly adapter (the Queries & Edits and Uncertain tabs use
  them); the WebAssembly guide lists every export and tab; the PHOIBLE
  provenance (and so `NOTICE`) names `mk_system_segment_compare` instead of
  the removed `mk_system_segment_distance_ex`.

- Removed: `data/typologies/derive_direction_costs.py`, the quarantined
  script behind `corecog-derived.json`, which imported the removed
  `merkmal.geometry` and could not run; it stays in the history
  (`data/typologies/README.md`).

- Added: `tests/golden/bindings.tsv`, the results of every public function
  Python and R share (distances, comparisons of graphemes, abstract segments
  and candidate sets, vectors, readings, diagnoses, tokenizers, tone
  functions, natural classes, fingerprints, matrices, listings) for 2,573
  inputs in every built-in system and two runtime models, recorded from
  Python by `tools/record_bindings.py` and replayed by the Python and R
  suites to 1e-12.
- Changed (R): `feature_distance()` warns when it returns `NA` (a label with
  no path in the geometry tree), as the other functions do; Python raises.

- Docs: the READMEs, the Python package description, the R `DESCRIPTION`
  and `LICENSE` and the installation guide say plainly that the default build
  embeds CC BY 4.0 (CLTS), CC BY-SA 3.0 (PHOIBLE) and CC BY-NC-SA 4.0
  (P-base) data, so the default install is restricted to non-commercial use
  and redistribution of the P-base data, and how to build the CC BY-only
  variant (`MERKMAL_DATA_PROFILE=cc-by`; not available for R).

## 0.23.0 (2026-12-19)

Behavior version 9, unchanged: no distance or fingerprint changes.

- **Breaking**: removed the deprecated `@geometry clements-hume` runtime-model
  alias; use `@geometry merkmal-default`.
- **Breaking** (Python): removed `merkmal.HAVE_UTF8PROC` (Unicode normalization
  is always compiled in; key caches on `merkmal.UNICODE_VERSION` and
  `system_fingerprint()`).
- **Breaking** (Python): removed the deprecated `weights=` keyword alias on
  `AbstractSegment.compare` and `AbstractSegment.compatible_graphemes`; use
  `node_weights=`.
- Fixed (Python): `CandidateSet.compare` now rejects comparing two candidate
  sets from different `Registry` instances, matching `AbstractSegment.compare`.
- Added (R): `matching()`, `shared_features()`, `minimal_matrix()`,
  `abstract_segment_covering()`, `fixed_space_distance()`, and
  `weight_presets()`, matching the Python functions; a getting-started
  vignette.
- Added (Python): type stubs for the C extension (`_native.pyi`) and fuller
  docstrings.
- Added (C): Doxygen reference for the public API (`Doxyfile`) and an updated
  C API guide with examples.
- Changed (browser demo): the workbench now covers feature queries, feature
  edits, bundles, candidate sets, natural classes, and fingerprints.

## 0.22.1 (2026-12-09)

Behavior version 9, unchanged: no distance or fingerprint changes.

- Fixed: the system tokenizer (`mk_system_segment_ipa`; `system_segment_ipa`
  in Python and R) moved a length mark from a long vowel to the following
  consonant when the long vowel was not a row of the table, so that `taːk`
  gave `t`, `a`, `ːk`. Only prefix marks (prenasalization, pre-aspiration and
  the like) now move to the next consonant, as documented; `taːk` gives `t`,
  `aː`, `k`, and `aⁿda` still gives `a`, `ⁿd`, `a`.

## 0.22.0 (2026-12-09)

Behavior version 9: coverage and abstract-segment bounds change (below); no
distance changes.

- **Breaking** for code that reads coverage from a categorical system
  (`descriptive`, `distinctive`). Coverage now means the same in every system:
  the share of the system's declared dimensions that the score compared
  (`dimensions_compared / dimensions_declared`). A categorical pair reported 1.0
  whenever it reached a scored dimension; `p` against `b` in `descriptive` now
  reports 7/65. Valued systems under the default policy are unchanged; under
  `half` or `full`, their coverage now counts the one-sided dimensions those
  policies compare. Abstract-segment coverage follows the same definition. No
  distance changes.
- **Breaking** for abstract-segment bounds. `minimum` and `maximum` range only
  over completions that compare at least one dimension, as documented; a
  completion that compared nothing counted as a distance of 0. Where no
  completion compares anything, both bounds are 0 and the comparison reports
  `no-shared-dimension`. Categorical bounds are unchanged, since the major class
  is always compared.
- `unknown` and `inapplicable` refine the missing-value policy by why a value
  is absent (`mk_score_options`; `unknown=` and `inapplicable=` in Python
  `compare`, `distance`, `Registry` and `CandidateSet.compare`; the same
  arguments in R). Each is `skip`, `half` or `full`, and by default follows
  `missing`, so no score changes. Unknown is a valued system's `?` or `.`;
  inapplicable its `0`, and a dimension one segment leaves unset in a
  categorical system. The full table of cell states is in
  [docs/guide/c-api.md](docs/guide/c-api.md), "Comparison detail and missing
  values".
- Feature queries (Python): `merkmal.matching(query, exact=False)` lists the
  segments that match a set of feature values, `merkmal.shared_features(graphemes)`
  the values a set of segments share, and `merkmal.minimal_matrix(graphemes)` a
  smallest set of columns on which every pair of the segments differs (exact up
  to 40 segments, first in column order among ties; greedy beyond, and the
  result says which). [docs/guide/feature-queries.md](docs/guide/feature-queries.md)
  shows them and the abstract-segment queries behind the first two.

## 0.21.0 (2026-12-07)

Behavior version 8, unchanged: no distance or fingerprint changes.

- **Breaking** for code that tests the kinds of `mk_system_reading` /
  `merkmal.reading()` / `reading()` (R). The kinds now follow one
  classification: `:` for length and Chao tone digits are `alias` (`:` was
  `encoding`; digits were not reported); several marks read as a set, two
  letters read as one complex segment (`ts`, `nd`, an untied affricate with
  marks), a tie bar removed to match a row (was `alias`), and a doubled letter
  read as a long segment are `policy` (the first, second and fourth were not
  reported); a dropped stress mark and the form after the last `/` are
  `projection` (were `policy`).

## 0.20.0 (2026-12-04)

Behavior version 8, unchanged: no distance or fingerprint changes.

- Natural classes of an inventory: `mk_natural_classes_new` and friends (C),
  `merkmal.NaturalClasses` (Python) and `natural_classes()` (R) find the
  classes that conjunctions of feature values pick out in a given inventory,
  and the similarity of Frisch, Pierrehumbert and Broe (2004) between its
  segments. Unlike distances, this similarity depends on the inventory.
  Ordered scales contribute threshold values, so classes keep their order. See
  docs/guide/c-api.md, "Natural classes".

## 0.19.0 (2026-12-03)

Behavior version 8. Default distances are unchanged except in the last bit
of a floating-point sum: the geometry-leaf scorer (`descriptive`) no longer
adds and then subtracts the weight of a dimension neither segment specifies, so
some distances move by one unit in the last place (0.9000000000000001 becomes
0.9). Comparisons that test exact ties can change; `bench/cross_theory.py`
counts 29,053 claims instead of 29,035. Semantic fingerprints change.

- Missing-value policies: `mk_system_segment_compare` (C), `merkmal.compare`
  and `missing=` on `merkmal.distance` (Python), and `compare()` with a
  `missing` argument on the distance functions (R) choose how a dimension with a
  value on one side only is scored: by the system's own rule (the default,
  unchanged), not at all (`joint`), at half or at full weight. Default results
  do not change.
- A comparison reports what its score rests on: the numerator and denominator
  of the ratio, the dimensions the system declares, those specified on either
  side, on both, and those compared, and the joint specification (both over
  either), alongside the existing coverage. See docs/guide/c-api.md,
  "Comparison detail and missing values".
- The compiled geometry is named `merkmal-default` (file
  `data/geometries/merkmal-default.json`): it is inspired by Clements and Hume
  (1995) and does not implement their theory. `clements-hume` is accepted as a
  deprecated alias in `@geometry` and `default_geometry`. The deeper variant is
  `merkmal-deep`. Semantic fingerprints change, since the geometry's identity
  and file are part of them; distances do not.
- `mk_system_reading` (C), `merkmal.reading` (Python) and `reading()` (R)
  report how a grapheme was read: the path (an attested row or a synthesized
  reading), the spelling looked up, and every transformation on the way,
  classified as encoding, alias, policy or projection. See
  docs/guide/c-api.md, "How a grapheme was read".
- A `balanced` weight preset scales each top-level node of the geometry so
  that, fully specified, every node weighs the same, whatever its number of
  dimensions.
- Candidate sets: `mk_candidates_new` and `mk_candidates_compare(_segment)`
  (C), `merkmal.CandidateSet` (Python) and `compare_candidates()` (R) compare a
  finite list of segments a position may stand for, reporting the least,
  greatest and mean distance and the candidates that reach them. The bounds
  are exact for the list. See docs/guide/c-api.md, "Candidate sets".

## 0.18.0 (2026-12-03)

Behavior version 7. A hand check of 300 difficult segment types of the
Lexibank table (the paper's resolution sample) found two wrong readings and
several notations that CLTS reads and merkmal refused.

- **Breaking:** the lateral palatal and velar approximants `ʎ` and `ʟ` are
  consonantal; they were classed `vocoid`, as glides are. `d(ʎ, l)` is now
  below `d(ʎ, j)` in both categorical systems.
- **Breaking:** an apostrophe before the first letter marks glottalization
  (`’w` reads as `ˀw`); it was read as ejection. The P-base systems, whose tables
  cannot express pre-glottalization, therefore refuse four Lexibank types
  they read before (`’h`, `’s`, `’w`, `’ʃ`).
- The categorical systems read, as CLTS 2.3.1 does, the macron below as
  retraction (`a̱` as `a̠`), the tie bar below (`a͜i`, `t͜s`), the affricates
  written with a superscript release letter (`tˢ`, `dᶻ`, `pᶠ`, `bᵛ`, `kˣ`,
  `qᵡ`), and the sibilant release `ˢ` after any other consonant (`pˢ`), a new
  leaf of the Release node (geometry `clements-hume` 4.4.0, which adds one
  column to the categorical feature vectors) and a 58th dimension of
  `distinctive` (model 6.1.0).
- Coverage of the Lexibank segment table: the categorical systems read 96.1%
  of the segment types (95.5% before), `phoible` 78.6% (78.1%).

## 0.17.0 (2026-12-02)

Behavior version 6, as 0.16.0: no feature set, distance or fingerprint changes.

### Added

- C: `mk_default_system`, `mk_comparability_string`, `mk_weight_presets`,
  `mk_weight_preset_valid`, `mk_sha256_hex` and
  `mk_registry_add_model_text_named`, so that the Python, R and WebAssembly
  bindings take these from the library instead of restating them.
- `tests/golden/relations.tsv`, phonological ordering claims (`d(a, b) < d(c,
  d)`) checked by the C, Python and R test suites alike.
- `CONTRIBUTING.md`, issue forms and a pull request template.

### Fixed

- The public header said that `""` and `"None"` select no weight preset; only
  `NULL` does, and the two are refused, as they have been since 0.11.0.

## 0.16.0 (2026-12-02)

Behavior version 6.

- **Breaking:** the default system is `descriptive` (it was `distinctive`), in
  the Python and R packages, the command line and the browser demonstration. A
  call that names no system gets `descriptive`'s numbers (`d(p, b)` 0.1429
  rather than 0.1250). The two systems read the same segments; the choice
  rests on the cognate benchmark, on which nothing was tuned
  ([evaluation](docs/method/evaluation.md#choice-of-the-default-system)).
- The cognate benchmark also compares the scorers on the pairs every one of
  them reads.

## 0.15.0 (2026-12-02)

Behavior version 6.

- **Breaking:** a glide is nearer its vowel. In `distinctive` 6.0.0 and
  `descriptive` 5.0.0 a glide takes the height, backness and rounding of its
  vowel, and a vowel is `voiced` unless its voicing is marked: `d(j, i)` 0.4008
  → 0.2057 and `d(w, u)` 0.4549 → 0.2567 in `distinctive`. Vowel-to-vowel
  distances are about 9% smaller, in the same order.
- `bench/bench_cognates.py`: a benchmark on expert cognate judgments in 56
  Lexibank datasets from 23 families.

## 0.14.0 (2026-12-01)

Behavior version 4.

- **Breaking:** `distinctive` 5.0.0 and `descriptive` 4.0.0 are built from CLTS
  v2.3.1 (they were built from v1.4.1). The rows are the same segments; 70 take
  v2.3.1's spelling, and v1.4.1's spellings still read as the same segments.
  The lateral clicks are alveolar and `ts̪ʰ` a sibilant, as upstream names
  them, and `with-frication` is `with-friction`.
- The categorical systems read every base consonant and vowel of CLTS v2.3.1:
  the lenis diacritic `◌͉` (`weak`), the friction diacritic `◌͓`, the whistled
  sibilants (`s̫`, a new `whistled` leaf), the raised fricatives (`ɹ̠̊˔`) and
  the dotted retroflex letters (`ṛ`, `ɺ̣`). Geometry `clements-hume` 4.2.0.
- The CLTS placeholders `Ø`, `Ø̥`, `Ø̬`, `Øʷ`, `Øʲ`, `Øˠ` read as abstract
  segments whose unnamed place, manner or voicing is open
  ([abstract segments](docs/method/abstract-segments.md#placeholders)).
- **Breaking:** a doubled segment is scored as its long counterpart
  (`d(aa, aː) = 0`).
- **Breaking:** a spelling that begins with a listed row carrying a mark takes
  that row as its base, so the order of the marks after it does not matter
  (`e̞̟ˑ` and `e̞ˑ̟` are one mid vowel).
- The alignment benchmark bootstraps the difference in pooled column accuracy,
  the quantity its table reports.

## 0.13.0 (2026-11-30)

Behavior version 3.

- Runtime models of `@type valued`, with `@feature FEATURE NODE` declarations,
  `FEATURE=STATE` rows, feature vectors, abstract segments, and mark effects
  learned from the model's own rows; in C, Python, R and WebAssembly.
- Command line: `merkmal diagnose`, `merkmal fingerprint`, `--node-weights`
  (`-w`) on `distance` and `fingerprint`, and standard input for `segment`.
- Python: `inventory()`, and the remaining module functions as `Registry`
  methods; `registry=` on `AbstractSegment`.
- **Breaking** (`clements-hume` 4.0.0, `distinctive` 4.0.0, `descriptive`
  3.0.0):
  - partially devoiced and revoiced segments lie between their voiced and
    voiceless counterparts (`0 < d(p, b̥) < d(p, b)`), and `devoiced` with
    `revoiced` on one segment is refused;
  - the mid tone level is a nine-point half-step scale, so two-digit and
    three-digit Chao contours (`¹²`, `¹²²`) no longer coincide;
  - the prenasalizing modifier letters `ᵐ`, `ᵑ`, `ᶮ`, `ᶯ`, `ᶰ` and the combining
    contour tone marks U+1DC4–U+1DC9 are read;
  - synthesized `kp`, `gb`, `ŋm` carry both `bilabial` and `velar`.
- Fixed: the WebAssembly adapter wrote six significant digits; a manifest that
  fails validation no longer leaves a model registered; the Python geometry
  scorer agrees with the C leaf scorer.

## 0.12.0 (2026-11-26)

Behavior version 2.

- An R package, in `r/`, with bindings to the whole public C API. It compiles a
  copy of the C core and needs no system dependency.

## 0.11.0 (2026-11-26)

Behavior version 2.

- **Breaking:** the semantic fingerprint (schema
  `merkmal-system-fingerprint-v2`) includes the behavior version, so a change
  to what the code does with the tables moves the fingerprint of the results
  it changes. Every fingerprint changes.
- **Breaking:** the class and articulator labels (`consonantal`, `obstruent`,
  `continuant`, `labial`, ...) are derived for synthesized segments and runtime
  model rows too, so that segments at different articulators share a place
  dimension (`d(mb, ŋg)` was 0.0). `distinctive` 3.0.0, `descriptive` 2.0.0.
- **Breaking:** a lateral fricative, affricate or click (`ɬ`, `ɮ`, `tɬ`, `ǁ`) is
  an obstruent.
- **Breaking:** two segments that both leave length unmarked are not compared on
  duration, so a pair that shares nothing else is reported as such; every
  categorical distance between short segments rises slightly (`d(p, b)` 0.125
  → 0.143 in `descriptive`).
- **Breaking:** `distinctive` reads the derived class labels and has `glide`
  and `trill` dimensions: /w/ is nearer /u/ than /b/.
- **Breaking:** a cluster's nucleus is its most sonorous part, so a rising
  diphthong is nearer its vowel than its glide.
- **Breaking:** each valued system (PHOIBLE, P-base) learns each mark's effect
  from its own rows, and refuses a mark it cannot learn
  (`MK_ERR_UNSUPPORTED_MODEL`) instead of ignoring it; `ⁿd` reads as PHOIBLE's
  `nd`. Lexibank coverage falls where marks are refused (`phoible` 77.8% of
  segment types, the P-base systems 63–67%). A distance between two tones in a
  valued system is refused. The valued length features are under `Length`.
  `phoible` 3.0.0, the P-base models 2.0.0.
- **Breaking:** the four P-base tables are rebuilt from P-base's data archive
  (2022-10-02), and their cell codes read as P-base defines them: UFT's `x` and
  `o` are a contrast, and `n` (does not apply) is not compared.
- **Breaking:** `ç` is not a sibilant.
- Python: `AbstractSegment.compare` and `compatible_graphemes` take
  `node_weights=`; `weights=` is deprecated.
- Fixed:
  - the weight preset names `""` and `"None"` are refused, not read as the
    default;
  - tabs and newlines separate tokens;
  - `mk_system_segment_ipa` respects spaces and merges only a run whose last
    token carries marks;
  - a stress mark inside a word ends a token;
  - tone merging is linear in the input;
  - a grapheme whose marks are in a non-canonical order finds its row;
  - the demonstration's distance matrix refuses a list of more than 100
    segments instead of truncating it.

## 0.10.0 (2026-11-25)

Behavior version 1.

- Abstract segments: feature bundles with unspecified or restricted cells
  (`mk_bundle_*`, `merkmal.AbstractSegment`).
- C: `mk_system_inventory`, `mk_unicode_normalize`, `mk_ascii_chao_digits`, the
  `MK_VERSION_*` macros, `mk_version_string`, `mk_data_profile` and
  `mk_unicode_version`; the status `MK_ERR_UNKNOWN_FEATURE`.
- Command line: `--json`, `--jsonl` and `--tsv`, the stable interface for
  scripts.
- Runtime model format: an optional `@format_version`.
- `merkmal-typology` installs as its own distribution; an inventory comparison
  of low coverage is flagged.
- Normalization tables at Unicode 16.0.
- **Breaking:** a mark written twice on one letter (`tʰʰ`, `ã̃`) is refused.
- **Breaking:** a cluster whose parts carry diacritics or tones keeps them
  (`d(ntʰ, mpʰ)` was 0.0), and its feature vector encodes its parts
  (`distinctive` 257 columns, `descriptive` 273).
- **Breaking:** feature vectors include every dimension the scorer reads, so
  equal vectors mean distance zero.
- **Breaking:** the tokenizers leave ASCII digits as written;
  `mk_ascii_chao_digits` converts them on request.
- **Breaking:** tone merging keeps a tone with no host in its word as a token.
- **Breaking:** `distinctive` 2.0.0 weights each dimension as the geometry leaf
  it mirrors.
- **Breaking:** `mk_sound_distance` refuses a label the geometry does not know.
- **Breaking:** a PHOIBLE tone row against a segment is cross-tier.
- PHOIBLE 2.0.0 distinguishes "does not apply" (`0`) from "unknown" (`?`).
- Python: a string containing U+0000 raises `ValueError`; a malformed grapheme
  raises `merkmal.ParseError`, a subclass of `ValueError`.
- Fixed: quadratic time on long mark runs, diagnosis and runtime-model
  fingerprints; a wrong answer instead of `MK_ERR_OOM` under memory
  exhaustion; a stack overflow for a runtime row with more than 64 features; a
  double free and a leak on allocation failure; `merkmal.pc` with a multiarch
  library directory and without `-lm`; NaN written as `nan` in the WebAssembly
  JSON; the license of the typology package's PHOIBLE data (CC-BY-SA-3.0).

## 0.9.0 (2026-11-04)

Behavior version 1. The first release of the C library, with the Python
package built on it.

- A C99 library with one public header, `merkmal.h`, a CMake build and package,
  and a pkg-config file.
- A Python package through the CPython limited API (`abi3` wheels), with a
  `merkmal` command line; a WebAssembly build and a browser demonstration.
- Seven compiled-in feature systems: `distinctive`, `descriptive`, `phoible`,
  `pbase-hc`, `pbase-jfh`, `pbase-spe` and `pbase-uftc`; a `cc-by` data
  profile without the share-alike and non-commercial tables.
- Runtime models in a line-oriented text format; system-aware tokenization;
  distances with coverage and comparability; numeric feature vectors;
  diagnosis of a refused grapheme; semantic fingerprints.
- **Breaking** (from 0.6.0): the default system is `distinctive`; ordered
  properties are compared as positions on scales; PHOIBLE is rebuilt from
  v2.0.1; the valued systems refuse tone-bearing graphemes; a tone and a
  segment are compared at a declared cross-tier cost; the `broad` system, the
  pure-Python implementation and the Go module are removed.

## 0.6.0 and earlier

0.7.0 and 0.8.0 were not released. Releases 0.1.0 to 0.6.0 were a pure-Python
package (with a Go module from 0.5.0) whose interface the C library replaces.
