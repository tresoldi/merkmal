"""Python interface to the merkmal C library.

Most functions are the C API's, called through the native extension. Unless a
docstring says otherwise, they take ``system=None`` for the default system
(``DEFAULT_SYSTEM``), raise ``KeyError`` for an unknown system, ``ValueError``
for a grapheme the system cannot resolve (``ParseError``, a subclass of both
``ValueError`` and ``NativeError``, for a malformed one such as ``a¹²³⁴``),
``NotImplementedError`` where the system does not support the operation, and
``NativeError`` for any other failure of the C library.
"""

from __future__ import annotations

import hashlib
import json
import re
from collections.abc import Iterator, Mapping, Sequence
from pathlib import Path  # noqa: TC003
from typing import Any, NamedTuple

from .geometry import Geometry, GeometryError

__version__ = "0.23.0"

try:
    from merkmal import _native as _native
except ImportError as exc:  # pragma: no cover - exercised before extension build
    raise ImportError(
        "merkmal requires its native C extension. Install the package from a built "
        "wheel or run `python -m pip install -e .` from the repository root."
    ) from exc

NativeError = _native.NativeError
ParseError = _native.ParseError
# Raised for CLDF/CLTS markup (`<?>`, `<<...>>`, boundary markers), which is
# not a sound and must not resolve. A ValueError subclass, so code that catches
# ValueError also catches it; catching this one alone skips the source's own
# marked gaps without also skipping segments the library cannot resolve.
SourceMarkerError = _native.SourceMarkerError
# The Unicode version of the compiled-in NFC/NFD tables. Every build of one
# commit normalizes identically. A cache of merkmal output should be keyed on
# the system's semantic fingerprint (system_fingerprint), which identifies the
# data and policies behind a result; the package version does not.
UNICODE_VERSION: str = _native.UNICODE_VERSION
# The built-in data this build carries: "full", or "cc-by" for a build made
# with MERKMAL_DATA_PROFILE=cc-by, which omits the PHOIBLE and P-base tables
# because of their share-alike and non-commercial terms. See NOTICE.
DATA_PROFILE: str = _native.DATA_PROFILE
# The system every call uses when it names none.
DEFAULT_SYSTEM: str = _native.DEFAULT_SYSTEM
diagnose = _native.diagnose


def reading(grapheme: str, *, system: str | None = None) -> dict[str, Any]:
    """Return how ``grapheme`` was read in ``system``.

    A dict with ``status`` and ``ok`` (as ``diagnose``), ``path`` (how it
    resolved: ``"inventory"``, ``"tie-stripped"``, ``"affricate-retracted"``
    for attested rows; ``"diacritics"``, ``"vowel-cluster"``, ``"complex"``,
    ``"consonant-cluster"``, ``"tone"`` for synthesized readings; ``"none"``
    for a refusal), ``read_as`` (the spelling looked up), ``steps`` (each
    transformation as ``"kind: description"``) and ``kinds`` (the kinds that
    occur among them: ``"encoding"``, ``"alias"``, ``"policy"``,
    ``"projection"``).
    """
    return _native.reading(grapheme, system=system)
distance = _native.distance


class Comparison(NamedTuple):
    """A dissimilarity with the evidence needed to interpret it.

    ``coverage`` is the share, in ``[0, 1]``, of the system's declared
    dimensions that the score compared. ``comparability`` is
    ``"ok"``; ``"cross-tier"`` when one argument is a tone and the other a
    segment, in which case ``score`` is the geometry's declared cross-tier
    cost, not a measurement, and ``coverage`` is 0.0; or
    ``"no-shared-dimension"`` when no dimension has a value in both, in which
    case a score of 0.0 means "nothing to compare", not "identical".
    """

    score: float
    coverage: float
    comparability: str


def distance_with_coverage(
    a: str,
    b: str,
    system: str | None = None,
    node_weights: str | None = None,
) -> Comparison:
    """Return the dissimilarity of two graphemes with its coverage.

    Parameters
    ----------
    a, b : str
        IPA graphemes to compare.
    system : str or None, optional
        Feature system name (defaults to ``DEFAULT_SYSTEM``).
    node_weights : str or None, optional
        Weight preset name, or ``None`` for default weights.

    Returns
    -------
    Comparison
        ``Comparison(score, coverage, comparability)``. The library sets no
        coverage threshold; see ``Comparison``.
    """
    return Comparison(
        *_native.distance_with_coverage(a, b, system=system, node_weights=node_weights)
    )


