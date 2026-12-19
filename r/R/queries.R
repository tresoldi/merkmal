#' Feature queries over a system's inventory
#'
#' `matching()` returns the graphemes of a system's inventory that satisfy a
#' feature specification. `shared_features()` returns the single-valued feature
#' specifications common to every segment in a set. `minimal_matrix()` finds a
#' smallest set of columns that distinguishes every distinguishable pair of
#' segments.
#'
#' @param query Either a bundle string (`"vocoid=-;voice=-;continuant=+"`) or a
#'   named character vector (`c(vocoid = "-", voice = "-", continuant = "+")`).
#' @param exact Logical; when `FALSE` (default), omitted columns are `"*"`
#'   (unknown and may not apply). When `TRUE`, omitted columns are `"0"`
#'   (must not apply).
#' @param graphemes A non-empty character vector of graphemes.
#' @inheritParams list_systems
#' @details Each function is one call to the C library (`mk_system_matching`,
#'   `mk_system_shared_features`, `mk_minimal_matrix_new`), as in Python.
#'   `minimal_matrix()` searches exactly for up to 40 distinct segments and
#'   returns, among the smallest sets of columns, the first in the system's
#'   column order; beyond that, or past 500,000 search nodes, the set is
#'   greedy.
#' @return
#' - `matching()`: a character vector of the matching graphemes, in the order of
#'   the system's table (placeholder rows and tones left out).
#' - `shared_features()`: a named character vector of shared single-valued
#'   columns, in column order.
#' - `minimal_matrix()`: an object of class `"merkmal_minimal_matrix"` (a list
#'   with `columns`, `table` [character matrix], `method` [`"exact"` or
#'   `"greedy"`], and `indistinguishable` [list of character vectors]).
#'   A group in `indistinguishable` is a largest set of segments that no column
#'   tells apart pairwise (a maximal clique): with an unknown cell, "differs in
#'   no column" is not transitive, so a segment can be in two groups, and two
#'   segments in no common group differ in some column. Members are in input
#'   order; groups are ordered by their members' positions.
#' @export
#' @examples
#' found <- matching(c(vocoid = "-", voice = "-", continuant = "+"))
#' all(c("f", "s", "x") %in% found)
#' shared_features(c("t", "d", "s"))
#' minimal_matrix(c("p", "b", "m"))
matching <- function(query, system = "descriptive", exact = FALSE, registry = NULL) {
  if (is.character(query) && length(query) == 1L && is.null(names(query))) {
    text <- query
  } else if (is.character(query) && !is.null(names(query)) && all(nzchar(names(query)))) {
    text <- paste(paste0(names(query), "=", unname(query)), collapse = ";")
  } else {
    stop("merkmal: `query` must be a single bundle string or a named character vector", call. = FALSE)
  }
  ptr <- .registry_ptr(registry)
  text <- enc2utf8(text)
  tryCatch(
    .Call(r_mk_matching, ptr, system, text, isTRUE(exact)),
    error = function(e) {
      stop(.bundle_parse_failure(ptr, system, text) %||% conditionMessage(e), call. = FALSE)
    }
  )
}

.set_graphemes <- function(graphemes, what) {
  graphemes <- .strings(graphemes, "graphemes")
  if (length(graphemes) == 0L || anyNA(graphemes)) {
    stop(sprintf("merkmal: %s: graphemes must be non-empty without NA", what), call. = FALSE)
  }
  graphemes
}

#' @rdname matching
#' @export
shared_features <- function(graphemes, system = "descriptive", registry = NULL) {
  graphemes <- .set_graphemes(graphemes, "shared_features")
  .Call(r_mk_shared_features, .registry_ptr(registry), system, graphemes)
}

#' @rdname matching
#' @export
minimal_matrix <- function(graphemes, system = "descriptive", registry = NULL) {
  graphemes <- .set_graphemes(graphemes, "minimal_matrix")
  m <- .Call(r_mk_minimal_matrix, .registry_ptr(registry), system, graphemes)
  table <- m[[3L]]
  dimnames(table) <- list(m[[1L]], m[[2L]])
  structure(
    list(
      columns = m[[2L]],
      table = table,
      method = m[[4L]],
      indistinguishable = m[[5L]]
    ),
    class = "merkmal_minimal_matrix"
  )
}

#' @export
print.merkmal_minimal_matrix <- function(x, ...) {
  cat(
    "<merkmal minimal matrix: ", nrow(x$table), " segments, ",
    length(x$columns), " columns (", x$method, ")>\n",
    sep = ""
  )
  print(x$table, quote = FALSE)
  if (length(x$indistinguishable) > 0L) {
    groups <- vapply(x$indistinguishable, function(g) paste(g, collapse = ", "), "")
    cat("indistinguishable:", paste(groups, collapse = " | "), "\n")
  }
  invisible(x)
}
