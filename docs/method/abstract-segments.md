# Abstract segments

An abstract segment is a feature bundle whose identity is not a grapheme. Its
values on some dimensions may be unspecified, restricted to a set of
alternatives, or declared inapplicable. Abstract segments serve historical
reconstruction, where a proto-segment that no daughter language preserves is
described by the features the evidence supports, with the remaining features
left open.

The interface is `mk_bundle_*` in `include/merkmal.h`,
`merkmal.AbstractSegment` in Python, and `abstract_segment()` /
`compare()` in R. The browser demo's Queries & Edits and Uncertain tabs call
it through the WebAssembly JSON adapter (`merkmal_bundle_*` in
`web/merkmal_wasm.c`).

## Design

Grapheme-based comparison cannot express such a segment, for three reasons.
A feature left open is scored as a difference, so an underspecified segment is
never at distance 0 from any of the segments it could be, and there is no test
of whether a given grapheme is consistent with it. A single "no value" state
conflates a feature that does not apply with one whose value is unknown.
Finally, a feature vector that omits dimensions the scorer reads cannot
represent the segment the scorer sees. The design addresses each of these.

1. **Basis.** A bundle has one typed cell per dimension of the system's
   feature vector. Its identity is the system, recorded with its
   [semantic fingerprint](semantic-fingerprint.md), and its cells.
2. **The feature vector is lossless.** Its columns (`feature_vector`,
   `vector_labels`) are exactly the dimensions the system's scorer reads, so
   bundles need no basis of their own.
3. **Typed cells.** Each cell holds the set of values the segment may take,
   and may also allow "does not apply" (`0`). "Unknown among the values that
   apply" (`?`) is distinct from "does not apply".
4. **Compatibility and bounds, without probabilities.** A comparison returns a
   point score over the dimensions both sides fix, with its coverage, and the
   exact minimum and maximum over all completions. A predicate states whether
   a grapheme is a completion of the bundle. No probability is assigned to
   the alternatives in a cell.
5. **Source data keep the distinction.** PHOIBLE's `0` is read as "does not
   apply"; an empty cell, or a per-phase contour such as `+,-`, as unknown
   (`?`).

## Columns per scorer

