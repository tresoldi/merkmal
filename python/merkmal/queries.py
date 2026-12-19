"""Feature queries over a system's table: segments matching a set of values,
the values a set of segments share, and minimal distinguishing matrices.

Each is one call to the C library (``mk_system_matching``,
``mk_system_shared_features``, ``mk_minimal_matrix_new``); see
docs/guide/feature-queries.md.
"""

from __future__ import annotations

from typing import TYPE_CHECKING, NamedTuple

from . import _native

if TYPE_CHECKING:
    from collections.abc import Mapping, Sequence

    from . import Registry

#: Up to this many distinct segments, minimal_matrix searches exactly
#: (``MK_MINIMAL_MATRIX_EXACT_LIMIT``; fixed by the C library).
MINIMAL_MATRIX_EXACT_LIMIT: int = _native.MINIMAL_MATRIX_EXACT_LIMIT
#: Search nodes the exact minimal_matrix may visit before it falls back to
#: the greedy cover (``MK_MINIMAL_MATRIX_NODE_BUDGET``; fixed by the C library).
MINIMAL_MATRIX_NODE_BUDGET: int = _native.MINIMAL_MATRIX_NODE_BUDGET


def _query_text(query: str | Mapping[str, str]) -> str:
    if isinstance(query, str):
        return query
    return ";".join(f"{column}={cell}" for column, cell in query.items())


def _handle(registry: Registry | None) -> object:
    return None if registry is None else registry._handle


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
    only when no other column applies to it. Graphemes come in the order of
    the system's table; placeholder rows (such as ``Ø``) and tones are left
    out.

    >>> import merkmal
    >>> found = merkmal.matching({"vocoid": "-", "voice": "-", "continuant": "+"})
    >>> all(g in found for g in ["f", "s", "x"]), "p" in found
    (True, False)
    """
    from . import DEFAULT_SYSTEM, ParseError, _bundle_parse_failure

    text = _query_text(query)
    name = system or DEFAULT_SYSTEM
    try:
        return _native.matching(text, system=name, exact=exact, registry=_handle(registry))
    except ParseError as err:
        raise ParseError(_bundle_parse_failure(text, name, _handle(registry)) or str(err)) from err


def shared_features(
    graphemes: Sequence[str],
    *,
    system: str | None = None,
    registry: Registry | None = None,
) -> dict[str, str]:
    """The feature values every one of ``graphemes`` has, in column order.

    The single-valued cells of ``AbstractSegment.covering(graphemes)``:
    a column where the segments disagree, where one of them has no value
    (``0``, ``?``, ``*``), or that holds alternatives or a range is left out.

    >>> import merkmal
    >>> sorted(merkmal.shared_features(["t", "d", "s"]).items())[:3]
    [('anterior', '+'), ('coronal_articulator', '+'), ('coronal_place', 'alveolar')]
    """
    return dict(
        _native.shared_features(list(graphemes), system=system, registry=_handle(registry))
    )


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


def minimal_matrix(
    graphemes: Sequence[str],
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
    segments, columns, rows, method, groups = _native.minimal_matrix(
        list(graphemes), system=system, registry=_handle(registry)
    )
    return MinimalMatrix(columns, dict(zip(segments, rows, strict=True)), method, tuple(groups))
