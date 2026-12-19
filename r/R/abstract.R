#' Abstract segments
#'
#' An abstract segment is a feature bundle with no grapheme as its identity:
#' one cell per dimension of a system, each holding every value the segment
#' may have. It describes a reconstructed or underspecified sound ("a voiceless
#' stop, place unknown") and is compared with exact bounds over every
#' completion of the unspecified cells.
#'
#' Cells are written `0` (does not apply), `?` (unknown, applies), `*` (unknown,
#' may not apply), a value (`+`, `-`, a level, a label), alternatives `a|b`, a
#' range of levels `lo..hi`, or for a node group an exact set `l1&l2`; `|0` adds
#' "may not apply". A bundle is `column=cell;column=cell`, columns left out
#' are `*`, and blanks around names, cells, `=` and `;` are ignored. A
#' privative column of `descriptive` or `distinctive` (such as `nasal`, whose
#' values in `abstract_segment_columns()` are only `+`) takes `+` and `0`; `-`
#' there is an error, and `?` reads as `*`. An unknown column, a column given
#' twice or a cell that does not parse is an error naming it.
#'
#' These are the Python package's `AbstractSegment`, its constructors
#' (`from_grapheme`, `covering`, `columns`) and its methods (`cells`,
#' `with_cells`, `compare`, `compatible`, `compatible_graphemes`), as
#' functions taking the segment first.
#'
#' @param text A bundle in text form; `""` leaves every cell `*`.
#' @param grapheme A grapheme, for a fully specified bundle.
#' @param segment An abstract segment.
#' @param a An abstract segment.
#' @param b An abstract segment of the same system and registry, or a
#'   grapheme, read as its fully specified bundle.
#' @param ... For `with_cells()`, cells to replace, as `column = "cell"`; quote
#'   names that are not syntactic, such as `` `vowel_height` = "2..3" ``. Not
#'   used by `compare()`.
#' @param graphemes A non-empty character vector of graphemes to cover.
#' @param x A character vector of graphemes.
#' @param anchor `NULL`, or a character vector of graphemes that orders
#'   `compatible_graphemes()`: by dissimilarity to the grapheme, or the mean
#'   dissimilarity to several, ties in the order of the system's table.
#'   `NULL` uses the segment's own anchor: the grapheme of
#'   `abstract_segment_from_grapheme()` (kept by `with_cells()`), or the
#'   members of `abstract_segment_covering()`; a segment from text has none,
#'   and its compatible graphemes come in table order. The anchor is not part
#'   of the segment's identity.
#' @inheritParams distance
#' @return `abstract_segment()`, `abstract_segment_from_grapheme()`,
#'   `abstract_segment_covering()` and `with_cells()` an abstract segment
#'   (`with_cells()` returns a new one and keeps the anchor);
#'   `abstract_segment_columns()` a named list of the values each column can
#'   take, in column order; `cells()` a named character vector; `compare()` a
#'   list with `distance`, `coverage`, `minimum`, `maximum` and
#'   `comparability`; `compatible()` a logical vector; `compatible_graphemes()`
#'   the system's graphemes compatible with the segment, ranked by `anchor`
#'   (for display; the order never decides identity).
#' @export
#' @examples
#' # A voiceless stop at an unknown oral place
#' p <- abstract_segment_from_grapheme("p")
#' stop <- with_cells(p,
#'   labial_articulator = "*", coronal_articulator = "*", dorsal_articulator = "*",
#'   labial_place = "*", coronal_place = "*", dorsal_place = "*",
#'   anterior = "*", distributed = "*"
#' )
#' compatible(stop, c("p", "t", "k", "b", "a"))
#' compare(stop, "b")
#' names(abstract_segment_columns())[1:5]
abstract_segment <- function(text = "", system = "descriptive", registry = NULL) {
  text <- .strings(text, "text")
  .wrap_segment(.Call(r_mk_bundle_new, .registry_ptr(registry), system, text), system, registry)
}

#' @rdname abstract_segment
#' @export
abstract_segment_from_grapheme <- function(grapheme, system = "descriptive", registry = NULL) {
  ptr <- .registry_ptr(registry)
  grapheme <- .strings(grapheme, "grapheme")
  .wrap_segment(.Call(r_mk_bundle_from_grapheme, ptr, system, grapheme), system, registry,
                grapheme)
}