Each [scorer](geometry.md#which-scorer-a-system-uses) is a weighted mean of
per-dimension differences, so its dimensions are the columns:

| Scorer (systems) | Columns |
| --- | --- |
| `scalar` (`distinctive`) | its scalar dimensions (binary) and the geometry's ordered scales |
| `leaf` (`descriptive`, runtime categorical models) | geometry leaves (binary), one node-group column per geometry node that labels map to, and the ordered scales |
| `valued` (`phoible`, `pbase-*`) | its declared features (binary `+`/`-`, with `0` for inapplicable and `?` for unknown) |

In the numeric feature vector, a node-group column is written one-hot: one
column per label, `+1` if the label is present, `−1` if the node holds another
label, and `0` if the node holds none. A bundle holds the group as one cell.

Two properties hold over every grapheme of every built-in system: graphemes
with equal vectors are at distance 0, and every inventory row other than a
tone (PHOIBLE's tone rows) yields a bundle.
A bundle made from a grapheme scores as that grapheme does against any other;
the Python suite checks this, with its coverage, on 150 random pairs per
system.

## Cell grammar

| Cell | Meaning |
| --- | --- |
| `0` | the dimension does not apply; on a scale with a default level (`duration`), the segment leaves it unmarked, which reads as the default against a marked value and is not compared with another unmarked one |
| `?` | unknown; the dimension applies |
| `*` | unknown; the dimension may not apply |
| `+`, `-` | a binary value; a privative column (below) has no `-` |
| a level, or `lo..hi` | an ordinal level, or a range of levels (`vowel_height=close-mid..open`) |
| a label | a node-group label (`Manner=fricative`) |
| `a\|b` | alternatives: exactly one of them (`Manner=fricative\|approximant`) |
| `l1&l2` | a node group holding exactly this set of labels |
| `…\|0` | adds "may not apply" to any cell |

A privative column of a categorical system, a label with no opposite pole
(`nasal`, `spread_glottis`, `lateral`), has the values `+` (present) and `0`
(absent): no segment has `-` there, and the scorer, which charges a privative
difference in full, would score `+` against `-` as 2. On such a column `-` is
`MK_ERR_PARSE`, `?` and `*` are both `+|0`, and `mk_bundle_column_values`
lists only `+`. This keeps every point score and bound in `[0, 1]`.

A bundle is written `column=cell;column=cell;…`; a column left out is `*`.
`mk_bundle_to_text` writes every column in order. An unknown column is
`MK_ERR_UNKNOWN_FEATURE` and a cell that does not parse `MK_ERR_PARSE`.

Clusters synthesized by the resolver and tones cannot be made into bundles
(`MK_ERR_UNSUPPORTED_MODEL`): a synthesized cluster has no single feature set,
and a tone has no segmental dimension.

## Scoring a bundle

- **Point score:** the system's own formula over the columns on which both
  sides hold a single value, with that scorer's skip rules. Coverage is the
  share of declared dimensions compared, as for graphemes.
- **Bounds:** the minimum and maximum of the same ratio over all completions
  of the unspecified cells. The choice in each column is independent and the
  score has the form `Σ w·d / Σ w`, so both extremes are found exactly by
  Dinkelbach's (1967) method for fractional programming: choose in each column
  the option minimizing (or maximizing) `w·(d − λ)`, update `λ` to the
  resulting ratio, and repeat until it is stable. Completions are not
  enumerated. The Python suite checks the bounds against brute-force
  enumeration on 12 random partial bundles per system.
- **Compatibility:** a grapheme is compatible when its value lies in the
  bundle's allowed set on every column; `0` matches only `0`, except on a
  scale with a default level, where it also matches that level (`duration=0`
  is compatible with a short segment, and `duration=long|0` with both long
  and unmarked segments).
- **Display:** `mk_bundle_compatible_graphemes` lists the compatible graphemes
  of the system's table, ranked by their mean dissimilarity (plain segment
  distance, default weights) to one or more *anchor* segments, ties broken by
  table order, or in table order with no anchor. Every compatible grapheme
  matches the bundle on its fixed cells, so its distance to the bundle itself
  cannot rank them; the anchor says where the bundle came from. The anchor is
  passed with the call rather than stored in the bundle, whose identity stays
  its cells: Python's `AbstractSegment` and R's abstract segments remember it,
  so a bundle made from a grapheme is anchored on it (and keeps that anchor
  through `with_cells`: /p/ edited to [+voice] lists /b/ first), a covering
  bundle on its members, and a bundle parsed from text has none; an explicit
  `anchor` overrides it. The ranking is for display and does not decide
  identity.
- **Covering:** `mk_bundle_covering` (Python `AbstractSegment.covering`, R
  `abstract_segment_covering`) returns the smallest bundle compatible with
  every grapheme given: per column the union of their values, with "does not
  apply" when it does not apply to one of them, and `?` where one of them is
  unknown or carries several labels of a node group at once.

`0` against a value is not compared, as for graphemes in valued systems, so
reading PHOIBLE's `0` as "does not apply" leaves every point distance between
graphemes unchanged. In categorical systems, "does not apply" is the absence
of both poles of a dimension, which the scorers compare with a value; bundles
keep that rule, which is what makes a bundle from a grapheme score as the
grapheme.

The point score of a partial bundle is computed over the dimensions both
sides fix. It is not itself the score of a completion, and can therefore lie
outside `[minimum, maximum]`. The bounds answer "how far could it be"; the
point score with its coverage answers "how far is it on what is known".

## Example

In `descriptive`, a laryngeal-like segment can be written as /ħ/ with
`voice=?` and `guttural_place=?`: a voiceless or voiced guttural fricative at
an unspecified guttural place.

- It is compatible with /h ħ ɦ ʕ ʜ ʢ/, and not with /ʔ/ (it is still
  continuant) or /k/.
- Against /ʕ/, the point distance is 0 at coverage 5/65 (0.077), with bounds
  [0, 0.25].
- Against /a/, the point distance is 0.780 at coverage 6/65 (0.092), with bounds
  [0.670, 0.811]: the
  open voice cell matters, since a vowel is voiced, so a voiced completion
  (/ʕ/, /ɦ/) is nearer /a/ than a voiceless one. The point score is computed on
  fewer dimensions than any completion and need not lie inside the bounds;
  here it does.

These values are computed by `AbstractSegment.compare` with the data of this
release; `test_abstract_segment_laryngeal` in `python/tests` checks the
compatibility and the point distance against /ʕ/.

## Placeholders

CLTS lists placeholders for a consonant a source writes but does not identify:
`Ø`, with voicing (`Ø̥`, `Ø̬`) or a secondary articulation (`Øʷ`, `Øʲ`, `Øˠ`)
where the source records one. The categorical systems list them, and read
each as an abstract segment: the columns under the node its name leaves
unspecified (Place for `unspecified-place`, Manner for `unspecified-manner`,
the `voice` column for `unspecified-voice`) are unknown, and the rest are
fixed. So:

- `distance`, `distance_with_coverage` and the bundle comparison score a
  placeholder over the columns it fixes, with that coverage: `Ø̥` is at
  distance 0 from `p` and from `s`, and above 0 from `b`;
- its bounds range over every consonant it could be;
- its feature vector has `NaN` in the open columns;
- `compatible` accepts every segment it could be, and
  `compatible_graphemes` never lists a placeholder as a completion.

A placeholder inside a cluster, or a tone, is not read this way. The contrast
baseline does not sweep the placeholders, since they score zero against every
segment they could be by design.

## Open problems

- **Independent columns.** Completions are evaluated independently per column
  without feature co-occurrence constraints (e.g., that a nasal is sonorant), so
  bounds are exact over the feature space rather than over phonetically
  possible segments.
- **P-base UFT aperture features.** In `pbase-uftc`, P-base leaves `open1`
  through `open6` unspecified (`?`) for all vowels because Clements and Hume's
  aperture register depends on the number of height contrasts in a given
  language's inventory; consequently, vowel pairs that differ only in height
  (such as `e` and `i`, or `o` and `u`) score `0.0` in `pbase-uftc` with
  partial coverage.

## References

- Dinkelbach, Werner. 1967. On nonlinear fractional programming. *Management
  Science* 13(7): 492–498.
