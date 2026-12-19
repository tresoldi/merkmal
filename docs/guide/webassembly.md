# Web interface and WebAssembly

merkmal compiles directly to WebAssembly with all seven built-in systems and
the Unicode 16.0.0 normalization tables linked in (`-sFILESYSTEM=0`). Nothing is
fetched at run time and no input leaves the browser.

## Browser application (`web/`)

The static application in [`web/`](../../web/) is deployed at
[merkmal.tresoldi.org](https://merkmal.tresoldi.org) and runs locally over any
static file server:

```sh
python3 -m http.server 8080 --directory web
```

Open `http://localhost:8080`. The header displays the linked library version
and the commit recorded in [`web/BUILD_INFO`](../../web/BUILD_INFO), and the
**Guide** button opens a step-by-step walkthrough with live *Try this* presets
that populate each tab.

### Controls and tabs

- **System selector:** switches between `distinctive`, `descriptive`,
  `phoible`, `pbase-spe`, `pbase-jfh`, `pbase-hc`, `pbase-uftc` and any runtime
  models registered in the current tab, showing whether the active system is
  `categorical` or `valued`. Switching systems immediately recomputes the active
  tab.
- **Register a custom model:** accepts both `@type categorical` and `@type
  valued` models in the [runtime model format](runtime-model-format.md). Strict
  validation runs in C (`mk_registry_add_model_text`), reporting the
  offending line and token if a label or `@feature` node is unknown. Models live
  in browser memory until the page is reloaded.
- **IPA keyboard:** inserts base symbols, combining marks, spacing modifiers,
  Chao digits (`⁰`–`⁵`), tone bars (`˥`–`˩`) and tie bars at the cursor of the
  most recently focused input field.
- **Features:** resolves one grapheme, displays its feature set (`voiceless`,
  `bilabial`, `stop` in categorical systems; `voice=-`, `labial=+` in valued
  ones) and renders the full `soundvectors`-encoded numeric vector (`+1`, `−1`,
  `0`, `?` for `NaN`, and four-decimal levels in `(0, 1]` for ordered scales;
  see [overview.md](overview.md#4-numeric-feature-vectors)). On a refused
  grapheme, it displays the status, longest valid prefix, offending character,
  and — when a canonical IPA rewrite resolves — the normalized form.
- **Distance:** computes `mk_system_segment_compare` on two graphemes,
  showing the four-decimal distance alongside its percentage coverage bar and a
  warning badge when comparability is `cross-tier` or `no-shared-dimension`.
- **Tokenizer:** splits an IPA transcription and highlights in red any token
  the selected system refuses, making coverage gaps visible before an alignment
  or clustering run. **System-aware** switches between `mk_system_tokenize_ipa`
  (longest match in the active system) and `mk_tokenize_ipa` (orthographic base
  characters); **Merge tones** runs `mk_merge_tone_digits` on superscript Chao
  digits and IPA tone letters.
- **Matrix:** parses up to 100 whitespace- or comma-separated segments and
  computes their symmetric pairwise distance matrix in one call
  (`mk_segment_distance_matrix`, each segment resolved once). Unrecognized segments are
  highlighted in the headers and produce `—` cells; lists longer than 100
  segments return an explicit error rather than silently truncating.
- **Queries & Edits:** the feature queries (`mk_system_matching`,
  `mk_system_shared_features`, `mk_minimal_matrix_new`) and abstract-segment
  edits: a grapheme's bundle with some cells changed, its compatible graphemes
  ranked by distance to an anchor, and the covering bundle of a set
  (`mk_bundle_*`).
- **Uncertain:** abstract segments and candidate sets compared with a segment
  or with each other, with exact bounds (`mk_bundle_compare`,
  `mk_candidates_compare`).
- **Natural Classes:** the natural classes of an inventory and the similarity
  of each pair of its segments (`mk_natural_classes_new`).

Inputs containing an embedded `U+0000` byte are rejected in `web/app.js` before
crossing Emscripten's `ccall` string boundary (`tests/wasm/app_nul_test.cjs`).

## Embedding WebAssembly in other applications

Two C-to-WebAssembly surfaces are available depending on how you link.

### 1. Linking the C ABI (`include/merkmal.h`)

Any C or C++ program compiled with Emscripten links `libmerkmal.a` and calls the
functions of [`include/merkmal.h`](../../include/merkmal.h) directly ([C API
guide](c-api.md); [ADR 0001](../development/adr/0001-c-api-is-the-canonical-interface.md)):

```sh
emcmake cmake -S . -B build/wasm \
  -DCMAKE_BUILD_TYPE=Release \
  -DMERKMAL_BUILD_TESTS=OFF \
  -DMERKMAL_USE_UTF8PROC=OFF
cmake --build build/wasm
```

Because normalization is compiled in, the WebAssembly build normalizes
identically to native C, Python and R builds; `MERKMAL_USE_UTF8PROC=OFF` merely
skips looking for the native test oracle.

### 2. Calling the JSON adapter (`web/merkmal_wasm.c`)

[`web/merkmal_wasm.c`](../../web/merkmal_wasm.c) wraps `merkmal.h` in
exported functions that return JSON (`createMerkmal()` in `web/merkmal.js`),
intended for browser tools that prefer JSON over manual pointer marshalling.
The basic ones:

| Export | Arguments | JSON response (`ok: true`) |
| --- | --- | --- |
| `merkmal_version()` | none | Static C string `"0.23.0"` (**do not** pass to `merkmal_free`) |
| `merkmal_list_systems()` | none | `{"ok":true,"systems":[{"name":...,"kind":...}, ...]}` |
| `merkmal_grapheme_features(sys, g)` | `string, string` | `{"ok":true,"grapheme":...,"features":[...],"vector":{"labels":[...],"values":[...]}}` (`NaN` serialized as `null`) |
| `merkmal_segment_distance(sys, a, b)` | `string, string, string` | `{"ok":true,"a":...,"b":...,"distance":...,"coverage":...,"comparability":...}` |
| `merkmal_tokenize(sys, text, merge_tones, system_aware)` | `string, string, number, number` | `{"ok":true,"segments":[{"grapheme":...,"recognized":true\|false}, ...]}` |
| `merkmal_distance_matrix(sys, csv)` | `string, string` | `{"ok":true,"segments":[...],"recognized":[...],"matrix":[[...]]}` (max 100 segments; unreadable pairs `null`) |
| `merkmal_normalize(g)` | `string` | `{"ok":true,"input":...,"normalized":...,"changed":true\|false}` |
| `merkmal_diagnose(sys, g)` | `string, string` | `{"ok":true,"status":...,"valid_prefix":...,"offending":...}` |
| `merkmal_register_model(text)` | `string` | `{"ok":true,"name":...}` |
| `merkmal_free(ptr)` | `number` | Releases any `char *` returned by a JSON function |

The others serve the remaining tabs and take the same kinds of arguments (a
system name, graphemes as a comma- or whitespace-separated list, a weight
preset and the missing-value policies as strings, `""` for the default):
`merkmal_reading`, `merkmal_segment_compare` (the full comparison detail),
`merkmal_distance_matrix_ex` (with weights and policies),
`merkmal_ascii_chao_digits`, `merkmal_weight_presets`,
`merkmal_system_fingerprint`, `merkmal_sha256`, `merkmal_system_inventory`;
abstract segments, `merkmal_bundle_columns`, `merkmal_bundle_from_grapheme`,
`merkmal_bundle_parse`, `merkmal_bundle_compare`, `merkmal_bundle_matching`
(compatible graphemes ranked by anchors), `merkmal_bundle_covering`; the
feature queries, `merkmal_matching`, `merkmal_shared_features`,
`merkmal_minimal_matrix`; and `merkmal_candidates_compare` and
`merkmal_natural_classes`. Their responses are read by `web/app.js`, and
`tests/wasm/` checks them against the committed build.

On error, each JSON-returning function returns `{"ok":false,"error":...}` with
optional `"detail"`, `"diagnosis"` (`{"valid_prefix":...,"offending":...}`) and
`"normalized"` fields. Floating-point numbers are serialized at full `double`
precision (`%.15g`). This adapter serves the browser application and is not a
versioned public ABI separate from `merkmal.h`.

## Rebuilding and verifying the committed bundle

`web/merkmal.js`, `web/merkmal.wasm` and `web/BUILD_INFO` are committed so the
site deploys as static files without a build step ([ADR
0003](../development/adr/0003-generated-artifacts-are-committed.md)). After any
change to `src/`, `include/`, `CMakeLists.txt`, `web/merkmal_wasm.c` or
`web/build-wasm.sh`, rebuild with Emscripten (CI pins Emscripten `7.0.0`):

```sh
./web/build-wasm.sh
python3 tools/wasm_inputs.py --check
./tests/wasm/run_node_smoke.sh
node tests/wasm/app_nul_test.cjs
```

`tools/wasm_inputs.py --check` hashes every source file read by the WebAssembly
build against `inputs_sha256` in `web/BUILD_INFO` and fails in CI if a source
change was committed without rebuilding `web/`.
