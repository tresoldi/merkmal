# merkmal for R

`merkmal` maps IPA transcriptions of speech segments to phonological feature
representations across seven built-in feature systems, and computes
dissimilarities between segments through a feature geometry. The C99 library is
compiled directly into the R package with Unicode 16.0.0 normalization tables
included — there is no external system library to install and no separate R
reimplementation. Results match the C library, Python package, and command line
to the last decimal place, and semantic/operation fingerprints agree with
Python's SHA-256 digests byte for byte.

For shared phonological background and how the feature systems and scorers work,
see the [overview guide](https://github.com/tresoldi/merkmal/blob/master/docs/guide/overview.md),
the [feature geometry method](https://github.com/tresoldi/merkmal/blob/master/docs/method/geometry.md),
and the [empirical evaluation](https://github.com/tresoldi/merkmal/blob/master/docs/method/evaluation.md)
in the [repository](https://github.com/tresoldi/merkmal).

## Installation

```r
# install.packages("remotes")
remotes::install_github("tresoldi/merkmal", subdir = "r")
```

Requires R 4.1 or later and a standard C compiler (Xcode Command Line Tools on
macOS, Rtools on Windows, `gcc` or `clang` on Linux).

## Built-in feature systems

Every segment function takes `system` (default `"descriptive"`) and `registry`
(default `NULL`, the shared built-in registry):

| System | Kind | Basis | Source |
| --- | --- | --- | --- |
| `"distinctive"` | `"categorical"` | 58 scalar dimensions + 10 ordered scales over CLTS descriptions | CLTS 2.3.1 |
| `"descriptive"` (default) | `"categorical"` | Direct CLTS articulatory labels scored on the geometry | CLTS 2.3.1 |
| `"phoible"` | `"valued"` | 38 binary features (`+`, `-`, `0`, `?`) over 3,142 segments | PHOIBLE 2.0 |
| `"pbase-spe"` | `"valued"` | 25 SPE features (Chomsky and Halle 1968) | P-base |
| `"pbase-jfh"` | `"valued"` | 15 acoustic features (Jakobson, Fant and Halle 1952) | P-base |
| `"pbase-hc"`, `"pbase-uftc"` | `"valued"` | Halle–Clements (1983) and Unified Feature Theory (Clements and Hume 1995) | P-base |

## Function reference

| Function | Returns |
| --- | --- |
| `list_systems(registry = NULL)` | Character vector of system names |
| `system_kind(system, registry)` | `"categorical"` or `"valued"` |
| `inventory(system, registry)` | Character vector of graphemes listed in `system`'s base table |
| `weight_presets()` | Character vector of compiled-in `node_weights` preset names |
| `is_segment(x, system, registry)` | Logical vector (`NA` for `NA_character_`) |
| `get_features(x, system, registry)` | Named list of sorted character vectors (`NULL` with warning when refused) |
| `diagnose(x, system, registry)` | Data frame: `grapheme`, `status`, `ok`, `valid_prefix`, `offset`, `offending` |
| `reading(x, system, registry)` | Data frame: `grapheme`, `status`, `ok`, `path`, `read_as`, list columns `kinds`, `steps` |
| `distance(a, b, system, node_weights, registry, missing, unknown, inapplicable)` | Numeric vector of dissimilarities in `[0, 1]` (recycled over `a`, `b`) |
| `distance_with_coverage(a, b, ...)` | Data frame: `a`, `b`, `distance`, `coverage`, `comparability` |
| `compare(a, b, ...)` | For graphemes, a data frame: `distance`, `numerator`, `denominator`, dimension counts, `joint_specification`, `coverage`, `comparability`, `composite`; for an abstract segment or a candidate set, their bounds (below) |
| `fixed_space_distance(a, b, system, registry)` | Numeric vector of mean absolute differences between feature vectors |
| `distance_matrix(x, system, node_weights, registry, missing, unknown, inapplicable)` | Symmetric numeric matrix with `dimnames` `list(x, x)` |
| `feature_vector(x, system, registry)` | Numeric matrix (`nrow = length(x)`), columns named by `vector_labels()` |
| `vector_labels(system, registry)` | Character vector of column names for `feature_vector()` |
| `feature_distance(a, b)` | Integer edge count in the geometry tree (`NA`, with a warning, if off-tree) |
| `sound_distance(a, b, node_weights)` | Distance in `[0, 1]` between two character vectors of feature labels |
| `normalize(x)`, `unicode_normalize(x, form)` | merkmal NFC + IPA rewrites (`ʧ` -> `tʃ`); plain `"NFC"` or `"NFD"` |
| `segment_ipa(x)`, `system_segment_ipa(x, system, registry)` | List of segment vectors (orthographic vs. longest match in `system`) |
| `segment_ipa_merged(x)`, `merge_tone_digits(segments)` | Attaches Chao tone digits/letters to preceding syllabic segments |
| `split_tone(x)` | Data frame: `segment`, `base`, `tone` (`NA` when untoned) |
| `ascii_chao_digits(x)` | Rewrites ASCII `0`–`5` to superscript Chao digits (`"ma55"` -> `"ma⁵⁵"`) |
| `registry()`, `add_model_text(registry, text)` | Custom registry accepting `@type categorical` and `@type valued` models |
| `abstract_segment()`, `abstract_segment_from_grapheme()`, `abstract_segment_covering()`, `abstract_segment_columns()`, `with_cells()`, `cells()`, `compare()`, `compatible()`, `compatible_graphemes()` | Underspecified / reconstructed feature bundles and exact `[minimum, maximum]` intervals |
| `candidate_set(graphemes, system, registry)`, `compare(set, other, ...)` | Exact `[minimum, maximum]` and mean distance over an explicit finite candidate set |
| `natural_classes(inventory, system, registry)` | Formal-concept natural classes and Frisch–Pierrehumbert–Broe (2004) similarity matrix |
| `matching()`, `shared_features()`, `minimal_matrix()` | Feature-based inventory queries, shared specifications, and minimal distinguishing matrices |
| `system_fingerprint()`, `operation_fingerprint()` | `list(payload = ..., digest = ...)` for reproducible provenance |
| `build_info()` | Named list: `version`, `data_profile`, `unicode_version` |

Every exported function has an R help page (`?distance`, `?diagnose`,
`?abstract_segment`, `?system_fingerprint`). The names are those of the Python
package (`inventory()`, `feature_vector()`, `add_model_text()`, `compare()`),
with a class's constructor and methods as functions taking the object first
(`AbstractSegment.from_grapheme()` is `abstract_segment_from_grapheme()`,
`segment.compatible(g)` is `compatible(segment, g)`).

An unknown system, weight preset or policy is an error that lists the valid
names; bundle and query text names the unknown column, the column given twice
or the cell that does not parse; a refused grapheme is named, with the argument
it came from, in the warning.

## Common workflows in R

### Vectorized wordlist auditing and `NA` semantics

Unlike Python (which raises an exception on a single bad token), R functions are
vectorized over character columns and return `NA` with a single summarized
`warning()` when one or more segments are refused. That lets you score or audit
an entire wordlist table in one call without aborting on a stray character or
CLDF `<?>` gap, then inspect the failures with `diagnose()`:

```r
library(merkmal)

tokens <- c("tʰ", "kʷ", "pʰ1", "ɑ̠̠", "<?>")
is_segment(tokens)
#> [1]  TRUE  TRUE FALSE FALSE FALSE

diagnose(tokens)
#>   grapheme                     status    ok valid_prefix offset offending
#> 1       tʰ                         ok  TRUE           tʰ      3          
#> 2       kʷ                         ok  TRUE           kʷ      3          
#> 3      pʰ1           unknown grapheme FALSE           pʰ      3         1
#> 4       ɑ̠̠                parse error FALSE            ɑ̠      4         ̠
#> 5      <?> source markup, not a sound FALSE                   0         <
```

### Distances, coverage, weight presets, and clustering

`distance()` and `distance_with_coverage()` recycle `a` and `b` to a common
length. When working with valued systems (`"phoible"`, `"pbase-*"`) or tonal
data, check `distance_with_coverage()` so low-coverage or cross-tier pairs are
not misread:

```r
distance("p", c("b", "t", "a"))
#> [1] 0.1428571 0.2656250 0.9528302

# In PHOIBLE, diphthongs leave changing trajectories unspecified:
distance_with_coverage(c("ai", "a"), c("au", "˥"), system = "phoible")
#>    a  b distance  coverage comparability
#> 1 ai au        0 0.6052632            ok
#> 2  a  ˥        1 0.0000000    cross-tier

# Ignore suprasegmental tone differences via a geometry preset:
distance("a⁵⁵", "a¹¹", node_weights = "ignore-tone")
#> [1] 0
```

`distance_matrix()` computes all pairwise distances in C and returns a labeled
symmetric matrix ready for `stats::as.dist()`, hierarchical clustering, or
multidimensional scaling:

```r
inv <- c("p", "b", "m", "t", "d", "n", "k", "g", "ŋ", "i", "e", "a", "o", "u")
d <- distance_matrix(inv, system = "distinctive")
hc <- hclust(as.dist(d), method = "average")
coords <- cmdscale(as.dist(d), k = 2)
```

### Numeric feature matrices

`feature_vector()` returns a numeric matrix (`1` present, `-1` applicable and
absent, `0` inapplicable, `NaN` unknown in a valued system, `(0, 1]` for ordered
scales; refused graphemes yield an `NA` row with a warning):

```r
X <- feature_vector(c("p", "b", "m", "a", "i"), system = "phoible")
dim(X)
#> [1]  5 38
X[, c("syllabic", "sonorant", "consonantal", "labial", "periodicGlottalSource")]
```

### Tokenizing transcriptions and handling tone

`segment_ipa()` splits at each base character not joined by a tie bar;
`system_segment_ipa()` takes the longest sequence the chosen system reads as a
single segment (`"tʃa"` -> `c("tʃ", "a")`, `"kpa"` -> `c("kp", "a")`). Neither
is a language-specific phonemic analysis — keep spaces between phonemes (`"k p"`)
when a sequence is a cluster rather than a complex segment:

```r
system_segment_ipa(c("tʃa", "kpa"))
#> [[1]]
#> [1] "tʃ" "a"
#> [[2]]
#> [1] "kp" "a"

segment_ipa_merged("tʰoŋ⁵⁵")
#> [[1]]
#> [1] "tʰ"  "o⁵⁵" "ŋ"

split_tone(c("o⁵⁵", "ŋ"))
#>   segment base tone
#> 1     o⁵⁵    o   ⁵⁵
#> 2       ŋ    ŋ <NA>
```

Plain ASCII digits (`"ma55"`, `"ji6"`) are not read as tone unless converted
explicitly with `ascii_chao_digits()`, avoiding confusion with romanized tone
category numbers.

### Underspecified and reconstructed segments

`abstract_segment()` and `abstract_segment_from_grapheme()` construct feature
bundles whose uncertain dimensions hold sets, ranges, `?`, or `*`, and
`compare()` returns exact `[minimum, maximum]` bounds across all
completions ([abstract-segments.md](https://github.com/tresoldi/merkmal/blob/master/docs/method/abstract-segments.md)):

```r
# Voiceless stop of unknown oral place: start from /p/, open the place columns
p <- abstract_segment_from_grapheme("p")
place_cols <- c("labial_articulator", "coronal_articulator", "dorsal_articulator",
                "labial_place", "coronal_place", "dorsal_place",
                "anterior", "distributed")
proto_stop <- do.call(
  with_cells,
  c(list(p), setNames(as.list(rep("*", length(place_cols))), place_cols))
)

compatible(proto_stop, c("p", "t", "k", "b", "a"))
#> [1]  TRUE  TRUE  TRUE FALSE FALSE

cmp <- compare(proto_stop, "b")
c(point = cmp$distance, min = cmp$minimum, max = cmp$maximum)

# A finite list of candidates instead of every completion:
compare(candidate_set(c("m", "n", "ŋ")), "p")$maximum
```

### Custom categorical and valued models

Create an isolated registry with `registry()` and add either `@type
categorical` or `@type valued` models in the
[runtime model format](https://github.com/tresoldi/merkmal/blob/master/docs/guide/runtime-model-format.md):

```r
reg <- registry()
add_model_text(reg, paste(
  "@format_version 1",
  "@model mini-spe",
  "@type valued",
  "@feature voice Laryngeal",
  "@feature labial Labial",
  "grapheme p voice=- labial=+",
  "grapheme b voice=+ labial=+",
  "grapheme t voice=- labial=-",
  sep = "\n"
))

distance(c("b", "t"), "p", system = "mini-spe", registry = reg)
#> [1] 0.6 0.4
```

### Provenance and reproducibility

Record `operation_fingerprint()$digest` and `build_info()$unicode_version` with
any saved distance matrix, alignment, or phylogenetic input. The scoring
options (`node_weights`, `missing`, `unknown`, `inapplicable`) and
`tokenization` (`"orthographic"`, `"orthographic-merged"` or `"system"`) are
validated; further named options are recorded as given, and integer ones should
be passed as R integers (`3L`) so the JSON, and the digest, match Python's:

```r
fp <- operation_fingerprint(
  system = "distinctive",
  node_weights = "ignore-tone",
  tokenization = "system",
  seed = 1L
)
fp$digest
build_info()
```

## Strings and locales

Graphemes are passed to C as UTF-8 (`enc2utf8()`) and returned marked as UTF-8.
Declare file encodings explicitly when reading wordlists
(`read.delim(path, encoding = "UTF-8")`). In non-UTF-8 console locales (older
Windows setups), set `Sys.setlocale("LC_CTYPE", "C.UTF-8")` (or `"en_US.UTF-8"`)
before typing literal IPA characters interactively.

## Building from the repository

`r/src/merkmal/` holds a synced copy of the C core written by
`tools/sync_r_sources.py` at the repository root and committed so
`remotes::install_github(..., subdir = "r")` needs nothing outside `r/`:

```sh
python tools/sync_r_sources.py
R CMD build r && R CMD check --no-manual merkmal_*.tar.gz
```

## License and citation

Source code is MIT (`LICENSE`). The package embeds the feature tables of all
seven systems, which keep their upstream terms: CC BY 4.0 (CLTS: `descriptive`,
`distinctive`), CC BY-SA 3.0 (PHOIBLE: `phoible`) and CC BY-NC-SA 4.0 (P-base:
the four `pbase-*` systems). **The package is therefore restricted to
non-commercial use and redistribution of the P-base data**, and an adaptation
of the PHOIBLE or P-base data must be shared alike. The R package has no build
without them; the C library and the Python package can be built with only the
CC BY 4.0 systems (`MERKMAL_DATA_PROFILE=cc-by`, see
[the installation guide](https://github.com/tresoldi/merkmal/blob/master/docs/guide/installation.md#data-profiles)).
Full citations and attributions are in `inst/NOTICE`
(`system.file("NOTICE", package = "merkmal")`).
