# Custom models

The seven built-in models are compiled into the library. Callers can register
additional models at run time through a registry — in C, Python, R, or the
browser application — without rebuilding anything. The library never reads
environment variables or searches implicit directories on disk; a model is
passed explicitly as UTF-8 text.

The line-oriented grammar and its error conditions are specified in
[runtime-model-format.md](runtime-model-format.md); the geometry nodes and
feature labels it references are documented in
[geometry.md](../method/geometry.md).

## Choosing between categorical and valued runtime models

Both `@type categorical` and `@type valued` models are supported at run time:

- **Use `@type categorical`** when describing an inventory by IPA articulatory
  terms (`consonant voiceless bilabial stop`, `vowel close front unrounded`) and
  wanting the resolver's productive rules (combining diacritics, Chao tones,
  untied affricates, diphthongs and clusters where base segments are present).
  Rows containing `consonant` or `vowel` automatically receive the derived major
  class and articulator labels (`consonantal`/`vocoid`, `obstruent`/`sonorant`,
  `continuant`/`non-continuant`, `anterior`, `distributed`, `labial`, `coronal`,
  `dorsal`, `guttural`) that compiled categorical rows carry.
- **Use `@type valued`** when testing an explicit `+`/`-`/`0`/`?` feature matrix
  from a paper or phonological description. Each feature is attached to a node
  of the geometry (`@feature voice Laryngeal`) so its weight (`1 / depth`) and
  behavior under `node_weights` presets follow from the tree, and comparison skips
  inapplicable (`0`) and unknown (`?`, `.`) cells just as `phoible` and
  `pbase-*` do. If the model includes modified rows beside plain ones (`t` and
  `tʰ` across at least three minimal pairs with ≥ 50% agreement), the resolver
  learns that diacritic's feature effect for the remaining bases.

```text
# Categorical model
@format_version 1
@model proto-abc
@type categorical
@geometry merkmal-default

grapheme p consonant voiceless bilabial stop
grapheme b consonant voiced bilabial stop
grapheme a vowel open front unrounded
```

```text
# Valued model
@format_version 1
@model laryngeal-sketch
@type valued
@geometry merkmal-default

@feature syllabic Root
@feature voice Laryngeal
@feature spread Laryngeal
@feature labial Labial

grapheme p  syllabic=- voice=- spread=- labial=+
grapheme pʰ syllabic=- voice=- spread=+ labial=+
grapheme b  syllabic=- voice=+ spread=- labial=+
grapheme a  syllabic=+ voice=+ spread=0 labial=-
```

## Validation

Validation is **strict by default**: every categorical label must reach a
scoring dimension (or declared metadata entry) of the geometry, every `@feature`
in a valued model must name a real geometry node, every grapheme must carry at
least one scored or comparable feature, and duplicate graphemes or unrecognized
directives are refused. Without strict validation, a typo (`bilabail` or
`Labail`) would register without complaint and contribute zero to every
comparison.

Add `@validation permissive` only when sketching incomplete tables where
unscored annotations are intentional.

## Registering a model in each interface

In **C**, pass the text and its length to `mk_registry_add_model_text`, with a
place for a line-level diagnostic on failure:

```c
char *diag = NULL;
mk_status st = mk_registry_add_model_text(registry, model_text, strlen(model_text), NULL, &diag);
if (st != MK_OK) {
    fprintf(stderr, "%s: %s\n", mk_status_string(st), diag ? diag : "");
    mk_string_free(diag);
}
```

In **Python**, instantiate `merkmal.Registry()` and optionally attach a
provenance `manifest` (`name`, `version`, `source`, `interpretation`,
`license`), which is validated before registration and embedded in
`Registry.operation_fingerprint()`:

```python
import merkmal

reg = merkmal.Registry()
reg.add_model_text(
    model_text,
    manifest={
        "name": "proto-abc",
        "version": "1.0.0",
        "source": "Field notes (2026)",
        "interpretation": "phonemic",
        "license": "CC-BY-4.0",
    },
)
reg.distance("p", "b", system="proto-abc")
```

In **R**, create a registry with `registry()`, register the text with
`add_model_text()`, and pass `registry = reg` to any segment, distance, vector,
abstract-segment or fingerprint function:

```r
reg <- registry()
add_model_text(reg, model_text)
distance("p", "b", system = "proto-abc", registry = reg)
```

In the **browser application**, open *Register a custom model*, paste either a
categorical or valued model, and click *Register*; the model appears in the
*System* selector for the life of the open tab.
