#' Reading segments
#'
#' `is_segment()` says whether a system reads each grapheme. `get_features()`
#' returns the feature labels of each grapheme (for a valued system, labels of
#' the form `feature=value`). `diagnose()` explains a refusal: the status, the
#' longest prefix that was read, and the offending character.
#'
#' A grapheme is read through normalization (Unicode composition, equivalent
#' and obsolete letters, a leading stress mark, the standardized side of a
#' `source/standard` pair), lookup in the system's table, and derivation of
#' segments the table does not list (a base with diacritics or tones, a
#' diphthong, an affricate without a tie bar, a cluster). A valued system
#' derives a marked segment only if its own table shows what the mark does.
#'
#' @param x A character vector of graphemes, one segment each.
#' @inheritParams list_systems
#' @return `is_segment()` a logical vector; `get_features()` a named list of
#'   character vectors (`NULL` for a refused grapheme, with a warning);
#'   `diagnose()` and `reading()` data frames with one row per grapheme.
#' @export
#' @examples
#' is_segment(c("t\u02b0", "p\u02b01", "<?>"))
#' get_features("t\u02b0")
#' diagnose(c("t\u02b0", "p\u02b01", "\u0251\u0320\u0320", "<?>"))
#' reading(c("\u02a7", "t\u02e2", "\u2019w"))
is_segment <- function(x, system = "descriptive", registry = NULL) {
  .Call(r_mk_is_segment, .registry_ptr(registry), system, .strings(x))
}

#' @rdname is_segment
#' @export
get_features <- function(x, system = "descriptive", registry = NULL) {
  x <- .strings(x)
  res <- .Call(r_mk_features, .registry_ptr(registry), system, x)
  .warn_refused(x, res[[2]], "get_features")
  out <- lapply(res[[1]], function(f) if (is.null(f)) NULL else sort(f, method = "radix"))
  names(out) <- x
  out
}

#' @rdname is_segment
#' @export
diagnose <- function(x, system = "descriptive", registry = NULL) {
  x <- .strings(x)
  res <- .Call(r_mk_diagnose, .registry_ptr(registry), system, x)
  data.frame(
    grapheme = x, status = res[[1]], ok = res[[1]] == "ok",
    valid_prefix = res[[2]], offset = res[[3]], offending = res[[4]],
    stringsAsFactors = FALSE
  )
}

#' @rdname is_segment
#' @details `reading()` reports how each grapheme was read: `path` (an
#'   inventory row, `"inventory"`, `"tie-stripped"` or `"affricate-retracted"`;
#'   a synthesized reading, `"diacritics"`, `"vowel-cluster"`, `"complex"`,
#'   `"consonant-cluster"` or `"tone"`; `"none"` for a refusal), `read_as`
#'   (the spelling looked up), and, as list columns, `steps` (each
#'   transformation as `"kind: description"`) and `kinds` (those that occur:
#'   `"encoding"`, `"alias"`, `"policy"`, `"projection"`).
#' @export
reading <- function(x, system = "descriptive", registry = NULL) {
  x <- .strings(x)
  res <- .Call(r_mk_reading, .registry_ptr(registry), system, x)
  out <- data.frame(
    grapheme = x, status = res[[1]], ok = res[[1]] == "ok", path = res[[2]],
    read_as = res[[3]], stringsAsFactors = FALSE
  )
  out$kinds <- res[[4]]
  out$steps <- res[[5]]
  out
}

#' Feature vectors
#'
#' A fixed-width numeric vector per grapheme, one column per dimension the
#' system's scorer reads: `1` the feature is present, `-1` it applies and is
#' absent, `0` it does not apply, `NaN` unknown (valued systems); ordered
#' scales are levels in (0, 1]. Graphemes with equal vectors are at distance
#' zero. The encoding follows soundvectors (Rubehn, Nieder, Forkel and List
#' 2024).
#'
#' @inheritParams is_segment
#' @return `feature_vector()` a matrix with one row per grapheme (`NA` for a
#'   refused grapheme, with a warning) and columns named by
#'   `vector_labels()`.
#' @export
#' @examples
#' m <- feature_vector(c("p", "b", "a"), system = "phoible")
#' dim(m)
feature_vector <- function(x, system = "descriptive", registry = NULL) {
  x <- .strings(x)
  ptr <- .registry_ptr(registry)
  res <- .Call(r_mk_feature_vectors, ptr, system, x)
  .warn_refused(x, res[[2]], "feature_vector")
  m <- res[[1]]
  dimnames(m) <- list(x, .Call(r_mk_vector_labels, ptr, system))
  m
}

#' @rdname feature_vector
#' @export
vector_labels <- function(system = "descriptive", registry = NULL) {
  .Call(r_mk_vector_labels, .registry_ptr(registry), system)
}
