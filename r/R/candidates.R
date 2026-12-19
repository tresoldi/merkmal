#' Candidate sets
#'
#' A candidate set is a finite list of segments: what a reconstruction, a
#' transcription with alternatives, or an archiphoneme such as Bantu *N- may
#' stand for. `compare()` compares every candidate with a segment, or with
#' every candidate of a second set, and returns the least, the greatest and
#' the mean distance, with the pairs that reach the bounds. The bounds are
#' exact for the listed candidates, and never wider than those of the abstract
#' segment covering them ([abstract_segment_covering()]), which bounds the
#' distance over every completion of its unknown values. These are the Python
#' package's `CandidateSet` and `CandidateSet.compare()`.
#'
#' @param graphemes A character vector of graphemes; a repeated one counts
#'   once, and one the system cannot read is an error naming it.
#' @param a A candidate set.
#' @param b A single grapheme, or a candidate set of the same system and
#'   registry.
#' @param ... Not used.
#' @param x A candidate set, to print.
#' @inheritParams distance
#' @return `candidate_set()` a candidate set: a list with `candidates` (the
#'   distinct candidates, in order), `system` and `registry`. `compare()` a
#'   list with `minimum`, `maximum`, `mean`, `nearest` and `farthest` (each a
#'   pair of graphemes, the first from `a`), and `pairs`.
#' @export
#' @examples
#' nasals <- candidate_set(c("m", "n", "\u014b"))
#' compare(nasals, "p")
#' compare(nasals, candidate_set(c("p", "b")))
candidate_set <- function(graphemes, system = "descriptive", registry = NULL) {
  graphemes <- .strings(graphemes, "graphemes")
  candidates <- .Call(r_mk_candidates, .registry_ptr(registry), system, graphemes)
  structure(list(candidates = candidates, system = system, registry = registry),
            class = "merkmal_candidate_set")
}

#' @rdname candidate_set
#' @export
compare.merkmal_candidate_set <- function(a, b, node_weights = NULL, missing = NULL,
                                          unknown = NULL, inapplicable = NULL, ...) {
  .no_dots(..., what = "compare")
  if (inherits(b, "merkmal_candidate_set")) {
    if (!identical(a$system, b$system) ||
        !identical(.registry_ptr(a$registry), .registry_ptr(b$registry))) {
      stop("merkmal: compare: candidate sets of different systems", call. = FALSE)
    }
    other <- b$candidates
    as_set <- TRUE
  } else {
    other <- .strings(b, "b")
    if (length(other) != 1L) {
      stop("merkmal: compare: b must be one grapheme or a candidate_set()", call. = FALSE)
    }
    as_set <- FALSE
  }
  res <- .Call(r_mk_candidates_compare, .registry_ptr(a$registry), a$system, a$candidates,
               other, as_set, node_weights, .policies(missing, unknown, inapplicable))
  list(
    minimum = res[[1]], maximum = res[[2]], mean = res[[3]],
    nearest = c(res[[4]], res[[5]]), farthest = c(res[[6]], res[[7]]),
    pairs = res[[8]]
  )
}

#' @rdname candidate_set
#' @export
print.merkmal_candidate_set <- function(x, ...) {
  cat("<merkmal candidate set, ", x$system, ">\n", paste(x$candidates, collapse = " "), "\n",
      sep = "")
  invisible(x)
}
