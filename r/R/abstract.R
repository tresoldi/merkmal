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
#' "may not apply". A bundle is `column=cell;column=cell`, and columns left out
#' are `*`. A privative column of `descriptive` or `distinctive` (such as
#' `nasal`, whose `column_values()` are only `+`) takes `+` and `0`; `-` there is
#' an error, and `?` reads as `*`.
#'
#' @param text A bundle in text form; `""` leaves every cell `*`.
#' @param grapheme A grapheme, for a fully specified bundle.
#' @param segment,a,b Abstract segments.
#' @param column A column name, from `segment_columns()`.
#' @param ... Cells to replace, as `column = "cell"`; quote names that are not
#'   syntactic, such as `` `vowel_height` = "2..3" ``.
#' @param graphemes A non-empty character vector of graphemes to cover.
#' @param x A character vector of graphemes.
#' @inheritParams distance
#' @return `abstract_segment()`, `abstract_segment_from_grapheme()`,
#'   `abstract_segment_covering()` and `with_cells()` an abstract segment;
#'   `segment_columns()` and `column_values()` character vectors; `cells()` a
#'   named character vector; `compare_abstract()` a list with `distance`,
#'   `coverage`, `minimum`, `maximum` and `comparability`; `is_compatible()` a
#'   logical vector; `compatible_graphemes()` the system's graphemes compatible
#'   with the segment, nearest first (for display; the order never decides
#'   identity).
#' @export
#' @examples
#' # A voiceless stop at an unknown oral place
#' p <- abstract_segment_from_grapheme("p")
#' stop <- with_cells(p,
#'   labial_articulator = "*", coronal_articulator = "*", dorsal_articulator = "*",
#'   labial_place = "*", coronal_place = "*", dorsal_place = "*",
#'   anterior = "*", distributed = "*"
#' )
#' is_compatible(stop, c("p", "t", "k", "b", "a"))
#' compare_abstract(stop, abstract_segment_from_grapheme("b"))
abstract_segment <- function(text = "", system = "descriptive", registry = NULL) {
  ptr <- .registry_ptr(registry)
  text <- enc2utf8(text)
  made <- tryCatch(.Call(r_mk_bundle_new, ptr, system, text), error = function(e) e)
  if (inherits(made, "error")) {
    stop(.bundle_parse_failure(ptr, system, text) %||% conditionMessage(made), call. = FALSE)
  }
  .wrap_segment(made, system)
}

# Names the first cell of bundle text that does not parse, and why when it is
# `-` on a privative column (one whose only listed value is `+`); NULL if no
# single cell fails.
.bundle_parse_failure <- function(ptr, system, text) {
  for (item in strsplit(text, ";", fixed = TRUE)[[1L]]) {
    failed <- tryCatch({
      .Call(r_mk_bundle_new, ptr, system, item)
      FALSE
    }, error = function(e) TRUE)
    if (failed) {
      column <- trimws(sub("=.*$", "", item))
      cell <- if (grepl("=", item, fixed = TRUE)) sub("^[^=]*=", "", item) else ""
      return(paste0("merkmal: abstract segment: cell ", column, "=", cell, " does not parse",
                    .privative_hint(.wrap_segment(.Call(r_mk_bundle_new, ptr, system, ""), system), column, cell)))
    }
  }
  NULL
}

.privative_hint <- function(segment, column, cell) {
  if (!("-" %in% strsplit(cell, "|", fixed = TRUE)[[1L]])) {
    return("")
  }
  values <- tryCatch(column_values(segment, column), error = function(e) NULL)
  if (identical(values, "+")) {
    paste0("; ", column, " is privative: its segments have it (+) or lack it (0), ",
           "and '-' is not one of its values")
  } else {
    ""
  }
}

#' @rdname abstract_segment
#' @export
abstract_segment_from_grapheme <- function(grapheme, system = "descriptive", registry = NULL) {
  ptr <- .registry_ptr(registry)
  .wrap_segment(.Call(r_mk_bundle_from_grapheme, ptr, system, enc2utf8(grapheme)), system)
}

