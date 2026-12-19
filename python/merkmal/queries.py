"""Feature queries over a system's table: segments matching a set of values,
the values a set of segments share, and minimal distinguishing matrices.

The first two are thin wrappers over abstract segments (see
docs/guide/feature-queries.md); the third searches the columns of the
segments' fully specified bundles.
"""

from __future__ import annotations

from itertools import combinations
from typing import TYPE_CHECKING, NamedTuple

if TYPE_CHECKING:
    from collections.abc import Mapping

    from . import Registry

#: Above this many segments, minimal_matrix uses the greedy approximation.
MINIMAL_MATRIX_EXACT_LIMIT = 40
#: Search nodes the exact minimal_matrix may visit before it falls back.
MINIMAL_MATRIX_NODE_BUDGET = 500_000

_UNKNOWN = ("?", "*")


def _query_text(query: str | Mapping[str, str]) -> str:
    if isinstance(query, str):
        return query
    return ";".join(f"{column}={cell}" for column, cell in query.items())


def matching(
    query: str | Mapping[str, str],
    *,
    system: str | None = None,
    exact: bool = False,
    registry: Registry | None = None,
) -> list[str]:
    """The graphemes of the system's table that match a set of feature values.

    ``query`` is bundle text (``"vocoid=-;voice=-;continuant=+"``) or a
    mapping of columns to cells. Columns left out are ``*`` (unknown, and may
    not apply), so a grapheme matches when its values agree with every column
    given; with ``exact=True`` they are ``0`` instead, so a grapheme matches
    only when no other column applies to it. Graphemes come nearest first;
    placeholder rows (such as ``Ø``) are left out.

    >>> import merkmal
    >>> found = merkmal.matching({"vocoid": "-", "voice": "-", "continuant": "+"})
    >>> all(g in found for g in ["f", "s", "x"]), "p" in found
    (True, False)
    """
    from . import AbstractSegment

    text = _query_text(query)
    if exact:
        given = {item.split("=", 1)[0].strip() for item in text.split(";") if "=" in item}
        rest = [
            f"{column}=0"
            for column, _ in AbstractSegment.columns(system=system, registry=registry)
            if column not in given
        ]
        text = ";".join([t for t in [text, *rest] if t])
    return AbstractSegment(text, system=system, registry=registry).compatible_graphemes()


def _single_value(cell: str) -> bool:
    return cell not in ("", "0", *_UNKNOWN) and not any(m in cell for m in ("|", "..", "&"))


def shared_features(
    graphemes: list[str] | tuple[str, ...],
    *,
    system: str | None = None,
    registry: Registry | None = None,
) -> dict[str, str]:
    """The feature values every one of ``graphemes`` has, in column order.

    The single-valued columns of ``AbstractSegment.covering(graphemes)``:
    a column where the segments disagree, where one of them has no value
    (``0``, ``?``, ``*``), or that holds alternatives or a range is left out.

    >>> import merkmal
    >>> sorted(merkmal.shared_features(["t", "d", "s"]).items())[:3]
    [('anterior', '+'), ('coronal_articulator', '+'), ('coronal_place', 'alveolar')]
    """
    from . import AbstractSegment

    cover = AbstractSegment.covering(list(graphemes), system=system, registry=registry)
    return {column: cell for column, cell in cover.cells.items() if _single_value(cell)}


class MinimalMatrix(NamedTuple):
    """A smallest set of columns on which every distinguishable pair differs.

    ``columns`` are in the system's column order; ``table`` maps each
    grapheme to its cells in those columns. ``method`` is ``"exact"`` when
    the set is proven minimal and ``"greedy"`` when it is an approximation
    (the input exceeded the exact search's limits). ``indistinguishable``
    lists the groups of graphemes no column tells apart; such pairs are left
    out of the requirement rather than reported as an error. A group is a
    largest set whose members are pairwise indistinguishable (a maximal
    clique): with an unknown cell, "differs in no column" is not transitive
    (``0``, ``?`` and ``+`` in one column), so a grapheme can be in two
    groups, and two graphemes in no common group differ in some column of
    the table. Members are in input order, and groups ordered by their
    members' positions.
    """

    columns: tuple[str, ...]
    table: dict[str, tuple[str, ...]]
    method: str
    indistinguishable: tuple[tuple[str, ...], ...]


def _differs(x: str, y: str) -> bool:
    """Two cells of a fully specified bundle differ: different values, or a
    value against "does not apply". Unknown differs from nothing."""
    if x in _UNKNOWN or y in _UNKNOWN:
        return False
    return x != y


def _maximal_cliques(n: int, same: list[set[int]]) -> list[tuple[int, ...]]:
    """The maximal cliques of two or more vertices of the graph whose edges
    are `same`, as sorted index tuples in sorted order (Bron-Kerbosch)."""
    out: list[tuple[int, ...]] = []

    def extend(clique: list[int], candidates: set[int], excluded: set[int]) -> None:
        if not candidates and not excluded:
            if len(clique) > 1:
                out.append(tuple(sorted(clique)))
            return
        for v in sorted(candidates):
            extend([*clique, v], candidates & same[v], excluded & same[v])
            candidates = candidates - {v}
            excluded = excluded | {v}

    extend([], set(range(n)), set())
    return sorted(out)