MISSING_POLICIES: tuple[str, ...] = ("system", "joint", "half", "full")
CELL_POLICIES: tuple[str, ...] = ("skip", "half", "full")


class SegmentComparison(NamedTuple):
    """A distance with the terms and dimension counts it rests on.

    ``distance`` is ``numerator / denominator`` for a pair of single segments.
    The counts: ``dimensions_declared`` are the dimensions the system's scorer
    can read; ``dimensions_either`` those with a value on at least one side;
    ``dimensions_both`` those with a value on both; ``dimensions_compared``
    those that entered the denominator, which depends on ``missing``.
    ``joint_specification`` is ``dimensions_both / dimensions_either``: how
    much of what the two segments specify is specified by both.
    ``coverage`` and ``comparability`` are those of ``distance_with_coverage``.
    ``composite`` is True for a cluster, a cross-tier pair or an abstract
    segment, whose score combines several comparisons; its terms and counts
    are then 0.
    """

    distance: float
    numerator: float
    denominator: float
    dimensions_declared: int
    dimensions_either: int
    dimensions_both: int
    dimensions_compared: int
    joint_specification: float
    coverage: float
    comparability: str
    composite: bool


def compare(
    a: str,
    b: str,
    *,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> SegmentComparison:
    """Return the distance of two graphemes with its terms and counts.

    ``missing`` sets how a dimension with a value on one side only is scored:
    ``"system"`` (the default, the system's own rule: half the weight of a
    binary dimension, the full weight of a privative one or a node group in
    the categorical systems, not compared in the valued ones), ``"joint"``
    (not compared), ``"half"`` or ``"full"`` (half or all of its weight).

    ``unknown`` and ``inapplicable`` refine it by why the other side has no
    value, each ``"skip"``, ``"half"`` or ``"full"``; None follows
    ``missing``. Unknown is a valued system's ``?`` or ``.``; inapplicable
    its ``0``, and in a categorical system any dimension one segment leaves
    unset. Two cells of the same kind are never compared.
    """
    return SegmentComparison(
        *_native.compare(
            a,
            b,
            system=system,
            node_weights=node_weights,
            missing=missing,
            unknown=unknown,
            inapplicable=inapplicable,
        )
    )


def distance_matrix(
    segments: Sequence[str],
    other: Sequence[str] | None = None,
    *,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> list[list[float]]:
    """Return the distance of every segment to every other, as a list of rows.

    Row ``i``, column ``j`` is ``distance(segments[i], other[j])`` under the
    same options, or ``distance(segments[i], segments[j])`` when ``other`` is
    None (a symmetric matrix). Each grapheme is resolved once and the pairs
    are scored in C without holding the GIL, so this is much faster than a
    loop over ``distance``. A grapheme the system cannot read raises, naming
    it; a pair the system refuses to score (two different tones of a valued
    system, which ``distance`` raises on) is ``nan``.

    The rows are plain lists; ``numpy.array(result)`` makes an array.
    """
    return _native.distance_matrix(
        segments,
        other,
        system=system,
        node_weights=node_weights,
        missing=missing,
        unknown=unknown,
        inapplicable=inapplicable,
    )


def _fixed_space_distance_from_vectors(
    left: tuple[float, ...], right: tuple[float, ...], labels: tuple[str, ...]
) -> float:
    if len(left) != len(right):
        raise ValueError("feature vectors have different widths")
    if "components" in labels:
        parts = labels.index("components")
        if left[parts] == 0.0 and right[parts] == 0.0:
            left, right = left[:parts], right[:parts]
    return float(sum(abs(x - y) for x, y in zip(left, right, strict=True)) / len(left))


def fixed_space_distance(a: str, b: str, *, system: str | None = None) -> float:
    """Return the mean absolute difference of two graphemes' feature vectors.

    The vectors are those of ``feature_vector``. The mean is over the segment
    columns, and also over the cluster columns (``components`` and the part
    blocks) when either grapheme is a synthesized cluster, so the value for two
    segments does not depend on the width the cluster columns add. A ``0``
    cell ("does not apply") counts as a value like any other, so this is not
    the pairwise-complete score of ``distance_with_coverage``; a ``NaN`` cell
    (a valued system's unknown) makes the result ``NaN``.
    """
    return _fixed_space_distance_from_vectors(
        feature_vector(a, system=system),
        feature_vector(b, system=system),
        vector_labels(system=system),
    )


# A name that states the scorer's pairwise-complete semantics, so that the
# coverage-normalized score is not mistaken for a fixed-space metric. An
# alias, not a separate calculation.
compatibility_dissimilarity = distance_with_coverage
feature_vector = _native.feature_vector
vector_labels = _native.vector_labels
feature_distance = _native.feature_distance
get_features = _native.get_features
inventory = _native.inventory
is_segment = _native.is_segment
list_systems = _native.list_systems
merge_tone_digits = _native.merge_tone_digits
normalize = _native.normalize
ascii_chao_digits = _native.ascii_chao_digits
segment_ipa = _native.segment_ipa
segment_ipa_merged = _native.segment_ipa_merged
sound_distance = _native.sound_distance
system_segment_ipa = _native.system_segment_ipa
system_fingerprint = _native.system_fingerprint
split_tone = _native.split_tone


def load_geometry(path: str | Path) -> Geometry:
    """Load and validate a JSON geometry for experimental feature scoring.

    Raises ``OSError`` if the file cannot be read, ``json.JSONDecodeError``
    if it is not JSON, and ``GeometryError`` if it is not a valid geometry.
    """
    return Geometry.from_path(path)


def geometry_distance(
    a: str,
    b: str,
    *,
    geometry: Geometry,
    system: str | None = None,
    preset: str | None = None,
) -> float:
    """Return the distance of two graphemes under a loaded geometry.

    The feature sets come from ``system``; ``preset`` names one of the
    geometry's weight presets (``None``: no preset, every node weighted 1).
    Raises ``GeometryError`` for an unknown preset.
    """
    return float(
        geometry.distance(
            get_features(a, system=system),
            get_features(b, system=system),
            preset=preset,
        )
    )


def _operation_fingerprint_from_payload(
    system_payload: str,
    *,
    node_weights: str | None = None,
    tokenization_policy: str = "default",
    tone_policy: str = "default",
    comparison_policy: str = "default",
    missingness_policy: str = "default",
    options: dict[str, Any] | None = None,
) -> tuple[str, str]:
    operation = {
        "system_payload": system_payload,
        "node_weights": node_weights,
        "tokenization_policy": tokenization_policy,
        "tone_policy": tone_policy,
        "comparison_policy": comparison_policy,
        "missingness_policy": missingness_policy,
        "options": options or {},
    }
    payload = (
        "schema=merkmal-operation-fingerprint-v1\n"
        + json.dumps(operation, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
        + "\n"
    )
    return payload, hashlib.sha256(payload.encode("utf-8")).hexdigest()


def operation_fingerprint(
    *,
    system: str | None = None,
    geometry: Geometry | None = None,
    node_weights: str | None = None,
    tokenization_policy: str = "default",
    tone_policy: str = "default",
    comparison_policy: str = "default",
    missingness_policy: str = "default",
    **options: Any,
) -> tuple[str, str]:
    """Return a canonical payload and its SHA-256 for one operation.

    The payload combines the system's semantic fingerprint with the
    caller-selected settings (geometry, node weights, policies and any extra
    keyword options), so that cached distances and analyses record exactly the
    settings that produced them. Extra options must be JSON-serializable and
    are serialized with sorted keys.
    """
    system_payload, _ = system_fingerprint(system=system)
    if geometry is not None:
        options = {
            **options,
            "geometry": {
                "name": geometry.name,
                "version": geometry.version,
                "sha256": geometry.digest,
            },
        }
    return _operation_fingerprint_from_payload(
        system_payload,
        node_weights=node_weights,
        tokenization_policy=tokenization_policy,
        tone_policy=tone_policy,
        comparison_policy=comparison_policy,
        missingness_policy=missingness_policy,
        options=options,
    )


class Registry:
    """A set of systems: the built-in ones and caller-supplied runtime models.

    The native registry lives as long as this object. Each method is the
    module-level function of the same name, applied to this registry instead
    of the shared default one, with the same exceptions. ``system=None`` means
    ``DEFAULT_SYSTEM``.
    """

    def __init__(self) -> None:
        """Create a registry containing the built-in systems."""
        self._handle = _native.registry_new()
        self._manifests: dict[str, dict[str, Any]] = {}

    def add_model_text(
        self, model_text: str, *, manifest: Mapping[str, Any] | None = None
    ) -> None:
        """Register a model given in the runtime model format.

        ``manifest``, if given, is metadata recorded with the model and
        included in ``operation_fingerprint``: a mapping with at least
        ``name`` (equal to the model's ``@model`` name), ``version``,
        ``source``, ``interpretation`` and ``license``, serializable as JSON.
        Raises ``ParseError`` (a ``NativeError``) for a model that does not parse,
        ``ValueError`` for a name already registered or for an incomplete or
        mismatched manifest, and ``TypeError`` if ``manifest`` is not a
        JSON-serializable mapping. Manifest validation runs before native
        registration, so a rejected manifest never leaves the model registered.
        """
        serialized_manifest: dict[str, Any] | None = None
        if manifest is not None:
            if not isinstance(manifest, Mapping):
                raise TypeError("manifest must be a mapping")
            required = {"name", "version", "source", "interpretation", "license"}
            missing = sorted(required - set(manifest))
            if missing:
                raise ValueError("manifest missing required fields: " + ", ".join(missing))
            if isinstance(model_text, str):
                match = re.search(r"(?m)^[ \t]*@model[ \t]+(\S+)[ \t]*(?:#.*)?$", model_text)
                if match is not None and manifest["name"] != match.group(1):
                    raise ValueError("manifest name must match @model")
            serialized_manifest = json.loads(
                json.dumps(dict(manifest), ensure_ascii=False, sort_keys=True)
            )
        registered_name = _native.add_model_text(model_text, registry=self._handle)
        if serialized_manifest is not None:
            if serialized_manifest["name"] != registered_name:
                raise ValueError("manifest name must match @model")
            self._manifests[str(serialized_manifest["name"])] = serialized_manifest

    def list_systems(self) -> list[str]:
        """Return the names of built-in and registered systems."""
        return _native.list_systems(registry=self._handle)

    def inventory(self, *, system: str | None = None) -> list[str]:
        """Return the listed graphemes of ``system``, in inventory order."""
        return _native.inventory(system=system, registry=self._handle)

    def get_features(self, grapheme: str, *, system: str | None = None) -> frozenset[str]:
        """Return the feature set for ``grapheme`` in ``system``."""
        return _native.get_features(grapheme, system=system, registry=self._handle)

    def is_segment(self, grapheme: str, *, system: str | None = None) -> bool:
        """Return whether ``grapheme`` is a valid segment in ``system``."""
        return _native.is_segment(grapheme, system=system, registry=self._handle)

    def diagnose(self, grapheme: str, *, system: str | None = None) -> dict[str, Any]:
        """Return the resolution diagnosis for ``grapheme`` in ``system``."""
        return _native.diagnose(grapheme, system=system, registry=self._handle)

    def reading(self, grapheme: str, *, system: str | None = None) -> dict[str, Any]:
        """Return how ``grapheme`` was read in ``system``; see ``merkmal.reading``."""
        return _native.reading(grapheme, system=system, registry=self._handle)

    def distance(
        self,
        a: str,
        b: str,
        *,
        system: str | None = None,
        node_weights: str | None = None,
        missing: str | None = None,
        unknown: str | None = None,
        inapplicable: str | None = None,
    ) -> float:
        """Return the geometry-weighted distance between two graphemes."""
        return _native.distance(
            a,
            b,
            system=system,
            node_weights=node_weights,
            missing=missing,
            unknown=unknown,
            inapplicable=inapplicable,
            registry=self._handle,
        )

    def compare(
        self,
        a: str,
        b: str,
        *,
        system: str | None = None,
        node_weights: str | None = None,
        missing: str | None = None,
        unknown: str | None = None,
        inapplicable: str | None = None,
    ) -> SegmentComparison:
        """Return the distance of two graphemes with its terms and counts."""
        return SegmentComparison(
            *_native.compare(
                a,
                b,
                system=system,
                node_weights=node_weights,
                missing=missing,
                unknown=unknown,
                inapplicable=inapplicable,
                registry=self._handle,
            )
        )

    def distance_matrix(
        self,
        segments: Sequence[str],
        other: Sequence[str] | None = None,
        *,
        system: str | None = None,
        node_weights: str | None = None,
        missing: str | None = None,
        unknown: str | None = None,
        inapplicable: str | None = None,
    ) -> list[list[float]]:
        """Return the distance of every segment to every other; see ``merkmal.distance_matrix``."""
        return _native.distance_matrix(
            segments,
            other,
            system=system,
            node_weights=node_weights,
            missing=missing,
            unknown=unknown,
            inapplicable=inapplicable,
            registry=self._handle,
        )

    def distance_with_coverage(
        self,
        a: str,
        b: str,
        *,
        system: str | None = None,
        node_weights: str | None = None,
    ) -> Comparison:
        """Return the dissimilarity of two graphemes with its coverage."""
        return Comparison(
            *_native.distance_with_coverage(
                a, b, system=system, node_weights=node_weights, registry=self._handle
            )
        )

    compatibility_dissimilarity = distance_with_coverage

    def feature_vector(self, grapheme: str, *, system: str | None = None) -> tuple[float, ...]:
        """Return the fixed-width numeric vector for ``grapheme`` in ``system``."""
        return _native.feature_vector(grapheme, system=system, registry=self._handle)

    def vector_labels(self, *, system: str | None = None) -> tuple[str, ...]:
        """Return the column names of ``feature_vector`` for ``system``."""
        return _native.vector_labels(system=system, registry=self._handle)

    def fixed_space_distance(self, a: str, b: str, *, system: str | None = None) -> float:
        """Return the mean absolute difference of two graphemes' feature vectors."""
        return _fixed_space_distance_from_vectors(
            self.feature_vector(a, system=system),
            self.feature_vector(b, system=system),
            self.vector_labels(system=system),
        )

    def system_segment_ipa(self, ipa: str, *, system: str | None = None) -> list[str]:
        """Segment ``ipa`` by longest match against ``system``'s inventory."""
        return _native.system_segment_ipa(ipa, system=system, registry=self._handle)

    def system_fingerprint(self, *, system: str | None = None) -> tuple[str, str]:
        """Return the canonical semantic payload and SHA-256 for ``system``."""
        return _native.system_fingerprint(system=system, registry=self._handle)

    def operation_fingerprint(
        self,
        *,
        system: str | None = None,
        geometry: Geometry | None = None,
        node_weights: str | None = None,
        tokenization_policy: str = "default",
        tone_policy: str = "default",
        comparison_policy: str = "default",
        missingness_policy: str = "default",
        **options: Any,
    ) -> tuple[str, str]:
        """As the module-level ``operation_fingerprint``, for this registry.

        The manifest of a registered model, if one was given, is part of the
        payload.
        """
        payload, _ = self.system_fingerprint(system=system)
        if system is not None and system in self._manifests:
            options = {**options, "model_manifest": self._manifests[system]}
        if geometry is not None:
            options = {
                **options,
                "geometry": {
                    "name": geometry.name,
                    "version": geometry.version,
                    "sha256": geometry.digest,
                },
            }
        return _operation_fingerprint_from_payload(
            payload,
            node_weights=node_weights,
            tokenization_policy=tokenization_policy,
            tone_policy=tone_policy,
            comparison_policy=comparison_policy,
            missingness_policy=missingness_policy,
            options=options,
        )

    def model_manifest(self, *, system: str) -> dict[str, Any] | None:
        """Return a copy of the manifest given for ``system``, or ``None``."""
        manifest = self._manifests.get(system)
        return None if manifest is None else json.loads(json.dumps(manifest))


class BundleComparison(NamedTuple):
    """The comparison of two abstract segments.

    ``distance`` and ``coverage`` are the point values; ``minimum`` and
    ``maximum`` are the exact extremes of the distance over every completion
    of the unspecified cells. ``why`` is ``"ok"``, ``"cross-tier"`` or
    ``"no-shared-dimension"``, with the meanings given for ``Comparison``.
    """

    distance: float
    coverage: float
    minimum: float
    maximum: float
    why: str


def _bundle_parse_failure(text: str, system: str, handle: Any) -> str | None:
    """Names the first cell of bundle text that does not parse, and why when
    it is `-` on a privative column; None if no single cell fails."""
    for item in text.split(";"):
        try:
            _native.bundle_parse(item, system=system, registry=handle)
        except ParseError:
            column, _, cell = item.partition("=")
            column = column.strip()
            message = f"bundle_parse: cell {column}={cell!r} does not parse"
            if "-" in cell.split("|"):
                domains = dict(_native.bundle_columns(system=system, registry=handle))
                if domains.get(column) == ["+"]:
                    message += (
                        f"; {column} is privative: its segments have it (+) or"
                        " lack it (0), and '-' is not one of its values"
                    )
            return message
        except Exception:  # noqa: BLE001 - another failure is reported as it was
            return None
    return None


class AbstractSegment:
    """A feature bundle whose identity is not a grapheme.

    Identity is the system and the canonical cell text. ``text`` is written
    ``column=cell;column=cell...`` as in the C API; columns left out are
    ``*``. Cells: ``0`` does not apply, ``?`` unknown and applies, ``*``
    unknown and may not apply; ``+``/``-`` for binary columns (a privative
    column of ``descriptive`` or ``distinctive``, such as ``nasal``, takes
    only ``+`` and ``0``, and ``?`` there is ``*``); a level or
    ``lo..hi`` on an ordered scale; a label, ``l1|l2`` (one of them) or
    ``l1&l2`` (one exact set) for a node group; ``|0`` adds "may not apply".
    See docs/method/abstract-segments.md.

    A bundle also remembers the segments it was made from, its anchor, which
    orders ``compatible_graphemes`` and is not part of its identity: a
    ``from_grapheme`` bundle is anchored on that grapheme, a ``covering``
    bundle on its members, and ``with_cells`` keeps the anchor it is called
    on. A bundle parsed from text has none.
    """

    __slots__ = ("_anchor", "_registry", "system", "text")

    def __init__(
        self,
        text: str = "",
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> None:
        self._registry = registry
        self._anchor: tuple[str, ...] = ()
        self.system = system or DEFAULT_SYSTEM
        handle = None if registry is None else registry._handle
        try:
            self.text = _native.bundle_parse(text, system=self.system, registry=handle)
        except ParseError as err:
            raise ParseError(_bundle_parse_failure(text, self.system, handle) or str(err)) from err

    def _registry_handle(self) -> Any:
        return None if self._registry is None else self._registry._handle

    @classmethod
    def from_grapheme(
        cls,
        grapheme: str,
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> AbstractSegment:
        """The fully specified bundle of a grapheme.

        Raises ``NotImplementedError`` for a tone or a synthesized cluster,
        neither of which is one feature set on the segmental tier.
        """
        segment = cls.__new__(cls)
        segment._registry = registry
        segment._anchor = (grapheme,)
        segment.system = system or DEFAULT_SYSTEM
        segment.text = _native.bundle_parse(
            grapheme,
            system=segment.system,
            registry=None if registry is None else registry._handle,
            from_grapheme=True,
        )
        return segment

    @classmethod
    def covering(
        cls,
        graphemes: list[str],
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> AbstractSegment:
        """The smallest bundle whose completions include every grapheme given.

        Per column, the union of the graphemes' values. A node group whose
        members carry several labels at once cannot be written as alternatives
        of single labels, so it becomes `?`. Graphemes the system cannot make a
        bundle of (unknown, clusters, tones) raise. The bundle is anchored on
        its distinct members.
        """
        segment = cls.__new__(cls)
        segment._registry = registry
        segment._anchor = tuple(dict.fromkeys(graphemes))
        segment.system = system or DEFAULT_SYSTEM
        segment.text = _native.bundle_covering(
            list(graphemes),
            system=segment.system,
            registry=None if registry is None else registry._handle,
        )
        return segment

    @staticmethod
    def columns(
        *, system: str | None = None, registry: Registry | None = None
    ) -> list[tuple[str, list[str]]]:
        """Column names and the values each can take, in order."""
        return _native.bundle_columns(
            system=system,
            registry=None if registry is None else registry._handle,
        )

    @property
    def cells(self) -> dict[str, str]:
        """Every column's cell, in column order."""
        return dict(item.split("=", 1) for item in self.text.split(";"))

    def with_cells(self, **cells: str) -> AbstractSegment:
        """A copy with some cells replaced (keyword names are column names)."""
        merged = self.cells | cells
        text = ";".join(f"{k}={v}" for k, v in merged.items())
        segment = AbstractSegment(text, system=self.system, registry=self._registry)
        segment._anchor = self._anchor
        return segment

    def compare(
        self,
        other: AbstractSegment | str,
        *,
        node_weights: str | None = None,
    ) -> BundleComparison:
        """Compare with another bundle, or with a grapheme's bundle.

        ``node_weights`` names a weight preset, as in ``distance``. Raises
        ``ValueError`` if the bundles belong to different systems or registries.
        """
        if isinstance(other, str):
            other = AbstractSegment.from_grapheme(
                other, system=self.system, registry=self._registry
            )
        if other.system != self.system or other._registry is not self._registry:
            raise ValueError("compare: abstract segments of different systems")
        return BundleComparison(
            *_native.bundle_compare(
                self.text,
                other.text,
                system=self.system,
                registry=self._registry_handle(),
                node_weights=node_weights,
            )
        )

    def compatible(self, grapheme: str) -> bool:
        """Whether the grapheme is one of this bundle's completions."""
        return bool(
            _native.bundle_compatible(
                self.text,
                grapheme,
                system=self.system,
                registry=self._registry_handle(),
            )
        )

    def compatible_graphemes(self, *, anchor: str | Sequence[str] | None = None) -> list[str]:
        """The graphemes of the system's table that are completions of this
        bundle. For display, never identity.

        Ordered by dissimilarity (``distance``, default weights) to the
        anchor, ties broken by table order: ``anchor`` is a grapheme, or a
        list of graphemes for the mean dissimilarity to them, and defaults to
        the bundle's own anchor (see the class). With no anchor at all, table
        order. Placeholder rows (such as ``Ø``) and tones are left out.

        >>> import merkmal
        >>> p = merkmal.AbstractSegment.from_grapheme("p")
        >>> p.with_cells(voice="+").compatible_graphemes()[0]
        'b'
        """
        if anchor is None:
            anchors: Sequence[str] = self._anchor
        elif isinstance(anchor, str):
            anchors = (anchor,)
        else:
            anchors = tuple(anchor)
        return _native.bundle_compatible_graphemes(
            self.text,
            system=self.system,
            registry=self._registry_handle(),
            anchors=list(anchors),
        )

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, AbstractSegment):
            return False
        return (self._registry, self.system, self.text) == (
            other._registry,
            other.system,
            other.text,
        )

    def __hash__(self) -> int:
        return hash((self._registry, self.system, self.text))

    def __repr__(self) -> str:
        specified = {k: v for k, v in self.cells.items() if v != "*"}
        return f"AbstractSegment(system={self.system!r}, cells={specified!r})"


class CandidateComparison(NamedTuple):
    """The distance between candidate sets, over every pair of candidates.

    ``minimum`` and ``maximum`` are exact over the listed candidates;
    ``nearest`` and ``farthest`` are the pairs that reach them (first on a
    tie), as ``(candidate, other)``; ``mean`` is the unweighted mean over the
    ``pairs`` pairs.
    """

    minimum: float
    maximum: float
    mean: float
    nearest: tuple[str, str]
    farthest: tuple[str, str]
    pairs: int


class CandidateSet:
    """A finite set of candidate segments: what a reconstruction, a
    transcription with alternatives, or an archiphoneme may stand for.

    Where ``AbstractSegment`` keeps unknown values open and bounds a distance
    over every completion, a candidate set bounds it over the listed segments
    only, so its bounds are exact for that list and never wider than those of
    ``AbstractSegment.covering`` over the same segments. A repeated candidate
    is kept once; a candidate the system cannot read raises, naming it.
    """

    def __init__(
        self,
        graphemes: list[str] | tuple[str, ...],
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> None:
        self.system = system or DEFAULT_SYSTEM
        self._registry = registry
        handle = registry._handle if registry is not None else None
        (candidates,) = _native.candidates_compare(
            list(graphemes), None, system=self.system, registry=handle
        )
        self.candidates: tuple[str, ...] = tuple(candidates)

    def __len__(self) -> int:
        return len(self.candidates)

    def __iter__(self) -> Iterator[str]:
        return iter(self.candidates)

    def __repr__(self) -> str:
        return f"CandidateSet({list(self.candidates)!r}, system={self.system!r})"

    def compare(
        self,
        other: str | CandidateSet,
        *,
        node_weights: str | None = None,
        missing: str | None = None,
        unknown: str | None = None,
        inapplicable: str | None = None,
    ) -> CandidateComparison:
        """Compare with a segment or with another candidate set of the same system."""
        if isinstance(other, CandidateSet):
            if other.system != self.system or other._registry is not self._registry:
                raise ValueError("compare: candidate sets of different systems")
            target: str | list[str] = list(other.candidates)
        else:
            target = other
        handle = self._registry._handle if self._registry is not None else None
        a, b, lo, hi, mean, ia, ib, ja, jb, pairs = _native.candidates_compare(
            list(self.candidates),
            target,
            system=self.system,
            node_weights=node_weights,
            missing=missing,
            unknown=unknown,
            inapplicable=inapplicable,
            registry=handle,
        )
        others: list[str] = b if b is not None else [other] if isinstance(other, str) else []
        return CandidateComparison(
            lo, hi, mean, (a[ia], others[ib]), (a[ja], others[jb]), pairs
        )



class NaturalClassSimilarity(NamedTuple):
    """The similarity of two segments in one inventory (Frisch,
    Pierrehumbert & Broe 2004): ``shared`` classes contain both segments,
    ``only_a`` and ``only_b`` one of them; ``similarity`` is
    ``shared / (shared + only_a + only_b)``."""

    similarity: float
    shared: int
    only_a: int
    only_b: int


class NaturalClasses:
    """The natural classes of an inventory under one system.

    Each segment is read as a fully specified ``AbstractSegment``; every value
    it specifies (a binary pole, an ordinal level, a node-group label) is an
    atom, and the natural classes are the distinct sets of inventory segments
    that a conjunction of atoms picks out. Unlike ``distance``, the result
    depends on the inventory: adding a segment can change every similarity.

    >>> nc = NaturalClasses(["p", "b", "t", "d"], system="phoible")
    >>> len(nc.classes)
    9
    >>> nc.similarity("p", "b").similarity  # doctest: +ELLIPSIS
    0.333...
    """

    def __init__(
        self,
        inventory: list[str] | tuple[str, ...],
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> None:
        self.system = system or DEFAULT_SYSTEM
        handle = registry._handle if registry is not None else None
        segments, classes, counts = _native.natural_classes(
            list(inventory), system=self.system, registry=handle
        )
        self.segments: tuple[str, ...] = tuple(segments)
        #: every class as ``(members, features)``: the member segments, and
        #: the ``column=value`` atoms they all share
        self.classes: tuple[tuple[tuple[str, ...], tuple[str, ...]], ...] = tuple(
            (tuple(m), tuple(f)) for m, f in classes
        )
        self._index = {g: i for i, g in enumerate(self.segments)}
        self._counts = counts

    def __len__(self) -> int:
        return len(self.segments)

    def __repr__(self) -> str:
        return (
            f"NaturalClasses({list(self.segments)!r}, system={self.system!r}, "
            f"classes={len(self.classes)})"
        )

    def similarity(self, a: str, b: str) -> NaturalClassSimilarity:
        """The similarity of two segments of the inventory."""
        try:
            i, j = self._index[a], self._index[b]
        except KeyError as missing:
            raise KeyError(f"similarity: {missing.args[0]!r} is not in the inventory") from None
        shared, only_a, only_b = self._counts[i * len(self.segments) + j]
        total = shared + only_a + only_b
        return NaturalClassSimilarity(shared / total if total else 0.0, shared, only_a, only_b)

    def matrix(self) -> list[list[float]]:
        """The similarity of every pair, in the order of ``segments``."""
        return [[self.similarity(a, b).similarity for b in self.segments] for a in self.segments]

from .queries import MinimalMatrix, matching, minimal_matrix, shared_features  # noqa: E402

__all__ = [
    "AbstractSegment",
    "CandidateComparison",
    "CandidateSet",
    "BundleComparison",
    "NativeError",
    "NaturalClassSimilarity",
    "NaturalClasses",
    "ParseError",
    "compatibility_dissimilarity",
    "Comparison",
    "CELL_POLICIES",
    "MISSING_POLICIES",
    "SegmentComparison",
    "compare",
    "SourceMarkerError",
    "Registry",
    "__version__",
    "diagnose",
    "reading",
    "distance",
    "distance_matrix",
    "distance_with_coverage",
    "feature_distance",
    "fixed_space_distance",
    "Geometry",
    "GeometryError",
    "feature_vector",
    "get_features",
    "inventory",
    "UNICODE_VERSION",
    "DATA_PROFILE",
    "DEFAULT_SYSTEM",
    "is_segment",
    "list_systems",
    "load_geometry",
    "merge_tone_digits",
    "normalize",
    "ascii_chao_digits",
    "operation_fingerprint",
    "geometry_distance",
    "segment_ipa",
    "segment_ipa_merged",
    "sound_distance",
    "split_tone",
    "system_segment_ipa",
    "system_fingerprint",
    "MinimalMatrix",
    "matching",
    "minimal_matrix",
    "shared_features",
    "vector_labels",
]
