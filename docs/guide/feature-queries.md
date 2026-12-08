# Feature queries and shared class features

Two common tasks need no dedicated function: finding the segments of a
system that match a set of feature values, and finding the feature values
that a set of segments share. Both are done with abstract segments
(`AbstractSegment` in Python, `abstract_segment()` in R; see
[../method/abstract-segments.md](../method/abstract-segments.md) for the cell
syntax), and both work in the same way for categorical and valued systems.

## Segments matching a set of feature values

Write the query as a bundle: the columns given are fixed, every column left
out is `*` (unknown, and may not apply). The graphemes of the system's table
that are completions of the bundle are the segments matching the query.

```python
>>> import merkmal
>>> query = merkmal.AbstractSegment("vocoid=-;voice=-;continuant=+", system="descriptive")
>>> matches = query.compatible_graphemes()
>>> all(g in matches for g in ["f", "s", "x", "h"]), any(g in matches for g in ["p", "v", "a"])
(True, False)
```

The same query syntax works for a valued system, with its own feature names:

```python
>>> rounded = merkmal.AbstractSegment("syllabic=+;round=+", system="phoible")
>>> all(g in rounded.compatible_graphemes() for g in ["u", "o", "y"])
True
```

`compatible_graphemes()` lists the matches nearest first and leaves out
placeholder rows (such as `Ø`), which are not segments to be displayed; to
test a single grapheme, use `query.compatible("f")`. Partial queries match
in the sense of bundles: a column given as `+` matches only `+`, so a query
for `round=+` does not return segments for which rounding does not apply.

## Feature values shared by a set of segments

`AbstractSegment.covering(...)` returns the smallest bundle whose completions
include every grapheme given: each column holds the union of their values.
The columns with a single value are the feature values the segments share,
which is the class they define:

```python
>>> cover = merkmal.AbstractSegment.covering(["t", "d", "s"])
>>> shared = {k: v for k, v in cover.cells.items()
...           if v not in ("0", "?", "*") and "|" not in v and ".." not in v}
>>> sorted(shared.items())
[('anterior', '+'), ('coronal_articulator', '+'), ('coronal_place', 'alveolar'), ('distributed', '-'), ('sonorant', '-'), ('vocoid', '-')]
```

Querying the covering bundle gives the class back, including segments of the
table that share the same values but were not in the list:

```python
>>> cover.compatible_graphemes()
['d', 's', 't', 'z']
```

As the columns of a bundle are independent, the covering bundle of segments
that differ in several columns at once also admits combinations that none of
them has (see the method document); for a list of named alternatives, use a
candidate set instead (`merkmal.CandidateSet`).