def _greedy(masks: list[int], full: int) -> list[int]:
    chosen: list[int] = []
    covered = 0
    while covered != full:
        best = max(range(len(masks)), key=lambda i: (bin(masks[i] & ~covered).count("1"), -i))
        if masks[best] & ~covered == 0:  # pragma: no cover - full is coverable by construction
            break
        chosen.append(best)
        covered |= masks[best]
    return sorted(chosen)


def _exact(masks: list[int], full: int, upper: int, budget: int) -> list[int] | None:
    """The lexicographically first smallest cover, by iterative deepening;
    None if the search exceeds `budget` nodes."""
    n = len(masks)
    suffix = [0] * (n + 1)
    for i in range(n - 1, -1, -1):
        suffix[i] = suffix[i + 1] | masks[i]
    widest = max(bin(m).count("1") for m in masks)
    visited = 0

    def search(k: int, start: int, covered: int, chosen: list[int]) -> list[int] | None:
        nonlocal visited
        visited += 1
        if visited > budget:
            raise TimeoutError
        if covered == full:
            return list(chosen)
        left = k - len(chosen)
        missing = full & ~covered
        if left == 0 or suffix[start] & missing != missing:
            return None
        if bin(missing).count("1") > left * widest:
            return None
        for i in range(start, n):
            if suffix[i] & missing != missing:
                return None
            if masks[i] & missing == 0:
                continue
            chosen.append(i)
            found = search(k, i + 1, covered | masks[i], chosen)
            chosen.pop()
            if found is not None:
                return found
        return None

    lower = -(-bin(full).count("1") // widest)
    try:
        for k in range(lower, upper + 1):
            found = search(k, 0, 0, [])
            if found is not None:
                return found
    except TimeoutError:
        return None
    return None  # pragma: no cover - the greedy cover bounds the search


def minimal_matrix(
    graphemes: list[str] | tuple[str, ...],
    *,
    system: str | None = None,
    registry: Registry | None = None,
) -> MinimalMatrix:
    """The smallest set of columns that tells every pair of segments apart.

    Each grapheme is read as its fully specified bundle. Two segments differ
    in a column when both have a value there and the values differ (a binary
    pole, an ordinal level, a node-group label set), or when the column
    applies to one and not the other; an unknown cell (``?``) differs from
    nothing. For up to ``MINIMAL_MATRIX_EXACT_LIMIT`` segments the search is
    exact and, among the smallest sets, returns the first in column order;
    beyond it, or past ``MINIMAL_MATRIX_NODE_BUDGET`` search nodes, the set
    is greedy and ``method`` says so. Repeated graphemes count once.

    >>> import merkmal
    >>> m = merkmal.minimal_matrix(["p", "b", "m"])
    >>> m.method, len(m.columns)
    ('exact', 2)
    """
    from . import AbstractSegment

    order = list(dict.fromkeys(graphemes))
    if not order:
        raise ValueError("minimal_matrix: no graphemes")
    columns = [c for c, _ in AbstractSegment.columns(system=system, registry=registry)]
    rows = {
        g: AbstractSegment.from_grapheme(g, system=system, registry=registry).cells for g in order
    }

    pairs: list[tuple[int, int]] = []
    same: list[set[int]] = [set() for _ in order]

    column_masks = [0] * len(columns)
    for i, j in combinations(range(len(order)), 2):
        a, b = rows[order[i]], rows[order[j]]
        bit = 1 << len(pairs)
        hit = False
        for c, column in enumerate(columns):
            if _differs(a[column], b[column]):
                column_masks[c] |= bit
                hit = True
        if hit:
            pairs.append((i, j))
        else:
            same[i].add(j)
            same[j].add(i)

    indistinguishable = tuple(
        tuple(order[i] for i in clique) for clique in _maximal_cliques(len(order), same)
    )

    full = (1 << len(pairs)) - 1
    # Columns that tell nothing apart, and later duplicates of a column, can
    # never be in the first smallest set in column order.
    candidates: list[int] = []
    seen: set[int] = set()
    for c, mask in enumerate(column_masks):
        if mask and mask not in seen:
            seen.add(mask)
            candidates.append(c)
    masks = [column_masks[c] for c in candidates]

    if full == 0:
        chosen: list[int] = []
        method = "exact"
    else:
        greedy = _greedy(masks, full)
        found = None
        if len(order) <= MINIMAL_MATRIX_EXACT_LIMIT:
            found = _exact(masks, full, len(greedy), MINIMAL_MATRIX_NODE_BUDGET)
        chosen, method = (found, "exact") if found is not None else (greedy, "greedy")

    names = tuple(columns[candidates[i]] for i in chosen)
    table = {g: tuple(rows[g][c] for c in names) for g in order}
    return MinimalMatrix(names, table, method, indistinguishable)
