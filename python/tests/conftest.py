"""Markers and paths shared by the tests of the Python package."""

from __future__ import annotations

from pathlib import Path

import merkmal
import pytest

requires_native = pytest.mark.skipif(
    getattr(merkmal, "_native", None) is None,
    reason="native extension is not built",
)

# The cc-by data profile (MERKMAL_DATA_PROFILE=cc-by) carries descriptive and
# distinctive only. Tests that need PHOIBLE or P-base are skipped there and
# nowhere else.
requires_full_data = pytest.mark.skipif(
    merkmal.DATA_PROFILE != "full",
    reason="needs the PHOIBLE and P-base tables, absent from the cc-by profile",
)

# Some tests read the repository's source data and fixtures (data/,
# tests/golden/). The source distribution ships the tests without those files,
# so there these tests are skipped rather than failed; in a checkout they
# always run.
CHECKOUT = Path(__file__).resolve().parents[2]
requires_checkout = pytest.mark.skipif(
    not ((CHECKOUT / "data" / "models").is_dir() and (CHECKOUT / "tests" / "golden").is_dir()),
    reason="reads data/ and tests/golden/ from a repository checkout",
)