#' @rdname abstract_segment
#' @export
abstract_segment_covering <- function(graphemes, system = "descriptive", registry = NULL) {
  graphemes <- .strings(graphemes, "graphemes")
  if (length(graphemes) == 0L || anyNA(graphemes)) {
    stop("merkmal: abstract_segment_covering: graphemes must be non-empty without NA", call. = FALSE)
  }
  blank <- abstract_segment("", system = system, registry = registry)
  cols <- segment_columns(blank)
  domains <- lapply(cols, function(col) column_values(blank, col))
  names(domains) <- cols
  members <- lapply(graphemes, function(g) {
    cells(abstract_segment_from_grapheme(g, system = system, registry = registry))
  })
  out_cells <- character(length(cols))
  names(out_cells) <- cols
  for (col in cols) {
    domain <- domains[[col]]
    applies <- character(0)
    na_flag <- FALSE
    unknown_flag <- FALSE
    multi_flag <- FALSE
    for (member in members) {
      parts <- strsplit(member[[col]], "|", fixed = TRUE)[[1L]]
      for (part in parts) {
        if (part == "0") {
          na_flag <- TRUE
        } else if (part %in% c("?", "*")) {
          unknown_flag <- TRUE
          if (part == "*") na_flag <- TRUE
        } else if (grepl("..", part, fixed = TRUE)) {
          bounds <- strsplit(part, "..", fixed = TRUE)[[1L]]
          lo_i <- match(bounds[1L], domain)
          hi_i <- match(bounds[2L], domain)
          if (!is.na(lo_i) && !is.na(hi_i)) {
            applies <- union(applies, domain[seq.int(lo_i, hi_i)])
          }
        } else if (grepl("&", part, fixed = TRUE)) {
          multi_flag <- TRUE
        } else if (nzchar(part)) {
          applies <- union(applies, part)
        }
      }
    }
    if (unknown_flag || multi_flag) {
      cell <- "?"
    } else if (length(applies) > 0L) {
      cell <- paste(domain[domain %in% applies], collapse = "|")
    } else {
      cell <- ""
    }
    if (na_flag) {
      cell <- if (nzchar(cell)) paste0(cell, "|0") else "0"
    }
    out_cells[[col]] <- cell
  }
  text <- paste(paste0(cols, "=", unname(out_cells)), collapse = ";")
  abstract_segment(text, system = system, registry = registry)
}

.wrap_segment <- function(ptr, system) {
  structure(list(ptr = ptr, system = system), class = "merkmal_abstract_segment")
}

.segment_ptr <- function(segment) {
  if (!inherits(segment, "merkmal_abstract_segment")) {
    stop("merkmal: not an abstract segment", call. = FALSE)
  }
  segment$ptr
}

#' @rdname abstract_segment
#' @export
segment_columns <- function(segment) {
  .Call(r_mk_bundle_columns, .segment_ptr(segment))
}

#' @rdname abstract_segment
#' @export
column_values <- function(segment, column) {
  .Call(r_mk_bundle_column_values, .segment_ptr(segment), enc2utf8(column))
}

#' @rdname abstract_segment
#' @export
cells <- function(segment) {
  columns <- segment_columns(segment)
  vapply(columns, function(col) .Call(r_mk_bundle_get, .segment_ptr(segment), col), "")
}

#' @rdname abstract_segment
#' @export
with_cells <- function(segment, ...) {
  new <- list(...)
  if (length(new) == 0) {
    return(segment)
  }
  if (is.null(names(new)) || any(names(new) == "")) {
    stop("merkmal: cells must be named by column", call. = FALSE)
  }
  values <- vapply(new, function(v) enc2utf8(as.character(v)), "")
  ptr <- tryCatch(
    .Call(r_mk_bundle_with_cells, .segment_ptr(segment), enc2utf8(names(new)), unname(values)),
    error = function(e) {
      hints <- vapply(seq_along(values), function(i) {
        .privative_hint(segment, names(new)[[i]], values[[i]])
      }, "")
      stop(paste0(conditionMessage(e), paste(hints[nzchar(hints)], collapse = "")), call. = FALSE)
    }
  )
  .wrap_segment(ptr, segment$system)
}

#' @rdname abstract_segment
#' @export
compare_abstract <- function(a, b, node_weights = NULL) {
  .Call(r_mk_bundle_compare, .segment_ptr(a), .segment_ptr(b), node_weights)
}

#' @rdname abstract_segment
#' @export
is_compatible <- function(segment, x) {
  .Call(r_mk_bundle_compatible, .segment_ptr(segment), .strings(x))
}

#' @rdname abstract_segment
#' @export
compatible_graphemes <- function(segment, node_weights = NULL) {
  .Call(r_mk_bundle_compatible_graphemes, .segment_ptr(segment), node_weights)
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
