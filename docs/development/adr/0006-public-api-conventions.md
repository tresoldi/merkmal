# 0006. `_new`/`_free` names and NUL-terminated strings in the public API

## Context

The house standard lists `_create`/`_destroy` among its ownership names and
prefers pointer plus length over NUL termination for text.

## Decision

This project keeps its own conventions, consistently:

- Constructors are `_new` (`mk_registry_new_builtin`, `mk_bundle_new`) and
  destructors `_free` (`mk_registry_free`, `mk_string_list_free`,
  `mk_string_free`). Every destructor accepts NULL. Renaming them would be a
  breaking change to every caller for no gain in clarity, since the vocabulary
  is uniform.
- Graphemes and short text are NUL-terminated UTF-8. A function that takes
  a buffer callers may hold without a terminator takes its length instead
  (`mk_registry_add_model_text`). Every binding refuses a string with an
  embedded NUL before it reaches the library, so truncation cannot happen
  silently.
- One entry point per operation. Variants are options, not functions: a
  scoring call takes an `mk_score_options`, and an optional output is a
  pointer that may be `NULL` (as `mk_registry_add_model_text` takes its name
  and diagnostic outputs), rather than an `_ex` or `_with_` sibling.
- A struct the caller allocates and the library reads or fills begins with
  `size_t struct_size`, set by its `_init` function, so that it can gain
  fields after 1.0 without breaking compiled callers.

## Consequences

- New public functions follow `_new`/`_free`, and take a length when a
  caller is likely to hold a buffer.
- A new option is a field appended to an options struct, and a new result a
  field appended to a result struct, not a new function.
- Revisit pointer-plus-length for graphemes if a caller appears that cannot
  supply a terminated string.
