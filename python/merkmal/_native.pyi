"""Type stubs for the compiled C extension ``merkmal._native``."""

from __future__ import annotations

from collections.abc import Iterable, Sequence
from typing import Any, overload

DEFAULT_SYSTEM: str
LIBRARY_VERSION: str
DATA_PROFILE: str
UNICODE_VERSION: str
MINIMAL_MATRIX_EXACT_LIMIT: int
MINIMAL_MATRIX_NODE_BUDGET: int

class NativeError(Exception): ...
class ParseError(ValueError, NativeError): ...
class SourceMarkerError(ValueError): ...

def registry_new() -> Any: ...
def add_model_text(model_text: str | bytes, registry: Any | None = None) -> str: ...
def list_systems(registry: Any | None = None) -> list[str]: ...
def inventory(system: str | None = None, registry: Any | None = None) -> list[str]: ...
def get_features(
    grapheme: str,
    system: str | None = None,
    registry: Any | None = None,
) -> frozenset[str]: ...
def is_segment(
    grapheme: str,
    system: str | None = None,
    registry: Any | None = None,
) -> bool: ...
def diagnose(
    grapheme: str,
    system: str | None = None,
    registry: Any | None = None,
) -> dict[str, Any]: ...
def reading(
    grapheme: str,
    system: str | None = None,
    registry: Any | None = None,
) -> dict[str, Any]: ...
def distance(
    a: str,
    b: str,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    registry: Any | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> float: ...
def distance_matrix(
    segments: Sequence[str],
    other: Sequence[str] | None = None,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    registry: Any | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> list[list[float]]: ...
def distance_with_coverage(
    a: str,
    b: str,
    system: str | None = None,
    node_weights: str | None = None,
    registry: Any | None = None,
) -> tuple[float, float, str]: ...
def compare(
    a: str,
    b: str,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    registry: Any | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> tuple[float, float, float, int, int, int, int, float, float, str, bool]: ...
def feature_vector(
    grapheme: str,
    system: str | None = None,
    registry: Any | None = None,
) -> tuple[float, ...]: ...
def vector_labels(
    system: str | None = None,
    registry: Any | None = None,
) -> tuple[str, ...]: ...
def feature_distance(feature_a: str, feature_b: str) -> int: ...
def sound_distance(
    features_a: Iterable[str],
    features_b: Iterable[str],
    node_weights: str | None = None,
) -> float: ...
def normalize(grapheme: str) -> str: ...
def ascii_chao_digits(text: str) -> str: ...
def segment_ipa(text: str) -> list[str]: ...
def system_segment_ipa(
    text: str,
    system: str | None = None,
    registry: Any | None = None,
) -> list[str]: ...
def merge_tone_digits(segments: Sequence[str]) -> list[str]: ...
def split_tone(segment: str) -> tuple[str, str | None]: ...
def segment_ipa_merged(text: str) -> list[str]: ...
def system_fingerprint(
    system: str | None = None,
    registry: Any | None = None,
) -> tuple[str, str]: ...
def weight_preset_valid(node_weights: str | None) -> bool: ...
def bundle_columns(
    system: str | None = None,
    registry: Any | None = None,
) -> list[tuple[str, list[str]]]: ...
def bundle_parse(
    text: str,
    system: str | None = None,
    registry: Any | None = None,
    from_grapheme: bool = False,
) -> str: ...
def bundle_compare(
    a: str,
    b: str,
    system: str | None = None,
    registry: Any | None = None,
    node_weights: str | None = None,
) -> tuple[float, float, float, float, str]: ...
def bundle_compatible(
    text: str,
    grapheme: str,
    system: str | None = None,
    registry: Any | None = None,
) -> bool: ...
def bundle_compatible_graphemes(
    text: str,
    system: str | None = None,
    registry: Any | None = None,
    anchors: Sequence[str] | None = None,
) -> list[str]: ...
def matching(
    query: str,
    system: str | None = None,
    exact: bool = False,
    registry: Any | None = None,
) -> list[str]: ...
def bundle_covering(
    graphemes: Sequence[str],
    system: str | None = None,
    registry: Any | None = None,
) -> str: ...
def shared_features(
    graphemes: Sequence[str],
    system: str | None = None,
    registry: Any | None = None,
) -> list[tuple[str, str]]: ...
def minimal_matrix(
    graphemes: Sequence[str],
    system: str | None = None,
    registry: Any | None = None,
) -> tuple[
    list[str], tuple[str, ...], list[tuple[str, ...]], str, list[tuple[str, ...]]
]: ...
@overload
def candidates_compare(
    candidates: Sequence[str],
    other: None = None,
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    registry: Any | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> tuple[list[str]]: ...
@overload
def candidates_compare(
    candidates: Sequence[str],
    other: str | Sequence[str],
    system: str | None = None,
    node_weights: str | None = None,
    missing: str | None = None,
    registry: Any | None = None,
    unknown: str | None = None,
    inapplicable: str | None = None,
) -> tuple[list[str], list[str] | None, float, float, float, int, int, int, int, int]: ...
def natural_classes(
    inventory: Sequence[str],
    system: str | None = None,
    registry: Any | None = None,
) -> tuple[list[str], list[tuple[list[str], list[str]]], list[list[int]]]: ...
