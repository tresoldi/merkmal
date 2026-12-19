"""Python interface to the merkmal C library.

Every function calls the C library through the native extension. Options
(``system``, ``node_weights``, ``missing``, ``unknown``, ``inapplicable`` and
the like) are keyword-only. Unless a docstring says otherwise, ``system=None``
is the default system (``DEFAULT_SYSTEM``), and a call raises ``KeyError`` for
an unknown system (the message lists the valid ones), ``ValueError`` for a
grapheme the system cannot resolve (``ParseError``, a subclass of both
``ValueError`` and ``NativeError``, for a malformed one such as ``a¹²³⁴``) or
for an unknown weight preset or policy (the message lists the valid ones),
``NotImplementedError`` where the system does not support the operation, and
``NativeError`` for any other failure of the C library. A message names the
argument that failed: ``distance: unknown grapheme 'xx%' (second argument)``.
"""

from __future__ import annotations

import hashlib
import json
import re
from collections.abc import Iterator, Mapping, Sequence
from typing import Any, NamedTuple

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
# The values of ``missing``, and of ``unknown`` and ``inapplicable``.
MISSING_POLICIES: tuple[str, ...] = ("system", "joint", "half", "full")
CELL_POLICIES: tuple[str, ...] = ("skip", "half", "full")
# The values of ``operation_fingerprint(tokenization=...)``: the segmenter
# that cut the input, ``segment_ipa``, ``segment_ipa_merged`` or
# ``system_segment_ipa``.
TOKENIZATIONS: tuple[str, ...] = ("orthographic", "orthographic-merged", "system")


class Comparison(NamedTuple):
    """A dissimilarity with the evidence needed to interpret it.

    ``coverage`` is the share, in ``[0, 1]``, of the system's declared
    dimensions that the score compared. ``comparability`` is ``"ok"``;
    ``"cross-tier"`` when one argument is a tone and the other a segment, in
    which case ``distance`` is the geometry's declared cross-tier cost, not a
    measurement, and ``coverage`` is 0.0; or ``"no-shared-dimension"`` when no
    dimension has a value in both, in which case a distance of 0.0 means
    "nothing to compare", not "identical".
    """

    distance: float
    coverage: float
    comparability: str


class SegmentComparison(NamedTuple):
    """A distance with the terms and dimension counts it rests on.

    ``distance`` is ``numerator / denominator`` for a pair of single segments.
    The counts: ``dimensions_declared`` are the dimensions the system's scorer
    can read; ``dimensions_either`` those with a value on at least one side;
    ``dimensions_both`` those with a value on both; ``dimensions_compared``
    those that entered the denominator, which depends on ``missing``.
    ``joint_specification`` is ``dimensions_both / dimensions_either``: how
    much of what the two segments specify is specified by both.
    ``coverage`` and ``comparability`` are those of ``Comparison``.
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


class Diagnosis(NamedTuple):
    """Why a system reads or refuses a grapheme.

    ``status`` is the C status label (``"ok"``, ``"unknown grapheme"``, ...)
    and ``ok`` whether it is ``"ok"``; ``valid_prefix`` is the longest prefix
    of the grapheme the system reads, ``offset`` the byte offset of the first
    character it cannot place and ``offending`` that character (``""`` when
    there is none).
    """

    status: str
    ok: bool
    valid_prefix: str
    offset: int
    offending: str


class Reading(NamedTuple):
    """How a system read a grapheme.

    ``status`` and ``ok`` are those of ``Diagnosis``. ``path`` says how it
    resolved: ``"inventory"``, ``"tie-stripped"``, ``"affricate-retracted"``
    for attested rows; ``"diacritics"``, ``"vowel-cluster"``, ``"complex"``,
    ``"consonant-cluster"``, ``"tone"`` for synthesized readings; ``"none"``
    for a refusal. ``read_as`` is the spelling looked up (None for a
    refusal), ``kinds`` the kinds of transformation that occur among the
    steps (``"encoding"``, ``"alias"``, ``"policy"``, ``"projection"``), and
    ``steps`` each transformation as ``"kind: description"``.
    """

    status: str
    ok: bool
    path: str
    read_as: str | None
    kinds: tuple[str, ...]
    steps: tuple[str, ...]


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


def _missingness_label(missing: str | None, unknown: str | None, inapplicable: str | None) -> str:
    """The missing-value policies as the operation fingerprint records them:
    ``"default"`` for the system's own rule, as when none is given."""
    if missing is not None and missing not in MISSING_POLICIES:
        raise ValueError(
            f"operation_fingerprint: unknown missing-value policy {missing!r}; "
            f"valid policies: {', '.join(MISSING_POLICIES)}"
        )
    for name, value in (("unknown", unknown), ("inapplicable", inapplicable)):
        if value is not None and value not in CELL_POLICIES:
            raise ValueError(
                f"operation_fingerprint: invalid {name} policy {value!r}; "
                f"valid policies: {', '.join(CELL_POLICIES)}"
            )
    if missing in (None, "system") and unknown is None and inapplicable is None:
        return "default"
    return (
        f"missing={missing or 'system'};unknown={unknown or 'missing'};"
        f"inapplicable={inapplicable or 'missing'}"
    )


