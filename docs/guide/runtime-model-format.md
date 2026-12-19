# Runtime model format

`mk_registry_add_model_text` accepts a complete caller-supplied model as a
UTF-8 text buffer. The format is line-oriented, so that a model can be read,
compared and searched with ordinary text tools. A UTF-8 byte order mark at the
start of the text, which some editors write, is skipped.

Both `@type categorical` and `@type valued` models are supported. Other model
types are refused with `MK_ERR_UNSUPPORTED_MODEL`.

## Syntax

Categorical models:

```text
@format_version 1
@model NAME
@type categorical
@geometry merkmal-default
grapheme GRAPHEME FEATURE...
```

Valued models:

```text
@format_version 1
@model NAME
@type valued
@geometry merkmal-default
@feature FEATURE NODE
grapheme GRAPHEME FEATURE=STATE...
```

Rules:

- Blank lines are ignored.
- Lines whose first non-space character is `#` are comments.
- Fields are separated by ASCII whitespace.
- `@model` is required, appears once, and gives one name: the system's name
  in the registry.
- `@type categorical` or `@type valued` is required and appears once.
- `@geometry merkmal-default` selects the geometry compiled into the library
  (see [geometry.md](../method/geometry.md)). It is optional, since this is
  the only geometry available. Any other name is refused with
  `MK_ERR_UNSUPPORTED_MODEL`; geometry files are not loaded at run time.
- `@validation strict` (the default) or `@validation permissive` selects how
  the model is checked; see [Validation](#validation).
- `@format_version 1` declares the version of this text format. It is
  optional, and a model without it is read as version 1. A model that declares
  a newer version than the library reads is refused with
  `MK_ERR_UNSUPPORTED_MODEL` and a diagnostic, rather than read as if it were
  this format, since a later version may give an existing line a new meaning.
  A value that is not a positive integer is `MK_ERR_PARSE`. The declaration is
  recommended for any model kept in a file.
- In a `@type valued` model, one or more `@feature FEATURE NODE` declarations
  define the model's feature columns and map each column to a node of the
  geometry (`Root`, `Laryngeal`, `Manner`, `Place`, `Coronal`, `Labial`,
  `Dorsal`, `Pharyngeal`, ...), setting its base weight to `1 / depth(NODE)`.
  Duplicate `@feature` names and `@feature` lines inside a categorical model
  are refused with `MK_ERR_PARSE`.
- At least one `grapheme` row is required. `+` cannot be a grapheme: it marks
  a word boundary for the tokenizers and is never looked up. The grapheme is
  normalized into a lookup key exactly as a query is, so a row may be written
  precomposed (`ã`) or decomposed, and either spelling matches at lookup time.
  The source conventions also apply: a row written `ʧ` is reachable as `tʃ`.
- In a `@type categorical` model, each `grapheme` row supplies one or more
  feature labels; a label written twice on a row is one label. A row that names
  `consonant` or `vowel` is given the class and articulator labels that a
  compiled row with the same labels carries (`consonantal` or `vocoid`,
  `sonorant` or `obstruent`, `continuant` or `non-continuant`, the coronal
  `anterior` and `distributed` values, and `labial`, `coronal`, `dorsal`,
  `guttural`; see [geometry.md](../method/geometry.md)), so that
  `grapheme p consonant voiceless bilabial stop` scores as the compiled `p`
  does. A row naming neither is kept as written.
- In a `@type valued` model, each token after the grapheme is `FEATURE=STATE`,
  with `STATE` one of `+`, `-`, `0` (inapplicable), `?` (unknown), `.`
  (unspecified), or `n`/`o`/`x` (neutral). Assigning the same feature twice on
  one row is `MK_ERR_PARSE`. Declared features omitted on a row default to
  `FEATURE=.`, and per-diacritic feature effects are learned from the model's
  inventory rows using the same rule as compiled valued models (requiring at
  least three minimal pairs and 50% reproduction).
- `feature` rows (without `@`) are accepted for readability in categorical
  models and have no effect on scoring.
- Under strict validation any other line is an error.

## Validation

Validation is **strict by default**. A strict model must satisfy the following
conditions:

- in a categorical model, every feature on every `grapheme` row is known to the
  geometry and every grapheme carries at least one scored feature;
- in a valued model, every `@feature` names a node in the geometry, every
  `FEATURE=STATE` on a `grapheme` row names a declared `@feature`, and every
  grapheme carries at least one comparable feature value (`+`, `-`, `n`, `o` or
  `x`);
- no grapheme is declared twice;
- every line is a recognized directive, a comment, a `grapheme` row or a
  `feature` row.

The first two conditions guard against a silent failure. A feature the
geometry does not know reaches no scoring dimension, so a model built from
such features would register and then return `0.0` for every comparison,
which cannot be told apart from "these segments are identical".

`@validation permissive` disables the unknown-feature, unknown-node,
comparable-row, duplicate-grapheme and unknown-directive checks for exploratory
work.

`mk_registry_add_model_text` returns the diagnostic as an owned string, so
that a caller can report which line and token were rejected. The Python
wrapper raises `merkmal.ParseError` (both a `ValueError` and a `NativeError`)
with the same diagnostic in its message.

## Examples

```text
# Minimal categorical model
@model toy
@type categorical
@geometry merkmal-default

grapheme X consonant voiceless bilabial stop
grapheme Y vowel open front unrounded
```

```text
# Minimal valued model
@format_version 1
@model mini-spe
@type valued
@geometry merkmal-default

@feature syllabic Root
@feature voice Laryngeal
@feature labial Labial

grapheme p syllabic=- voice=- labial=+
grapheme b syllabic=- voice=+ labial=+
grapheme a syllabic=+ voice=+ labial=-
```

```c
mk_registry *registry = NULL;
const mk_system *sys = NULL;

mk_registry_new_builtin(&registry);
mk_registry_add_model_text(registry, model_text, strlen(model_text), NULL, NULL);
mk_registry_get_system(registry, "mini-spe", &sys);
```

## Errors

- Missing `@model`, missing `@type`, missing `@feature` in a valued model, or
  no `grapheme` rows: `MK_ERR_PARSE`.
- A `@type` other than `categorical` or `valued`, a `@geometry` other than
  `merkmal-default`, or a `@format_version` newer than the library reads:
  `MK_ERR_UNSUPPORTED_MODEL`.
- A `grapheme` row with no features, malformed `FEATURE=STATE` syntax or
  duplicate feature assignment in a valued model, duplicate `@feature`, or a
  malformed directive argument: `MK_ERR_PARSE`.
- Strict validation failure (unknown feature or geometry node, undeclared
  `@feature`, grapheme without a scored/comparable feature, duplicate grapheme,
  unrecognized line): `MK_ERR_PARSE`.
- A model name already in the registry: `MK_ERR_DUPLICATE_SYSTEM`.
- An embedded NUL byte within `model_text_length`: `MK_ERR_PARSE`.
- Allocation failure: `MK_ERR_OOM`.

With a `diagnostic_out`, `mk_registry_add_model_text` gives a message naming
the offending line and token in addition to the status code.
