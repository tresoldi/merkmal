# Contributing to merkmal

Bug reports, questions about results and pull requests are welcome. This file
covers how to build and test the project, what a change has to keep true, and
what goes into a commit and a pull request. The conventions of the C sources
are in [docs/development/style.md](docs/development/style.md), and the design
decisions that are easy to undo by accident are recorded in
[docs/development/adr/](docs/development/adr/).

## Reporting a problem

Open an issue with the form for bug reports. A report about a feature or a
distance is easiest to act on with the merkmal version, the system, the exact
input, the result you expected, and the semantic fingerprint
(`merkmal.system_fingerprint(system)` in Python,
`mk_system_semantic_fingerprint` in C), which identifies the data and the scoring policy behind a result.

## Building and testing

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DMERKMAL_WERROR=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

```sh
python -m pip install -e ".[dev]"
python -m pytest python/tests -q
```

The R package is built from a copy of the C core kept in `r/src/merkmal/`:

```sh
python tools/sync_r_sources.py
R CMD build r && R CMD check --no-manual merkmal_*.tar.gz
```

## Checks

CI (`.github/workflows/ci.yml`) runs all of these. Run the ones your change
touches; [docs/development/style.md](docs/development/style.md), Building and
checking, has the full table with the build options.

| After changing | Run |
| --- | --- |
| C sources | the build above with GCC and with Clang, and with `-DMERKMAL_ENABLE_SANITIZER=address` and `=undefined`; `tools/check_format.sh`; `tools/run_static_analysis.sh` |
| `data/`, `tools/` or `src/generated/builtin_data.h` | `python tools/check_generated_data.py` |
| anything that can move a result | `python tools/regenerate_golden.py --check`, `python tools/record_queries.py --check`, `python tools/record_bindings.py --check`, `python tools/validate_models.py`, `python tools/contrast_baseline.py --check`, `python bench/record_provenance.py --check` |
| `src/`, `include/`, `NOTICE` or `tests/golden/` | `python tools/sync_r_sources.py --check`, `python tools/generate_notice.py --check` |
| `src/`, `include/`, `web/` or `CMakeLists.txt` | `python tools/wasm_inputs.py --check`; if it fails, rebuild with `web/build-wasm.sh` (needs Emscripten) |
| Python | `python -m ruff check python/merkmal python/tests python/typology tools bench setup.py` and `python -m mypy python/merkmal` |
| `r/` | `R CMD check` as above |
| the version | `python tools/check_version.py` (every file that states it agrees) |

## Boundaries

- `include/merkmal.h` is the whole public API. The Python extension
  (`python/src/merkmal_module.c`), the R bindings (`r/src/merkmal_r.c`) and
  the WebAssembly adapter (`web/merkmal_wasm.c`) include it and nothing else
  from `src/`
  ([ADR 0001](docs/development/adr/0001-c-api-is-the-canonical-interface.md)).
- `mk_` names are public and `mki_` names internal; the `public_symbols` test
  fails on a leak.
- The canonical data is in `data/models/`, `data/geometries/` and
  `data/diacritics/`. Changing it changes distances, golden fixtures and
  semantic fingerprints; follow
  [docs/development/release-policy.md](docs/development/release-policy.md),
  Data releases.
- The C library and the Python extension have no runtime dependency. A new
  dependency has to solve a hard problem, provide interoperability, or remove
  more code and risk than it adds, and is recorded in the release policy.
- Code is MIT; the data keep their upstream terms
  ([ADR 0004](docs/development/adr/0004-mit-for-code-upstream-terms-for-data.md)).
  Do not change a license or a license expression.

## Generated files

Generated files are committed
([ADR 0003](docs/development/adr/0003-generated-artifacts-are-committed.md))
and never edited by hand:

| Files | Regenerate with |
| --- | --- |
| `src/generated/*.c` | `python tools/generate_c_data.py` (and with `--profile cc-by`), `python tools/generate_unicode_data.py` |
| `tests/golden/*.tsv` | `python tools/regenerate_golden.py`; if the fixtures change, bump `MKI_BEHAVIOR_VERSION` in `src/fingerprint.h` first, or the script refuses to record them |
| `tests/golden/queries.tsv` (results only; the inputs are kept) | `python tools/record_queries.py` |
| `tests/golden/bindings.tsv` (from the cases in the script) | `python tools/record_bindings.py` |
| `NOTICE` | `python tools/generate_notice.py` |
| `web/merkmal.js`, `web/merkmal.wasm`, `web/BUILD_INFO` | `web/build-wasm.sh` |
| `r/src/merkmal/`, `r/src/Makevars`, `r/inst/NOTICE`, `r/tests/testthat/golden/` | `python tools/sync_r_sources.py` |
| `r/man/*.Rd`, `r/NAMESPACE` | `roxygen2::roxygenise("r")` |

## Commits and pull requests

- One concern per commit. A reformat goes in a commit of its own.
- A user-visible change gets an entry under Unreleased in
  [CHANGELOG.md](CHANGELOG.md), a heading added at the top if there is
  none. A change to a public signature or to the
  value of an `mk_status` is marked **Breaking**; statuses are appended, never
  renumbered.
- A fixed bug leaves a test that fails without the fix.
- Do not skip, disable or weaken a test to make a change pass, and do not
  restyle code you are not otherwise changing.
- Code comments describe the code as it is; what changed, and why, goes in
  the commit message and the changelog.