#' @rdname abstract_segment
#' @export
abstract_segment_covering <- function(graphemes, system = "descriptive", registry = NULL) {
  graphemes <- .strings(graphemes, "graphemes")
  if (length(graphemes) == 0L || anyNA(graphemes)) {
    stop("merkmal: abstract_segment_covering: graphemes must be non-empty without NA", call. = FALSE)
  }
  ptr <- .registry_ptr(registry)
  .wrap_segment(.Call(r_mk_bundle_covering, ptr, system, graphemes), system, registry,
                unique(graphemes))
}

#' @rdname abstract_segment
#' @export
abstract_segment_columns <- function(system = "descriptive", registry = NULL) {
  ptr <- .Call(r_mk_bundle_new, .registry_ptr(registry), system, "")
  columns <- .Call(r_mk_bundle_columns, ptr)
  values <- lapply(columns, function(col) .Call(r_mk_bundle_column_values, ptr, col))
  names(values) <- columns
  values
}

# `anchor`: the segments the bundle was made from, which rank
# compatible_graphemes() and are not part of its identity. `registry` is the
# one the segment was made in (NULL for the built-in systems).
.wrap_segment <- function(ptr, system, registry = NULL, anchor = character(0)) {
  structure(list(ptr = ptr, system = system, registry = registry, anchor = anchor),
            class = "merkmal_abstract_segment")
}

.segment_ptr <- function(segment) {
  if (!inherits(segment, "merkmal_abstract_segment")) {
    stop("merkmal: not an abstract segment", call. = FALSE)
  }
  segment$ptr
}

#' @rdname abstract_segment
#' @export
cells <- function(segment) {
  ptr <- .segment_ptr(segment)
  columns <- .Call(r_mk_bundle_columns, ptr)
  vapply(columns, function(col) .Call(r_mk_bundle_get, ptr, col), "")
}

#' @rdname abstract_segment
#' @export
with_cells <- function(segment, ...) {
  new <- list(...)
  current <- cells(segment)
  if (length(new) == 0) {
    return(segment)
  }
  if (is.null(names(new)) || any(names(new) == "")) {
    stop("merkmal: with_cells: cells must be named by column", call. = FALSE)
  }
  twice <- unique(names(new)[duplicated(names(new))])
  if (length(twice) > 0) {
    stop(sprintf("merkmal: with_cells: column '%s' given twice", twice[[1]]), call. = FALSE)
  }
  current[names(new)] <- vapply(new, function(v) enc2utf8(as.character(v)), "")
  text <- paste(paste0(names(current), "=", current), collapse = ";")
  ptr <- .Call(r_mk_bundle_new, .registry_ptr(segment$registry), segment$system, text)
  .wrap_segment(ptr, segment$system, segment$registry, segment$anchor)
}

#' @rdname abstract_segment
#' @export
compare.merkmal_abstract_segment <- function(a, b, node_weights = NULL, ...) {
  .no_dots(..., what = "compare")
  if (is.character(b) || is.factor(b)) {
    b <- abstract_segment_from_grapheme(b, a$system, a$registry)
  }
  if (!inherits(b, "merkmal_abstract_segment") || !identical(a$system, b$system) ||
      !identical(.registry_ptr(a$registry), .registry_ptr(b$registry))) {
    stop("merkmal: compare: abstract segments of different systems", call. = FALSE)
  }
  .Call(r_mk_bundle_compare, .segment_ptr(a), .segment_ptr(b), node_weights)
}

#' @rdname abstract_segment
#' @export
compatible <- function(segment, x) {
  .Call(r_mk_bundle_compatible, .segment_ptr(segment), .strings(x))
}

#' @rdname abstract_segment
#' @export
compatible_graphemes <- function(segment, anchor = NULL) {
  anchors <- if (is.null(anchor)) segment$anchor %||% character(0) else .strings(anchor, "anchor")
  tryCatch(
    .Call(r_mk_bundle_compatible_graphemes, .segment_ptr(segment), anchors),
    error = function(e) {
      read <- diagnose(anchors, segment$system, segment$registry)
      if (any(!read$ok)) {
        stop(sprintf("merkmal: compatible_graphemes: %s '%s' (anchor)",
                     .grapheme_problem(read$status[!read$ok][[1]]), anchors[!read$ok][[1]]),
             call. = FALSE)
      }
      stop(e)
    }
  )
}

#' @export
as.character.merkmal_abstract_segment <- function(x, ...) {
  .Call(r_mk_bundle_text, x$ptr)
}

#' @export
format.merkmal_abstract_segment <- function(x, ...) {
  as.character(x)
}

#' @export
print.merkmal_abstract_segment <- function(x, ...) {
  cat("<merkmal abstract segment, ", x$system, ">\n", as.character(x), "\n", sep = "")
  invisible(x)
}
