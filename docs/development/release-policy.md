# Release policy

This policy applies to the C library, source distributions and Python
wheels.

## Dependency policy

The C library and the Python extension have no external dependency. Unicode
normalization is compiled in ([installation guide](../guide/installation.md#unicode-normalization);
[ADR 0002](adr/0002-unicode-normalization-is-compiled-in.md)), so a release
artifact normalizes identically wherever it is built.

Release CI runs the normalization oracle, which needs `libutf8proc`:

```sh
cmake -S . -B build/release \
  -DCMAKE_BUILD_TYPE=Release \
  -DMERKMAL_REQUIRE_UTF8PROC=ON
```

A move to a new Unicode version is a data change: `src/generated/unicode_data.c`
is regenerated with an interpreter carrying that version, the oracle is run
against a utf8proc of the same version, and the change is recorded in the
changelog. The Unicode version (`merkmal.UNICODE_VERSION`) is part of what
identifies a result, and is not included in the semantic fingerprint.

## Supported C toolchains

The C core is C99 and is expected to build with:

- GCC 11 or newer on Linux;
- Clang 14 or newer on Linux and macOS;
- Apple Clang from supported macOS and Xcode releases.

MSVC is not a release target. The source uses no C extensions, but Windows
packaging and DLL import and export are not tested.

## Release artifacts

- A source distribution, which includes the generated tables in
  `src/generated/`, so that building the C library needs no Python
  ([ADR 0003](adr/0003-generated-artifacts-are-committed.md)).
- The native C install tree, through the CMake install rules.
- Python wheels for the stable ABI from CPython 3.12 (`cp312-abi3`), built
  for Linux on x86-64 and AArch64 (`.github/workflows/wheels.yml`); other
  platforms install from the source distribution.

## Stability

From 1.0.0, merkmal follows semantic versioning for its interfaces:

- **C API and ABI.** Within a major version, nothing declared in
  `include/merkmal.h` is removed or changes its signature or meaning; a
  minor release only adds. `mk_status` values are appended, never
  renumbered. The structs the caller allocates begin with `struct_size` and
  only grow at the end, so a program compiled against 1.0 runs against any
  1.x library ([C API guide](../guide/c-api.md#structs-the-caller-allocates)).
  The shared library's SONAME is `libmerkmal.so.1`, and the CMake package
  accepts any 1.x for `find_package(merkmal 1.0)`. `mki_` names are internal
  and carry no promise.
- **Python and R.** The public names, signatures and result types of the
  `merkmal` Python package and the R package are stable within a major
  version; a minor release adds functions, keyword arguments and result
  fields only at the end. The `merkmal` command line's `--json`, `--jsonl` and
  `--tsv` output is stable; its human output is not.
- **Results.** A result is identified by the semantic fingerprint, not by the
  package version ([semantic fingerprint](../method/semantic-fingerprint.md)).
  Any change to a distance, coverage, bound, feature set or query result
  bumps the behavior version that every fingerprint carries, and is marked
  **Breaking** in the changelog, also in a minor release (a bug fix is a
  change of results); a patch release changes no result. Two runs whose
  fingerprints agree give the same numbers.
- **Data.** A change to a bundled table is a new model version with its own
  entry in the changelog (Data releases, below).

## Version numbers

A release bumps the version wherever it is written: `project(VERSION ...)` in
`CMakeLists.txt`, `MK_VERSION_*` in `include/merkmal.h` (and its copy in the R
package, through `tools/sync_r_sources.py`), `pyproject.toml`,
`python/merkmal/__init__.py`, `r/DESCRIPTION`, `CITATION.cff` (with
`date-released`), `PROJECT_NUMBER` in `Doxyfile`, the build identity in
`docs/guide/c-api.md`, the `merkmal_version()` row in
`docs/guide/webassembly.md`, the placeholder of the bug-report form, and the
release's heading in `CHANGELOG.md`; then `web/build-wasm.sh` rebuilds the
demo, which embeds it. `python tools/check_version.py` (in CI) fails, naming
the file, if any of them disagrees with the header. The C smoke test also
fails if the header and CMake disagree, and the Python and R tests fail if
the package version and the linked library disagree.

## Validation gates

Before a release is tagged, the following pass:

- the C tests with `MERKMAL_REQUIRE_UTF8PROC=ON`;
- the C tests of a shared-library build;
- the CMake and pkg-config consumer tests against an installed tree;
- the C library under the sanitizers;
- the Python tests;
- `python tools/sync_r_sources.py --check`, and `R CMD check` of the R
  package;
- the wheel build, and the wheel contains only the package files;
- `python tools/validate_models.py` (required fields, exact identifier
  matching, feature coverage, geometry node resolution, provenance);
- `python tools/contrast_baseline.py --check`: no undeclared zero-distance
  pair, and no label unable to affect a distance;
- `python tools/generate_notice.py --check`, so that `NOTICE` matches the
  provenance manifests;
- `python tools/regenerate_golden.py --check`, `python tools/record_queries.py
  --check` and `python tools/record_bindings.py --check`;
- `python tools/check_version.py`.

## Data releases

A data release is separate from a code release, because it changes observable
numbers even when no code changed.

- Any change to `data/models/`, `data/geometries/` or `data/diacritics/` that
  moves a distance or a feature set is a **major** model version, not a patch.
  `CHANGELOG.md` states what moved and why.
- Golden fixtures are regenerated with `tools/regenerate_golden.py`, and the
  diff is reviewed before it is accepted: those values are the library's
  contract. A change to them, from data or from code, needs
  `MKI_BEHAVIOR_VERSION` in `src/fingerprint.h` bumped first; the script
  refuses otherwise, so that the semantic fingerprint identifies the new
  results.
- `data/models/*/provenance.json` is re-stamped (the input hashes are
  checked; `tools/generate_notice.py --restamp`) and `NOTICE` regenerated.
- A change to the PHOIBLE data is re-verified against the release its
  manifest pins:

  ```sh
  tools/rebuild_phoible_inventory.py <cldf/parameters.csv> --check
  ```

  The P-base tables are rebuilt from P-base's data archive the same way, and
  re-verified with:

  ```sh
  tools/rebuild_pbase_inventories.py <pbase/ipa2allfeatures.csv> --check
  ```

  The CLTS-based inventories (`distinctive`, `descriptive`) are re-verified
  against the CLTS release their manifests pin:

  ```sh
  tools/rebuild_clts_inventory.py <clts/data/sounds.tsv> --check
  ```

  These checks are not in CI, because they need the upstream files and a
  build should not depend on the network. They are the only checks that the
  tables still agree with upstream cell by cell.
- **A distribution that bundles the data tables is not MIT-only.** Its license
  expression is `MIT AND CC-BY-4.0 AND CC-BY-SA-3.0 AND CC-BY-NC-SA-4.0`, and
  it agrees in `pyproject.toml`, `setup.py`, `NOTICE` and the README
  ([ADR 0004](adr/0004-mit-for-code-upstream-terms-for-data.md)).
- PHOIBLE and the four P-base models are redistributed under their upstream
  terms, `CC-BY-SA-3.0` and `CC-BY-NC-SA-4.0`. No permission to relicense them
  has been granted; they are not relicensed without a recorded grant from
  the rights holders.
- A field marked `UNVERIFIED` in a provenance manifest is established from
  the source before the next data release, not inferred from file names.
