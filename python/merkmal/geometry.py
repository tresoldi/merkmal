"""Experimental scoring of feature sets under a geometry loaded from JSON.

The native library compiles in one geometry. This module scores feature sets
that a system has already resolved under an alternative geometry, in Python;
the native ``distance`` never uses such a geometry.
"""

from __future__ import annotations

import hashlib
import json
from collections.abc import Iterable  # noqa: TC003
from dataclasses import dataclass
from pathlib import Path
from typing import Any


class GeometryError(ValueError):
    """A geometry is malformed or cannot score the requested features."""


@dataclass(frozen=True)
class _Leaf:
    feature: str
    parent: str
    weight: float
    negative: str


class Geometry:
    """A validated geometry and a scorer for feature sets under it.

    ``name`` and ``version`` come from the data; ``digest`` is the SHA-256 of
    its canonical JSON serialization (``payload``). The constructor raises
    ``GeometryError`` for data that is not a valid schema-version-1 geometry.
    """

    def __init__(self, data: dict[str, Any], *, source: str = "<mapping>") -> None:
        self.data = data
        self.source = source
        self.name = str(data.get("name", ""))
        self.version = str(data.get("version", ""))
        if data.get("schema_version") != 1 or not self.name or not self.version:
            raise GeometryError(f"{source}: schema_version, name, and version are required")
        self._nodes: set[str] = set()
        self._depths: dict[str, int] = {}
        self._parents: dict[str, str] = {}
        self._leaves: list[_Leaf] = []
        self._walk(data.get("tree"), parent=None, depth=0)
        if not self._leaves:
            raise GeometryError(f"{source}: geometry has no leaves")
        self._feature_to_node = dict(data.get("feature_to_node", {}))
        self._scales = tuple(data.get("ordinal_scales", ()))
        self._validate_scales()
        self._presets = dict(data.get("weight_presets", {}))
        self._validate_presets()
        self._leaf_features = frozenset(
            feature
            for leaf in self._leaves
            for feature in (leaf.feature, leaf.negative)
            if feature
        )
        self._scale_features = frozenset(
            level for scale in self._scales for level in scale["levels"]
        )
        self.payload = json.dumps(data, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
        self.digest = hashlib.sha256(self.payload.encode("utf-8")).hexdigest()

    @classmethod
    def from_path(cls, path: str | Path) -> Geometry:
        """Read a geometry from a UTF-8 JSON file."""
        location = Path(path)
        return cls(json.loads(location.read_text(encoding="utf-8")), source=str(location))

    def _walk(self, node: Any, *, parent: str | None, depth: int) -> None:
        if not isinstance(node, dict) or not isinstance(node.get("name"), str):
            raise GeometryError(f"{self.source}: every tree node needs a name")
        name = node["name"]
        if name in self._nodes:
            raise GeometryError(f"{self.source}: duplicate geometry node {name!r}")
        self._nodes.add(name)
        children = node.get("children")
        if children is not None:
            if not isinstance(children, list):
                raise GeometryError(f"{self.source}: children for {name!r} must be a list")
            self._depths[name] = depth + 1
            self._parents[name] = parent or ""
            for child in children:
                self._walk(child, parent=name, depth=depth + 1)
            return
        positive = node.get("positive")
        if not isinstance(positive, str) or not positive:
            raise GeometryError(f"{self.source}: leaf {name!r} needs positive")
        self._leaves.append(
            _Leaf(
                positive,
                parent or "",
                float(node.get("weight", 1.0 / max(depth, 1))),
                str(node.get("negative", "")),
            )
        )

    def _validate_scales(self) -> None:
        seen: set[str] = set()
        for scale in self._scales:
            name = scale.get("name")
            levels = scale.get("levels")
            if (
                not isinstance(name, str)
                or name in seen
                or not isinstance(levels, list)
                or len(levels) < 2
            ):
                raise GeometryError(f"{self.source}: malformed ordinal scale")
            if len(set(levels)) != len(levels) or scale.get("node") not in self._nodes:
                raise GeometryError(f"{self.source}: invalid ordinal scale {name!r}")
            default_level = scale.get("default_level")
            if default_level is not None and (
                isinstance(default_level, bool)
                or not isinstance(default_level, int)
                or not (0 <= default_level < len(levels))
            ):
                raise GeometryError(f"{self.source}: invalid default_level in scale {name!r}")
            seen.add(name)

    def _validate_presets(self) -> None:
        for name, value in self._presets.items():
            if value == "__flat__":
                continue
            if not isinstance(value, dict):
                raise GeometryError(f"{self.source}: preset {name!r} must be a mapping")
            for node, weight in value.items():
                if node not in self._nodes or not isinstance(weight, (int, float)) or weight < 0:
                    raise GeometryError(f"{self.source}: invalid weight in preset {name!r}")

    def _resolve_preset(self, preset: str | None) -> dict[str, Any] | str | None:
        if preset is None:
            return None
        if preset not in self._presets:
            raise GeometryError(f"{self.source}: unknown weight preset {preset!r}")
        value: dict[str, Any] | str = self._presets[preset]
        return value

    def _dimension_weight(
        self, node: str, base_weight: float, preset_value: dict[str, Any] | str | None
    ) -> float:
        if preset_value == "__flat__":
            return 1.0
        if preset_value is None:
            return base_weight
        assert isinstance(preset_value, dict)
        weight = base_weight
        current = node
        while current:
            weight *= float(preset_value.get(current, 1.0))
            current = self._parents.get(current, "")
        return weight

    def distance(
        self, features_a: Iterable[str], features_b: Iterable[str], *, preset: str | None = None
    ) -> float:
        """Return the weighted mean difference of two feature sets, in ``[0, 1]``.

        Mirrors the native leaf scorer (``mk_score_leaf``): dimensions neither
        set touches are skipped; binary leaves contribute 1.0 when opposite and
        0.5 when only one side sets a pole, while unary leaves contribute 1.0
        when present on one side only; non-leaf, non-scale ``feature_to_node``
        labels are grouped once per node at ``1 / depth``; ordinal scales use
        ``default_level`` when one side marks a level and the other leaves the
        scale unmarked; and ``preset`` resolves ancestor node weights up to the
        root (or sets every active dimension's weight to 1.0 for ``__flat__``).
        Raises ``GeometryError`` if ``preset`` is unknown. Returns 0.0 when no
        active dimension has non-zero weight.
        """
        preset_value = self._resolve_preset(preset)
        a, b = set(features_a), set(features_b)
        total = difference = 0.0
        for leaf in self._leaves:
            a_pos = bool(leaf.feature) and leaf.feature in a
            a_neg = bool(leaf.negative) and leaf.negative in a
            b_pos = bool(leaf.feature) and leaf.feature in b
            b_neg = bool(leaf.negative) and leaf.negative in b
            if not a_pos and not a_neg and not b_pos and not b_neg:
                continue
            weight = self._dimension_weight(leaf.parent, leaf.weight, preset_value)
            a_val = 1.0 if a_pos else (-1.0 if a_neg else 0.0)
            b_val = 1.0 if b_pos else (-1.0 if b_neg else 0.0)
            divisor = 2.0 if leaf.negative else 1.0
            total += weight
            difference += weight * abs(a_val - b_val) / divisor

        groups: dict[str, bool] = {}
        for feature in a | b:
            if feature in self._leaf_features or feature in self._scale_features:
                continue
            node = self._feature_to_node.get(feature)
            if node is None:
                continue
            groups[node] = groups.get(node, False) or ((feature in a) != (feature in b))
        for node, differs in groups.items():
            weight = self._dimension_weight(
                node, 1.0 / float(self._depths.get(node, 2)), preset_value
            )
            total += weight
            if differs:
                difference += weight

        for scale in self._scales:
            levels = scale["levels"]
            marked_a = next((i for i, x in enumerate(levels) if x in a), None)
            marked_b = next((i for i, x in enumerate(levels) if x in b), None)
            if marked_a is None and marked_b is None:
                continue
            default_level = scale.get("default_level")
            ia = marked_a if marked_a is not None else default_level
            ib = marked_b if marked_b is not None else default_level
            if ia is None or ib is None:
                continue
            weight = self._dimension_weight(
                scale["node"], float(scale.get("weight", 1.0)), preset_value
            )
            total += weight
            difference += weight * abs(ia - ib) / (len(levels) - 1)

        return difference / total if total > 0.0 else 0.0