def _operation_fingerprint_from_payload(
    system_payload: str,
    *,
    node_weights: str | None,
    missing: str | None,
    unknown: str | None,
    inapplicable: str | None,
    tokenization: str | None,
    options: dict[str, Any],
) -> tuple[str, str]:
    if node_weights is not None and node_weights not in _native.weight_presets():
        raise ValueError(
            f"operation_fingerprint: unknown weight preset {node_weights!r}; "
            f"valid presets: {', '.join(_native.weight_presets())}"
        )
    if tokenization is not None and tokenization not in TOKENIZATIONS:
        raise ValueError(
            f"operation_fingerprint: unknown tokenization {tokenization!r}; "
            f"valid tokenizations: {', '.join(TOKENIZATIONS)}"
        )
    # Schema v1, whose field names predate the validated options: a
    # configuration that sets none of them has the digest it always had.
    # `tone_policy` and `comparison_policy` are fixed; tone handling is part
    # of the tokenization and of the weight preset.
    operation = {
        "system_payload": system_payload,
        "node_weights": node_weights,
        "tokenization_policy": tokenization or "default",
        "tone_policy": "default",
        "comparison_policy": "default",
        "missingness_policy": _missingness_label(missing, unknown, inapplicable),
        "options": options,
    }
    payload = (
        "schema=merkmal-operation-fingerprint-v1\n"
        + json.dumps(operation, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
        + "\n"
    )
    return payload, hashlib.sha256(payload.encode("utf-8")).hexdigest()


class Registry:
    """A set of systems: the built-in ones and caller-supplied runtime models.

    The native registry lives as long as this object. Each method is the
    module-level function of the same name, applied to this registry instead
    of the shared default one, with the same arguments, results and
    exceptions. ``system=None`` means ``DEFAULT_SYSTEM``.
    """

    __slots__ = ("_handle", "_manifests")

    def __init__(self) -> None:
        """Create a registry containing the built-in systems."""
        self._handle: Any = _native.registry_new()
        self._manifests: dict[str, dict[str, Any]] = {}

    def __repr__(self) -> str:
        return f"Registry({self.list_systems()!r})"

    def add_model_text(
        self, model_text: str, *, manifest: Mapping[str, Any] | None = None
    ) -> str:
        """Register a model given in the runtime model format; return its name.

        ``manifest``, if given, is metadata recorded with the model and
        included in ``operation_fingerprint``: a mapping with at least
        ``name`` (equal to the model's ``@model`` name), ``version``,
        ``source``, ``interpretation`` and ``license``, serializable as JSON.
        Raises ``ParseError`` (a ``NativeError``) for a model that does not
        parse, naming the line, ``ValueError`` for a name already registered
        or for an incomplete or mismatched manifest, and ``TypeError`` if
        ``manifest`` is not a JSON-serializable mapping. Manifest validation
        runs before native registration, so a rejected manifest never leaves
        the model registered.
        """
        serialized_manifest: dict[str, Any] | None = None
        if manifest is not None:
            if not isinstance(manifest, Mapping):
                raise TypeError("add_model_text: manifest must be a mapping")
            required = {"name", "version", "source", "interpretation", "license"}
            missing = sorted(required - set(manifest))
            if missing:
                raise ValueError(
                    "add_model_text: manifest missing required fields: " + ", ".join(missing)
                )
            if isinstance(model_text, str):
                match = re.search(r"(?m)^[ \t]*@model[ \t]+(\S+)[ \t]*(?:#.*)?$", model_text)
                if match is not None and manifest["name"] != match.group(1):
                    raise ValueError("add_model_text: manifest name must match @model")
            serialized_manifest = json.loads(
                json.dumps(dict(manifest), ensure_ascii=False, sort_keys=True)
            )
        registered_name = _native.add_model_text(model_text, registry=self._handle)
        if serialized_manifest is not None:
            if serialized_manifest["name"] != registered_name:
                raise ValueError("add_model_text: manifest name must match @model")
            self._manifests[str(serialized_manifest["name"])] = serialized_manifest
        return registered_name

    def model_manifest(self, *, system: str) -> dict[str, Any] | None:
        """Return a copy of the manifest given for ``system``, or ``None``."""
        manifest = self._manifests.get(system)
        return None if manifest is None else json.loads(json.dumps(manifest))

    def list_systems(self) -> list[str]:
        """Return the names of the built-in and registered systems."""
        return _native.list_systems(registry=self._handle)

    def inventory(self, *, system: str | None = None) -> list[str]:
        """Return the listed graphemes of ``system``; see ``merkmal.inventory``."""
        return _native.inventory(system=system, registry=self._handle)

    def get_features(self, grapheme: str, *, system: str | None = None) -> frozenset[str]:
        """Return the feature set of ``grapheme``; see ``merkmal.get_features``."""
        return _native.get_features(grapheme, system=system, registry=self._handle)

    def is_segment(self, grapheme: str, *, system: str | None = None) -> bool:
        """Return whether ``system`` reads ``grapheme``; see ``merkmal.is_segment``."""
        return _native.is_segment(grapheme, system=system, registry=self._handle)

    def diagnose(self, grapheme: str, *, system: str | None = None) -> Diagnosis:
        """Return why ``system`` reads or refuses ``grapheme``; see ``merkmal.diagnose``."""
        return Diagnosis(**_native.diagnose(grapheme, system=system, registry=self._handle))

    def reading(self, grapheme: str, *, system: str | None = None) -> Reading:
        """Return how ``grapheme`` was read; see ``merkmal.reading``."""
        found = _native.reading(grapheme, system=system, registry=self._handle)
        found["kinds"] = tuple(found["kinds"])
        found["steps"] = tuple(found["steps"])
        return Reading(**found)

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
        """Return the dissimilarity of two graphemes; see ``merkmal.distance``."""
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
        """Return the distance of two graphemes with its terms; see ``merkmal.compare``."""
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

    def distance_with_coverage(
        self,
        a: str,
        b: str,
        *,
        system: str | None = None,
        node_weights: str | None = None,
        missing: str | None = None,
        unknown: str | None = None,
        inapplicable: str | None = None,
    ) -> Comparison:
        """Return the dissimilarity with its coverage; see ``merkmal.distance_with_coverage``."""
        found = _native.compare(
            a,
            b,
            system=system,
            node_weights=node_weights,
            missing=missing,
            unknown=unknown,
            inapplicable=inapplicable,
            registry=self._handle,
            context="distance_with_coverage",
        )
        return Comparison(found[0], found[8], found[9])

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

    def feature_vector(self, grapheme: str, *, system: str | None = None) -> tuple[float, ...]:
        """Return the fixed-width vector of ``grapheme``; see ``merkmal.feature_vector``."""
        return _native.feature_vector(grapheme, system=system, registry=self._handle)

    def vector_labels(self, *, system: str | None = None) -> tuple[str, ...]:
        """Return the column names of ``feature_vector``; see ``merkmal.vector_labels``."""
        return _native.vector_labels(system=system, registry=self._handle)

    def fixed_space_distance(self, a: str, b: str, *, system: str | None = None) -> float:
        """Return the mean absolute difference of two feature vectors; see
        ``merkmal.fixed_space_distance``."""
        return _fixed_space_distance_from_vectors(
            self.feature_vector(a, system=system),
            self.feature_vector(b, system=system),
            self.vector_labels(system=system),
        )

    def system_segment_ipa(self, text: str, *, system: str | None = None) -> list[str]:
        """Segment ``text`` as ``system`` reads it; see ``merkmal.system_segment_ipa``."""
        return _native.system_segment_ipa(text, system=system, registry=self._handle)

    def system_fingerprint(self, *, system: str | None = None) -> tuple[str, str]:
        """Return the semantic payload and SHA-256 of ``system``; see
        ``merkmal.system_fingerprint``."""
        return _native.system_fingerprint(system=system, registry=self._handle)

    def operation_fingerprint(
        self,
        *,
        system: str | None = None,
        node_weights: str | None = None,
        missing: str | None = None,
        unknown: str | None = None,
        inapplicable: str | None = None,
        tokenization: str | None = None,
        **options: Any,
    ) -> tuple[str, str]:
        """Return the payload and SHA-256 of one configuration; see
        ``merkmal.operation_fingerprint``.

        The manifest of a registered model, if one was given, is part of the
        payload.
        """
        payload, _ = self.system_fingerprint(system=system)
        if system is not None and system in self._manifests:
            options = {**options, "model_manifest": self._manifests[system]}
        return _operation_fingerprint_from_payload(
            payload,
            node_weights=node_weights,
            missing=missing,
            unknown=unknown,
            inapplicable=inapplicable,
            tokenization=tokenization,
            options=options,
        )


# The registry of the module-level functions: the process-wide built-in
# systems of the native extension, which no call can change.
_BUILTIN = Registry.__new__(Registry)
_BUILTIN._handle = None
_BUILTIN._manifests = {}


def list_systems() -> list[str]:
    """Return the names of the built-in systems, in order.

    A ``Registry`` lists its registered models too.
    """
    return _BUILTIN.list_systems()


def weight_presets() -> list[str]:
    """Return the names of the weight presets ``node_weights`` accepts."""
    return _native.weight_presets()


def inventory(*, system: str | None = None) -> list[str]:
    """Return the graphemes of ``system``'s own table, in table order.

    Segments derived from them (a base with diacritics, a diphthong) are read
    too but not listed.
    """
    return _BUILTIN.inventory(system=system)


def get_features(grapheme: str, *, system: str | None = None) -> frozenset[str]:
    """Return the feature labels of ``grapheme`` in ``system``.

    For a valued system the labels are ``feature=value``.
    """
    return _BUILTIN.get_features(grapheme, system=system)


def is_segment(grapheme: str, *, system: str | None = None) -> bool:
    """Return whether ``system`` reads ``grapheme`` as a segment.

    False rather than an exception for an unknown or malformed grapheme;
    raises ``NotImplementedError`` for a tone in a system without tones.
    """
    return _BUILTIN.is_segment(grapheme, system=system)


def diagnose(grapheme: str, *, system: str | None = None) -> Diagnosis:
    """Return why ``system`` reads or refuses ``grapheme``; see ``Diagnosis``.

    Never raises for the grapheme itself: a refusal is ``ok=False``.
    """
    return _BUILTIN.diagnose(grapheme, system=system)


def reading(grapheme: str, *, system: str | None = None) -> Reading:
    """Return how ``grapheme`` was read in ``system``; see ``Reading``."""
    return _BUILTIN.reading(grapheme, system=system)


def distance(
    a: str,
    b: str,
    *,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> float:
    """Return the dissimilarity in ``[0, 1]`` of two graphemes.

    A weighted mean of differences over the dimensions either segment
    defines, scored through the system's feature geometry. ``node_weights``
    names a weight preset (``weight_presets()``), None for the default
    weights; ``missing``, ``unknown`` and ``inapplicable`` are as in
    ``compare``. Values are not on a common scale across systems.
    """
    return _BUILTIN.distance(
        a,
        b,
        system=system,
        node_weights=node_weights,
        missing=missing,
        unknown=unknown,
        inapplicable=inapplicable,
    )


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
    return _BUILTIN.compare(
        a,
        b,
        system=system,
        node_weights=node_weights,
        missing=missing,
        unknown=unknown,
        inapplicable=inapplicable,
    )


def distance_with_coverage(
    a: str,
    b: str,
    *,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> Comparison:
    """Return the dissimilarity of two graphemes with its coverage.

    ``Comparison(distance, coverage, comparability)``: the fields of
    ``compare`` needed to read the distance. The library sets no coverage
    threshold; see ``Comparison``. The options are those of ``compare``.
    """
    return _BUILTIN.distance_with_coverage(
        a,
        b,
        system=system,
        node_weights=node_weights,
        missing=missing,
        unknown=unknown,
        inapplicable=inapplicable,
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
    it and its position; a pair the system refuses to score (two different
    tones of a valued system, which ``distance`` raises on) is ``nan``.

    The rows are plain lists; ``numpy.array(result)`` makes an array.
    """
    return _BUILTIN.distance_matrix(
        segments,
        other,
        system=system,
        node_weights=node_weights,
        missing=missing,
        unknown=unknown,
        inapplicable=inapplicable,
    )


def feature_vector(grapheme: str, *, system: str | None = None) -> tuple[float, ...]:
    """Return the fixed-width numeric vector of ``grapheme`` in ``system``.

    One value per column of ``vector_labels``: ``1`` the feature is present,
    ``-1`` it applies and is absent, ``0`` it does not apply, ``nan``
    unknown (valued systems); ordered scales are levels in ``(0, 1]``.
    Graphemes with equal vectors are at distance zero.
    """
    return _BUILTIN.feature_vector(grapheme, system=system)


def vector_labels(*, system: str | None = None) -> tuple[str, ...]:
    """Return the column names of ``feature_vector`` for ``system``."""
    return _BUILTIN.vector_labels(system=system)


def fixed_space_distance(a: str, b: str, *, system: str | None = None) -> float:
    """Return the mean absolute difference of two graphemes' feature vectors.

    The vectors are those of ``feature_vector``. The mean is over the segment
    columns, and also over the cluster columns (``components`` and the part
    blocks) when either grapheme is a synthesized cluster, so the value for two
    segments does not depend on the width the cluster columns add. A ``0``
    cell ("does not apply") counts as a value like any other, so this is not
    the pairwise-complete score of ``distance``; a ``nan`` cell (a valued
    system's unknown) makes the result ``nan``.
    """
    return _BUILTIN.fixed_space_distance(a, b, system=system)


def feature_distance(feature_a: str, feature_b: str) -> int:
    """Return the number of edges between two features in the geometry tree.

    Raises ``ValueError`` for a label that is not a node of the tree.
    """
    return _native.feature_distance(feature_a, feature_b)


def sound_distance(
    features_a: Sequence[str] | frozenset[str],
    features_b: Sequence[str] | frozenset[str],
    *,
    node_weights: str | None = None,
) -> float:
    """Return the geometry distance in ``[0, 1]`` of two feature sets.

    Scores caller-supplied feature labels through the compiled geometry,
    with no system and no grapheme; compare segments with ``distance``.
    """
    return _native.sound_distance(features_a, features_b, node_weights=node_weights)


def normalize(grapheme: str) -> str:
    """Return merkmal's normalized form of ``grapheme``.

    NFC with the library's IPA rewrites (``ʧ`` becomes ``tʃ``), for display
    and for comparing spellings; pass graphemes to the other functions as
    written.
    """
    return _native.normalize(grapheme)


def ascii_chao_digits(text: str) -> str:
    """Rewrite the ASCII digits 0-5 in ``text`` as superscript Chao digits.

    For text known to write pitch levels in ASCII, not for romanizations
    whose digits number tone categories.
    """
    return _native.ascii_chao_digits(text)


def segment_ipa(text: str) -> list[str]:
    """Split ``text`` at every base character not joined by a tie bar.

    An orthographic segmentation, not a phonological analysis.
    """
    return _native.segment_ipa(text)


def segment_ipa_merged(text: str) -> list[str]:
    """Segment ``text`` as ``segment_ipa`` and attach Chao tone digits to the
    vowel or syllabic consonant that bears them."""
    return _native.segment_ipa_merged(text)


def system_segment_ipa(text: str, *, system: str | None = None) -> list[str]:
    """Segment ``text`` by the longest sequence ``system`` reads as one segment.

    ``"tʃa"`` gives ``tʃ``, ``a``; input the system does not read is kept as
    its orthographic token.
    """
    return _BUILTIN.system_segment_ipa(text, system=system)


def merge_tone_digits(segments: Sequence[str]) -> list[str]:
    """Attach standalone Chao tone tokens to the nearest preceding syllabic segment."""
    return _native.merge_tone_digits(segments)


def split_tone(segment: str) -> tuple[str, str | None]:
    """Split a merged segment into ``(base, tone)``; ``tone`` is None when absent.

    The tone is one run of Chao digits or tone letters at the end of the
    segment, where ``merge_tone_digits`` puts it, or at its start:
    ``split_tone("a˥˩")`` and ``split_tone("˥˩a")`` are both ``("a", "˥˩")``.
    The split is orthographic and does not check the run. Raises
    ``ValueError`` for an empty string or a tone alone (no base), and
    ``ParseError`` (a ``ValueError``) for digits inside the segment or at both
    ends (``"a˥b"``, ``"a˥a"``).
    """
    return _native.split_tone(segment)


def system_fingerprint(*, system: str | None = None) -> tuple[str, str]:
    """Return the semantic fingerprint of ``system``: its payload and SHA-256.

    The payload names the system, its version, the geometry, the diacritic
    data, the resolver, the tone grammar, the scoring policy and the
    behavior version; the digest is a compact key for stored results.
    """
    return _BUILTIN.system_fingerprint(system=system)


def operation_fingerprint(
    *,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
    tokenization: str | None = None,
    **options: Any,
) -> tuple[str, str]:
    """Return a canonical payload and its SHA-256 for one configuration.

    The payload combines the system's semantic fingerprint with the options
    that change results: ``node_weights`` (a weight preset), the
    missing-value policies ``missing``, ``unknown`` and ``inapplicable`` (as
    in ``compare``) and ``tokenization``, the segmenter that cut the input
    (``"orthographic"``, ``"orthographic-merged"`` or ``"system"``, for
    ``segment_ipa``, ``segment_ipa_merged`` and ``system_segment_ipa``; None
    when the caller gave segments). These are validated: an unknown preset or
    policy raises ``ValueError``.

    Any further keyword option (a gap cost, a corpus version) is the
    caller's own and is recorded verbatim, not validated; it must be
    JSON-serializable and is serialized with sorted keys. The R package's
    ``operation_fingerprint()`` gives the same payload and digest for the same
    configuration.
    """
    payload, _ = system_fingerprint(system=system)
    return _operation_fingerprint_from_payload(
        payload,
        node_weights=node_weights,
        missing=missing,
        unknown=unknown,
        inapplicable=inapplicable,
        tokenization=tokenization,
        options=options,
    )


class BundleComparison(NamedTuple):
    """The comparison of two abstract segments.

    ``distance`` and ``coverage`` are the point values; ``minimum`` and
    ``maximum`` are the exact extremes of the distance over every completion
    of the unspecified cells. ``comparability`` is ``"ok"``,
    ``"cross-tier"`` or ``"no-shared-dimension"``, with the meanings given for
    ``Comparison``.
    """

    distance: float
    coverage: float
    minimum: float
    maximum: float
    comparability: str


def _registry_handle(registry: Registry | None) -> Any:
    return None if registry is None else registry._handle


class AbstractSegment:
    """A feature bundle whose identity is not a grapheme.

    Identity is the system and the canonical cell text. ``text`` is written
    ``column=cell;column=cell...`` as in the C API; columns left out are
    ``*``, and blanks around names, cells, ``=`` and ``;`` are ignored. Cells:
    ``0`` does not apply, ``?`` unknown and applies, ``*`` unknown and may not
    apply; ``+``/``-`` for binary columns (a privative column of
    ``descriptive`` or ``distinctive``, such as ``nasal``, takes only ``+``
    and ``0``, and ``?`` there is ``*``); a level or ``lo..hi`` on an ordered
    scale; a label, ``l1|l2`` (one of them) or ``l1&l2`` (one exact set) for a
    node group; ``|0`` adds "may not apply". A column given twice, an unknown
    column or a cell that does not parse raises ``ParseError`` (``ValueError``
    for an unknown column), naming it. See docs/method/abstract-segments.md.

    A bundle also remembers the segments it was made from, its ``anchor``,
    which orders ``compatible_graphemes`` and is not part of its identity: a
    ``from_grapheme`` bundle is anchored on that grapheme, a ``covering``
    bundle on its members, and ``with_cells`` keeps the anchor it is called
    on. A bundle parsed from text has none.

    An abstract segment is immutable and hashable: ``with_cells`` returns a
    new one.
    """

    __slots__ = ("_anchor", "_registry", "_system", "_text")

    _anchor: tuple[str, ...]
    _registry: Registry | None
    _system: str
    _text: str

    def __init__(
        self,
        text: str = "",
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> None:
        name = system or DEFAULT_SYSTEM
        self._set(
            _native.bundle_parse(text, system=name, registry=_registry_handle(registry)),
            name,
            registry,
            (),
        )

    def _set(
        self, text: str, system: str, registry: Registry | None, anchor: tuple[str, ...]
    ) -> None:
        object.__setattr__(self, "_text", text)
        object.__setattr__(self, "_system", system)
        object.__setattr__(self, "_registry", registry)
        object.__setattr__(self, "_anchor", anchor)

    @classmethod
    def _made(
        cls, text: str, system: str, registry: Registry | None, anchor: tuple[str, ...]
    ) -> AbstractSegment:
        segment = cls.__new__(cls)
        segment._set(text, system, registry, anchor)
        return segment

    def __setattr__(self, name: str, value: object) -> None:
        raise AttributeError(f"AbstractSegment is immutable; cannot set {name!r}")

    def __delattr__(self, name: str) -> None:
        raise AttributeError(f"AbstractSegment is immutable; cannot delete {name!r}")

    @property
    def text(self) -> str:
        """The canonical cell text, every column in column order."""
        return self._text

    @property
    def system(self) -> str:
        """The name of the bundle's system."""
        return self._system

    @property
    def anchor(self) -> tuple[str, ...]:
        """The graphemes that order ``compatible_graphemes`` by default."""
        return self._anchor

    @classmethod
    def from_grapheme(
        cls,
        grapheme: str,
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> AbstractSegment:
        """The fully specified bundle of a grapheme, anchored on it.

        Raises ``NotImplementedError`` for a tone or a synthesized cluster,
        neither of which is one feature set on the segmental tier.
        """
        name = system or DEFAULT_SYSTEM
        text = _native.bundle_parse(
            grapheme, system=name, registry=_registry_handle(registry), from_grapheme=True
        )
        return cls._made(text, name, registry, (grapheme,))

    @classmethod
    def covering(
        cls,
        graphemes: Sequence[str],
        *,
        system: str | None = None,
        registry: Registry | None = None,
    ) -> AbstractSegment:
        """The smallest bundle whose completions include every grapheme given.

        Per column, the union of the graphemes' values. A node group whose
        members carry several labels at once cannot be written as alternatives
        of single labels, so it becomes `?`. Graphemes the system cannot make a
        bundle of (unknown, clusters, tones) raise, naming the first. The
        bundle is anchored on its distinct members.
        """
        name = system or DEFAULT_SYSTEM
        members = list(graphemes)
        text = _native.bundle_covering(members, system=name, registry=_registry_handle(registry))
        return cls._made(text, name, registry, tuple(dict.fromkeys(members)))

    @staticmethod
    def columns(
        *, system: str | None = None, registry: Registry | None = None
    ) -> list[tuple[str, list[str]]]:
        """Column names and the values each can take, in column order."""
        return _native.bundle_columns(system=system, registry=_registry_handle(registry))

    @property
    def cells(self) -> dict[str, str]:
        """Every column's cell, in column order (a new dict on each access)."""
        return dict(item.split("=", 1) for item in self._text.split(";"))

    def with_cells(self, **cells: str) -> AbstractSegment:
        """A new bundle with some cells replaced (keyword names are column names).

        Keeps this bundle's anchor.
        """
        merged = self.cells | cells
        text = ";".join(f"{k}={v}" for k, v in merged.items())
        canonical = _native.bundle_parse(
            text, system=self._system, registry=_registry_handle(self._registry)
        )
        return AbstractSegment._made(canonical, self._system, self._registry, self._anchor)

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
                other, system=self._system, registry=self._registry
            )
        if other._system != self._system or other._registry is not self._registry:
            raise ValueError("AbstractSegment.compare: abstract segments of different systems")
        return BundleComparison(
            *_native.bundle_compare(
                self._text,
                other._text,
                system=self._system,
                registry=_registry_handle(self._registry),
                node_weights=node_weights,
            )
        )

    def compatible(self, grapheme: str) -> bool:
        """Whether the grapheme is one of this bundle's completions."""
        return bool(
            _native.bundle_compatible(
                self._text,
                grapheme,
                system=self._system,
                registry=_registry_handle(self._registry),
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
            self._text,
            system=self._system,
            registry=_registry_handle(self._registry),
            anchors=list(anchors),
        )

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, AbstractSegment):
            return NotImplemented
        return (self._registry, self._system, self._text) == (
            other._registry,
            other._system,
            other._text,
        )

    def __hash__(self) -> int:
        return hash((id(self._registry), self._system, self._text))

    def __repr__(self) -> str:
        specified = {k: v for k, v in self.cells.items() if v != "*"}
        return f"AbstractSegment(system={self._system!r}, cells={specified!r})"

    def __reduce__(self) -> tuple[Any, ...]:
        if self._registry is not None:
            raise TypeError("an AbstractSegment of a runtime Registry cannot be pickled")
        return (AbstractSegment._made, (self._text, self._system, None, self._anchor))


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
        (candidates,) = _native.candidates_compare(
            list(graphemes), None, system=self.system, registry=_registry_handle(registry)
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
                raise ValueError("CandidateSet.compare: candidate sets of different systems")
            target: str | list[str] = list(other.candidates)
        else:
            target = other
        handle = _registry_handle(self._registry)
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
        segments, classes, counts = _native.natural_classes(
            list(inventory), system=self.system, registry=_registry_handle(registry)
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
            raise KeyError(
                f"NaturalClasses.similarity: {missing.args[0]!r} is not in the inventory"
            ) from None
        shared, only_a, only_b = self._counts[i * len(self.segments) + j]
        total = shared + only_a + only_b
        return NaturalClassSimilarity(shared / total if total else 0.0, shared, only_a, only_b)

    def matrix(self) -> list[list[float]]:
        """The similarity of every pair, in the order of ``segments``."""
        return [[self.similarity(a, b).similarity for b in self.segments] for a in self.segments]


from .queries import MinimalMatrix, matching, minimal_matrix, shared_features  # noqa: E402

__all__ = [
    "CELL_POLICIES",
    "DATA_PROFILE",
    "DEFAULT_SYSTEM",
    "MISSING_POLICIES",
    "TOKENIZATIONS",
    "UNICODE_VERSION",
    "AbstractSegment",
    "BundleComparison",
    "CandidateComparison",
    "CandidateSet",
    "Comparison",
    "Diagnosis",
    "MinimalMatrix",
    "NativeError",
    "NaturalClassSimilarity",
    "NaturalClasses",
    "ParseError",
    "Reading",
    "Registry",
    "SegmentComparison",
    "SourceMarkerError",
    "__version__",
    "ascii_chao_digits",
    "compare",
    "diagnose",
    "distance",
    "distance_matrix",
    "distance_with_coverage",
    "feature_distance",
    "feature_vector",
    "fixed_space_distance",
    "get_features",
    "inventory",
    "is_segment",
    "list_systems",
    "matching",
    "merge_tone_digits",
    "minimal_matrix",
    "normalize",
    "operation_fingerprint",
    "reading",
    "segment_ipa",
    "segment_ipa_merged",
    "shared_features",
    "sound_distance",
    "split_tone",
    "system_fingerprint",
    "system_segment_ipa",
    "vector_labels",
    "weight_presets",
]
