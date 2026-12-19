# Feature queries and shared class features

Three common tasks: finding the segments of a system that match a set of
feature values, finding the feature values that a set of segments share, and
finding the fewest features that tell a set of segments apart. Each is one
function of the C library (`mk_system_matching`, `mk_system_shared_features`,
`mk_minimal_matrix_new`; see [c-api.md](c-api.md), Feature queries), and
Python and R call it under one name (`matching`, `shared_features`,
`minimal_matrix`), as the browser demonstration does, so all three give the
same answers. The first two are defined through abstract segments
(`AbstractSegment` in Python, `abstract_segment()` in R; see
[../method/abstract-segments.md](../method/abstract-segments.md) for the cell
syntax), and this guide shows both the query and the bundle it amounts to. All
three work in the same way for categorical and valued systems.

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

`merkmal.matching` does the same, and also takes a mapping:

```python
>>> merkmal.matching({"vocoid": "-", "voice": "-", "continuant": "+"}) == matches
True
```

With `exact=True`, the columns left out are `0` instead of `*`, so that a
segment matches only when no other column applies to it.

Blanks around names, cells, `=` and `;` are ignored, and a column given twice
is an error rather than the last value winning; an error names the column or
cell that failed:

```python
>>> merkmal.matching(" vocoid = - ; voice = - ") == merkmal.matching("vocoid=-;voice=-")
True
>>> merkmal.matching("voice=+;voice=-")
Traceback (most recent call last):
  ...
merkmal.ParseError: matching: column 'voice' given twice
```

The same query syntax works for a valued system, with its own feature names:

```python
>>> rounded = merkmal.AbstractSegment("syllabic=+;round=+", system="phoible")
>>> all(g in rounded.compatible_graphemes() for g in ["u", "o", "y"])
True
```

`matching` and `compatible_graphemes()` leave out placeholder rows (such as
`Ø`) and tones, which are not segments to be displayed; to test a single
grapheme, use `query.compatible("f")`. Partial queries match in the sense of
bundles: a column given as `+` matches only `+`, so a query for `round=+`
does not return segments for which rounding does not apply.

The matches of `matching`, and of a bundle written as text, come in the order
of the system's table. A bundle made from a segment remembers it as its
*anchor*, and lists the matches by their dissimilarity to it (ties in table
order), so that a segment edited into a class shows its nearest relatives
first; `anchor=` names other segments, and a list of them ranks by the mean
dissimilarity:

```python
>>> voiced = merkmal.AbstractSegment("voice=+;vocoid=-")
>>> voiced.compatible_graphemes(anchor="p")[:3]
['b', 'b̪', 'g']
>>> p = merkmal.AbstractSegment.from_grapheme("p")
>>> p.with_cells(voice="+", labial_place="*").compatible_graphemes()
['b', 'b̪']
```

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

`merkmal.shared_features` returns the same dictionary:

```python
>>> merkmal.shared_features(["t", "d", "s"]) == shared
True
```

Querying the covering bundle gives the class back, including segments of the
table that share the same values but were not in the list; it is anchored on
its members, so the segments nearest them on average come first:

```python
>>> cover.compatible_graphemes()
['t', 'd', 's', 'z']
```

As the columns of a bundle are independent, the covering bundle of segments
that differ in several columns at once also admits combinations that none of
them has (see the method document); for a list of named alternatives, use a
candidate set instead (`merkmal.CandidateSet`).

## Minimal distinguishing matrices

`merkmal.minimal_matrix` returns a smallest set of columns on which every
pair of the given segments differs, with each segment's cells in those
columns:

```python
>>> m = merkmal.minimal_matrix(["p", "b", "m", "f"])
>>> m.columns, m.method
(('voice', 'Manner'), 'exact')
>>> m.table
{'p': ('-', 'stop'), 'b': ('+', 'stop'), 'm': ('+', '0'), 'f': ('-', 'fricative')}
```

In `descriptive`, the manner node group does not apply to `m`, and that sets
it apart from `b`. The same segments in `distinctive` need three binary
features:

```python
>>> merkmal.minimal_matrix(["p", "b", "m", "f"], system="distinctive").columns
('voice', 'sonorant', 'continuant')
```

Two segments differ in a column when both have a value there and the values
differ (a binary pole, an ordinal level, a node-group label set), or when the
column applies to one of them and not the other; an unknown cell (`?`)
differs from nothing. These are the atoms of `NaturalClasses`. For up to
`merkmal.queries.MINIMAL_MATRIX_EXACT_LIMIT` segments (40) the search is exact,
and among the smallest sets it returns the first in the system's column
order; beyond that, or when the search exceeds its node budget, the set is a
greedy approximation and `method` is `"greedy"`. Pairs that differ in no
column are left out of the requirement, and `indistinguishable` lists the
largest groups whose members are pairwise such pairs (maximal cliques, in
input order). With an unknown cell, "differs in no column" is not
transitive: in PHOIBLE, `N`, `ɹ̪̹̩` and `R` have `anterior` `0`, `?` and `+`,
so the groups are `(N, ɹ̪̹̩)` and `(ɹ̪̹̩, R)`, and the table separates `N` from
`R`. The result is a set of features sufficient for the given
segments, not a contrastive hierarchy, in which the order of the features
matters.
