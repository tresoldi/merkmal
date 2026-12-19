#' Registries of feature systems
#'
#' A registry holds the built-in feature systems and any categorical or valued
#' models added at run time. Functions that take a `registry` use a shared
#' built-in registry when it is `NULL`, so most code never creates one. These
#' are the Python package's `Registry()` and `Registry.add_model_text()`.
#'
#' A model is given in merkmal's line-oriented text format: a header naming
#' the model, then one `grapheme` row per segment with its feature labels. A
#' row that names `consonant` or `vowel` receives the class and articulator
#' labels that the compiled tables carry. Validation is strict unless the
#' model says `@validation permissive`.
#'
#' @param registry A registry from `registry()`.
#' @param text The model, as one string.
#' @return `registry()` a new registry; `add_model_text()` the registry,
#'   invisibly, after adding the model (an error names the line and token
#'   that made a model fail).
#' @export
#' @examples
#' reg <- registry()
#' add_model_text(reg, paste(
#'   "@model toy", "@type categorical",
#'   "grapheme p consonant voiceless bilabial stop",
#'   "grapheme t consonant voiceless alveolar stop",
#'   "grapheme b consonant voiced bilabial stop",
#'   sep = "\n"
#' ))
#' distance(c("b", "t"), "p", system = "toy", registry = reg)
registry <- function() {
  structure(list(ptr = .Call(r_mk_registry_new)), class = "merkmal_registry")
}

#' @rdname registry
#' @export
add_model_text <- function(registry, text) {
  if (!inherits(registry, "merkmal_registry")) {
    stop("merkmal: add_model_text: `registry` must come from registry()", call. = FALSE)
  }
  text <- .strings(text, "text")
  if (length(text) > 1) {
    text <- paste(text, collapse = "\n")
  }
  .Call(r_mk_registry_add_model, registry$ptr, text)
  invisible(registry)
}

#' @export
print.merkmal_registry <- function(x, ...) {
  cat("<merkmal registry>", paste(list_systems(registry = x), collapse = ", "), "\n")
  invisible(x)
}

#' Feature systems
#'
#' `list_systems()` names the systems of a registry, built-in ones first.
#' `system_kind()` says whether a system is `"categorical"` (segments are sets
#' of labels) or `"valued"` (segments have `+`, `-`, `0` or unknown values on a
#' fixed set of features). `inventory()` lists the graphemes of the
#' system's own table; segments derived from them (a base with diacritics, a
#' diphthong) are read too but not listed. `weight_presets()` names the
#' presets `node_weights` accepts.
#'
#' @param system Name of a feature system. An unknown name is an error that
#'   lists the valid ones.
#' @param registry A registry from [registry()], or `NULL` for the built-in
#'   systems.
#' @return A character vector, or for `system_kind()` a string.
#' @export
#' @examples
#' list_systems()
#' system_kind("phoible")
#' head(inventory("distinctive"))
#' weight_presets()
list_systems <- function(registry = NULL) {
  .Call(r_mk_list_systems, .registry_ptr(registry))
}

#' @rdname list_systems
#' @export
system_kind <- function(system = "descriptive", registry = NULL) {
  .Call(r_mk_system_kind, .registry_ptr(registry), system)
}

#' @rdname list_systems
#' @export
inventory <- function(system = "descriptive", registry = NULL) {
  .Call(r_mk_inventory, .registry_ptr(registry), system)
}

#' @rdname list_systems
#' @export
weight_presets <- function() {
  .Call(r_mk_weight_presets)
}
