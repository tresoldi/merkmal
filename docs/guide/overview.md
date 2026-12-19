# Working with merkmal

This guide covers the concepts shared by all four interfaces to merkmal: the C
library, the Python package and `merkmal` command line, the R package, and the
browser application. Read it alongside the reference for the interface you use;
the mathematical details of the geometry, abstract bundles and semantic
fingerprints live in [`docs/method/`](../method/).

## 1. Choosing a feature system

Phonological feature theories disagree on which properties are primitive, how
they are grouped, and which distinctions are represented at all. Because a
distance between two segments follows from those choices, merkmal ships seven
built-in systems rather than hiding a single table behind the API:

| System | Kind | Basis and strengths | Typical use |
| --- | --- | --- | --- |
| `distinctive` | categorical | 58 scalar dimensions derived from CLTS articulatory descriptions, plus 10 ordered scales, weighted on the geometry | Sequence alignment, cognate candidate scoring, segment clustering |
| `descriptive` (default) | categorical | Direct CLTS articulatory labels (`voiceless`, `bilabial`, `stop`, ...) scored on geometry leaves, scales and node groups | Transcription inspection, wordlist auditing, custom categorical models |
| `phoible` | valued | 38 binary features (`+`, `-`, `0`, `?`) over 3,142 segments from PHOIBLE 2.0 | Comparing feature theories; inventories indexed through PHOIBLE |
| `pbase-spe` | valued | 25 SPE features (Chomsky and Halle 1968) over 1,069 segments from P-base | Testing classic generative natural classes and distances |
| `pbase-jfh` | valued | 15 acoustic/auditory features (Jakobson, Fant and Halle 1952) | Comparing acoustic against articulatory feature spaces |
| `pbase-hc`, `pbase-uftc` | valued | 23 Halle–Clements (1983) and 44 Unified Feature Theory (Clements and Hume 1995) features | Cross-theory sensitivity checks ([evaluation](../method/evaluation.md#3-dependence-of-orderings-on-the-feature-theory)) |

Two practical differences govern the choice:

- **Coverage and productive composition.** In the categorical systems
  (`distinctive`, `descriptive`), a grapheme missing from the base table can be
  synthesized from its parts: a base letter with diacritics, length or Chao
  tone (`kʷʰ`, `aː`, `o⁵⁵`), a diphthong (`ai`, `aːu`), an untied affricate or
  labial-velar (`tʃ`, `kp`), a prenasalized stop (`ᵐb`, `mb`), or a consonant
  cluster (`st`). Over 152 Lexibank CLDF wordlists, both recognize 96.1% of
  segment types and 99.7% of tokens. A valued system does not synthesize
  clusters or tones; it derives a modified segment only when its own table has
  enough minimal pairs (`t` beside `tʰ`) to establish what the diacritic
  changes, and refuses the segment otherwise rather than silently stripping the
  mark.
- **How missing values enter the score.** Categorical systems compare every
  dimension that either segment activates. Valued systems compare only the
  dimensions on which *both* segments carry a value (`+`, `-`, or P-base's
  neutral code); dimensions marked inapplicable (`0` in PHOIBLE) or unknown
  (`?`, `.`) are skipped. That pairwise-complete rule preserves what the
  upstream table actually asserts, at the cost of making coverage vary from
  pair to pair and breaking the triangle inequality.

If you need a general-purpose phonetic substitution cost for alignment or
lexicostatistics, start with `distinctive`. If you are testing whether an
empirical result depends on SPE versus acoustic or PHOIBLE features, run the
analysis across several systems; roughly a third of strict triples `d(A, B) <
d(A, C)` flip between built-in theories.

## 2. From transcription to segments

### Already-segmented wordlists

If your data come from CLDF/Lexibank (`Segments` column) or another curated
source where segments are already separated by spaces, pass each token directly
to the segment functions (`is_segment`, `get_features`, `distance`,
`diagnose`). Do **not** pre-normalize tokens with `normalize` before lookup:
lookup tries the written form first so that systems listing a literal code
point (such as `ɫ` in `phoible`) match their own row before any IPA rewrite.
`normalize` is for display and comparing spellings across sources.

Source wordlists often mix transcriptions with editorial markers: `<?>` (CLTS
unknown sound), `<<...>>` (CLDF unsegmentable span), and morpheme or word
boundaries (`+`, `_`, `#`). Every interface distinguishes these source markers
from unknown IPA graphemes so that wordlist gaps are not misreported as gaps in
the feature system.

### Segmenting raw IPA strings

When starting from unsegmented IPA strings, merkmal provides two policies, and
they answer different questions:

1. **Orthographic (`segment_ipa`):** starts a new token at every base letter
   not joined to the previous one by a tie bar (`͡` or `͜`), keeping combining
   marks and spacing modifiers with their base and dropping stress marks (`ˈ`,
   `ˌ`). `"tʃa"` becomes `["t", "ʃ", "a"]`; `"t͡ʃa"` becomes `["t͡ʃ", "a"]`. It
   depends on Unicode character classes alone, never on a feature inventory.
2. **System-aware (`system_segment_ipa`):** takes the longest sequence at each
   position that the chosen system recognizes as a single segment. Under
   `distinctive` or `descriptive`, `"tʃa"` becomes `["tʃ", "a"]`, `"kpa"`
   becomes `["kp", "a"]`, and `"aⁿda"` becomes `["a", "ⁿd", "a"]`. Spaces in
   the input act as hard boundaries and are never merged across. Any character
   the system cannot read is preserved as its orthographic token rather than
   dropped.

Neither policy performs a phonological analysis of a specific language. Whether
`[kp]` is a single labial-velar stop `/kp/` or a heterosyllabic cluster `/k.p/`,
and whether `[mb]` is `/ᵐb/` or `/m.b/`, is a fact about a language's syllable
structure and contrasts, not about the letters `k`, `p`, `m`, `b`. Where a
sequence is a cluster of two independent phonemes in your data, separate them
with a space (`"m b"`). Always record which segmentation policy and system
produced a tokenized dataset.

### Tone notation: pitch levels versus category numbers

merkmal reads two IPA pitch notations:

- **Superscript Chao digits** `¹`–`⁵` (1 = lowest pitch, 5 = highest) and `⁰`
  (Chao's neutral tone: toneless syllable in a tonal language);
- **IPA tone bars** `˩ ˨ ˧ ˦ ˥` (5 = `˥`, 1 = `˩`), plus combining contour
  marks (`◌᷄`, `◌᷅`, `◌᷆`, `◌᷇`, `◌᷈`, `◌᷉`).

One level sets onset, midpoint and offset (`a⁵` = `a⁵⁵` = `a⁵⁵⁵` = `a˥`); two
levels set onset and offset with an exact half-step midpoint (`a⁵¹` has mid 3,
`a¹²` has mid 1.5, distinct from both `a¹¹²` and `a¹²²`); three levels set all
three slots directly. Runs of four or more levels are rejected as parse errors
rather than truncated.

Plain ASCII digits (`ma55`, `ji6`, `ori3`) are **refused on purpose**. In
Jyutping, Pinyin, Vietnamese or Africanist orthographies, trailing ASCII digits
usually label lexical tone *categories* (Tone 1, Tone 6) whose pitch values
differ completely from dialect to dialect. Treating `ji6` or `ma1` as Chao
pitch levels would silently invent phonetic features. If you know that a
specific corpus writes Chao pitch levels in ASCII (`0`–`5`), call
`ascii_chao_digits` explicitly before tokenizing.

When tones are written as separate tokens after a syllable (`["tʰ", "o", "ŋ",
"⁵⁵"]`), `merge_tone_digits` (or `segment_ipa_merged`) attaches the contour to
the preceding syllabic nucleus (`["tʰ", "o⁵⁵", "ŋ"]`). `split_tone` separates a
merged segment back into `("o", "⁵⁵")` for pipelines that align or model tone
on an independent tier.

## 3. Reading distances, coverage, and comparability

Every segment distance lies in `[0, 1]` and is a weighted mean of differences
across the feature geometry ([geometry.md](../method/geometry.md)). When
working with valued systems, tones, or synthesized forms, inspect the full
three-part result `(distance, coverage, comparability)` rather than the number
alone:

- **`comparability == "ok"`**: both arguments are segments on the segmental
  tier (or both are bare tones) and share at least one compared dimension.
- **`comparability == "cross-tier"`**: one argument is a bare tone (`⁵⁵`, `˥`,
  or a PHOIBLE `tone=+` row) and the other is a segment. A tone and a consonant
  or vowel do not share articulatory dimensions; `distance` is set to the
  geometry's declared `cross_tier_cost` (`1.0`) and `coverage` is `0.0`.
- **`comparability == "no-shared-dimension"`**: both arguments are on the same
  tier, yet no dimension has a defined value in both (possible in sparse valued
  tables or custom models). Here `distance` is `0.0` with `coverage == 0.0` —
  meaning *nothing could be compared*, not *identical*.

Even when `comparability` is `"ok"`, check `coverage` in valued systems. In
`phoible`, contour segments such as diphthongs leave changing features
unspecified (`?` or `0`), so `distance_with_coverage("ai", "au",
system="phoible")` returns `0.0` at coverage `23/38` (`0.61`): the two segments
agree on the 23 static vocalic dimensions both specify, while the glide
trajectories that distinguish them are unrepresented in that table. In
`distinctive` and `descriptive`, diphthongs are compared part-by-part (`a` vs
`a`, `i` vs `u`), giving a positive distance (coverage `0.098`, 6.4 of the 65 declared
dimensions, averaged over the parts).

### Weight presets (`node_weights`)

By default, every branch of the geometry contributes according to its depth and
scale weight. When your analysis handles tone, vowel length, or secondary
articulations separately, pass a `node_weights` preset to `distance` (and to
`operation_fingerprint`):

| Preset | Effect on the geometry |
| --- | --- |
| `ignore-tone` | Zeros the `Tonal` subtree (`d(a⁵⁵, a¹¹) = 0`) |
| `ignore-length` | Zeros `Length` (`d(a, aː) = 0`) |
| `ignore-secondary` | Zeros `Secondary` (`ʲ`, `ʷ`, `ˠ`, `ˤ`, `˞`) |
| `ignore-prosodic` | Zeros `Prosodic` (both `Length` and `Secondary`) |
| `segmental` | Zeros both `Tonal` and `Length` |
| `tone-heavy` | Doubles the weight of the `Tonal` subtree |
| `tone-only` | Zeros `Laryngeal`, `Manner`, `Place`, `TongueRoot` and `Prosodic` |
| `flat` | Gives every active dimension unit weight (`1.0`), removing tree-depth weighting |
| `balanced` | Scales each top-level node so that, fully specified, it weighs 1 whatever its number of dimensions |

### Dissimilarity is not sound-change probability

A small feature distance means that two segments are articulatorily (or, in
`pbase-jfh`, acoustically) close under the chosen description. Historical sound
changes are shaped by coarticulation, aerodynamic stability, and perceptual
confusability, which are asymmetric and context-dependent: `k > tʃ / _i` is
ubiquitous across the world's languages even though `d(k, tʃ) = 0.37`, whereas
unconditioned `k > q` is much rarer even though `d(k, q) = 0.05`. Use merkmal
distances as an informed prior for alignment, candidate generation, or
inventory comparison — not as a diachronic transition model.

## 4. Numeric feature vectors

Statistical, phylogenetic and machine-learning workflows often need a
fixed-width numeric matrix rather than sets of string labels. `feature_vector`
(vectorized in R, one row per grapheme) maps each grapheme onto the exact dimensions that its
system's scorer reads, following the `soundvectors` convention (Rubehn et al.
2024):

- **`+1`**: feature applies and is present;
- **`-1`**: feature applies and is absent;
- **`0`**: feature does not apply to this class of segment (for instance,
  coronal `anterior` on a bilabial stop, or vowel height on a consonant);
- **`NaN`**: unknown (`?` in a valued system);
- **`(0, 1]`**: level `i / n` on an `n`-level ordered scale (`vowel_height`,
  `duration`, `tone_onset_level`, ...), keeping `0` reserved for "does not
  apply".

Keeping `-1`, `0`, and `NaN` distinct avoids treating a consonant's lack of
vowel roundness as an agreement with unrounded vowels, or treating an unrecorded
PHOIBLE cell as a negative specification. Within any system, two graphemes have
identical feature vectors if and only if their segment distance is `0.0`.

## 5. Underspecified and reconstructed segments

In comparative reconstruction and phonological analysis, a segment is often
known only up to a natural class: a proto-laryngeal `*H` compatible with `{ħ,
ʕ, h}`, an archiphonemic nasal `*N` unspecified for place, or a coronal stop
`*T` whose voicing is neutralized word-finally. Substituting a concrete letter
such as `h`, `n`, or `t` introduces arbitrary asymmetries (`d(n, n) = 0` while
`d(n, m) = 0.22`).

Abstract segments (`mk_bundle` in C, `AbstractSegment` in Python,
`abstract_segment` in R; [abstract-segments.md](../method/abstract-segments.md))
represent such a sound directly over the system's dimensions: each cell holds a
single value, a range (`close-mid..open`), a set of alternatives
(`fricative|approximant`), `?` (applies, value unknown), `*` (unknown whether it
applies), or `0` (inapplicable). Comparing two bundles returns:

- **`distance` and `coverage`**: the point dissimilarity over the dimensions
  fixed on both sides;
- **`minimum` and `maximum`**: the exact lower and upper bounds of the
  dissimilarity across every valid completion of the unspecified cells, solved
  without enumerating completions.

For any reflex compatible with `*N` (`m`, `n`, `ŋ`), `minimum` is `0.0` while
`maximum` records the worst-case realization cost within the class (`0.2706` in
`distinctive`).

## 6. Reproducibility and provenance

Because distances can move when an inventory table, the geometry, the diacritic
rules, or the resolver changes — even without any change to function signatures
— neither a system name (`"descriptive"`) nor a package version (`"0.22.1"`) is
enough to identify stored numbers.

Store three pieces of metadata alongside cached distances, alignments, or
published tables ([semantic-fingerprint.md](../method/semantic-fingerprint.md)):

1. **Operation or system fingerprint** (`operation_fingerprint` in Python and
   R; `merkmal fingerprint` on the CLI; `mk_system_semantic_fingerprint` in C),
   whose SHA-256 covers the model data, geometry, diacritic table, policy
   identifiers, `behavior_version`, and (for `operation_fingerprint`) the
   validated scoring options (`node_weights`, `missing`, `unknown`,
   `inapplicable`), the `tokenization`, and any further options of the
   caller's, such as a gap cost;
2. **Unicode version** (`mk_unicode_version()`, `merkmal.UNICODE_VERSION`,
   `build_info()$unicode_version`);
3. **Upstream data citations** ([`NOTICE`](../../NOTICE)) for every feature
   system used.

## 7. Cross-language quick reference

Every binding calls the same C implementation and produces identical features,
vectors, distances, diagnoses, and SHA-256 fingerprints:

| Task | C (`merkmal.h`) | Python (`merkmal`) | CLI (`merkmal`) | R (`merkmal`) | Web (`web/`) |
| --- | --- | --- | --- | --- | --- |
| List systems | `mk_registry_list_systems` | `list_systems()` | `merkmal systems` | `list_systems()` | System selector |
| System inventory | `mk_system_inventory` | `inventory(system=)` | — | `inventory()` | Queries & Edits tab |
| Check validity | `mk_system_is_segment` | `is_segment(g)` | `merkmal diagnose` | `is_segment(x)` | Tokenizer / Features |
| Diagnose refusal | `mk_system_diagnose` | `diagnose(g)` | `merkmal diagnose` | `diagnose(x)` | Automatic on refusal |
| Reading trace | `mk_system_reading` | `reading(g)` | — | `reading(x)` | Features / Tokenizer |
| Lookup features | `mk_system_grapheme_features` | `get_features(g)` | `merkmal features` | `get_features(x)` | Features tab |
| Numeric vector | `mk_system_feature_vector` | `feature_vector(g)` | — | `feature_vector(x)` | Features tab |
| Pairwise distance | `mk_system_segment_distance` | `distance(a, b)` | `merkmal distance` | `distance(a, b)` | Distance tab |
| Distance + coverage | `mk_system_segment_compare` | `distance_with_coverage(a, b)` | `merkmal distance` | `distance_with_coverage(a, b)` | Distance tab |
| Detailed compare | `mk_system_segment_compare` | `compare(a, b)` | — | `compare(a, b)` | Distance tab |
| Distance matrix | `mk_system_distance_matrix`, `mk_segment_distance_matrix` | `distance_matrix(segments)` | — | `distance_matrix(x)` | Matrix tab |
| Orthographic split | `mk_tokenize_ipa` | `segment_ipa(s)` | `merkmal segment` | `segment_ipa(x)` | Tokenizer |
| System-aware split | `mk_system_tokenize_ipa` | `system_segment_ipa(s)` | `merkmal -s SYS segment` | `system_segment_ipa(x)` | Tokenizer (System-aware) |
| Tone merge / split | `mk_merge_tone_digits`, `mk_split_tone` | `merge_tone_digits`, `split_tone` | — | `merge_tone_digits`, `split_tone` | Tokenizer (Merge tones) |
| ASCII Chao rewrite | `mk_ascii_chao_digits` | `ascii_chao_digits(s)` | — | `ascii_chao_digits(x)` | Tokenizer |
| Normalize grapheme | `mk_normalize_grapheme` | `normalize(g)` | `merkmal normalize` | `normalize(x)` | Refusal hint |
| Feature queries | `mk_system_matching`, `mk_system_shared_features`, `mk_minimal_matrix_*` | `matching`, `shared_features`, `minimal_matrix` | — | `matching`, `shared_features`, `minimal_matrix` | Queries & Edits tab |
| Abstract segments | `mk_bundle_*` | `AbstractSegment`, `.compare` | — | `abstract_segment`, `compare` | Uncertain tab |
| Candidate sets | `mk_candidates_*` | `CandidateSet`, `.compare` | — | `candidate_set`, `compare` | Uncertain tab |
| Natural classes | `mk_natural_classes_*` | `NaturalClasses` | — | `natural_classes` | Natural Classes tab |
| Custom runtime model | `mk_registry_add_model_text` | `Registry().add_model_text` | — | `registry()`, `add_model_text()` | Register a custom model |
| Weight presets | `mk_weight_presets` | `weight_presets()` | — | `weight_presets()` | Distance tab |
| Fingerprint | `mk_system_semantic_fingerprint` | `system_fingerprint`, `operation_fingerprint` | `merkmal fingerprint` | `system_fingerprint`, `operation_fingerprint` | Global fingerprint bar |

 Notice one deliberate difference in error handling across languages:

- **C** returns `mk_status` (`MK_OK` or a specific `MK_ERR_*`) and never aborts;
- **Python** raises `ValueError` (`ParseError`, `SourceMarkerError`), `KeyError`,
  or `NotImplementedError`;
- **R** is vectorized over character columns and returns `NA` (or `NULL` in
  `get_features()`) with a summarized `warning()`, so a single malformed token
  in a 50,000-row wordlist marks that row `NA` without aborting the script;
- **Web** displays structured error banners with `valid_prefix` and `offending`
  diagnostics in place.

The messages say the same in every binding: which grapheme failed and in
which argument (`distance: unknown grapheme 'xx%' (second argument)`), which
system or weight preset is unknown, with the valid ones, and which column or
cell of bundle or query text failed (`unknown column 'voiced'`, `column
'voice' given twice`); C gives the last as an optional diagnostic of
`mk_bundle_from_text` and `mk_system_matching`.
