#' Candidate sets
#'
#' A candidate set is a finite list of segments: what a reconstruction, a
#' transcription with alternatives, or an archiphoneme such as Bantu *N- may
#' stand for. `compare_candidates()` compares every candidate with a segment,
#' or with every candidate of a second set, and returns the least, the greatest
#' and the mean distance, with the pairs that reach the bounds. The bounds are
#' exact for the listed candidates, and never wider than those of the abstract
#' segment covering them ([abstract_segment()]), which bounds the distance over
#' every completion of its unknown values.
#'
#' @param candidates A character vector of graphemes; a repeated one counts
#'   once.
#' @param other A single grapheme, or, with `other_is_set = TRUE`, a character
#'   vector of candidates.
#' @param other_is_set Whether `other` is a second candidate set.
#' @inheritParams distance
#' @return A list with `minimum`, `maximum`, `mean`, `nearest` and `farthest`
#'   (each a pair of graphemes), `pairs`, and `candidates` (the distinct
#'   candidates, in order).
#' @export
#' @examples
#' compare_candidates(c("m", "n", "\u014b"), "p")
#' compare_candidates(c("m", "n", "\u014b"), c("p", "b"), other_is_set = TRUE)
compare_candidates <- function(candidates, other, system = "descriptive", other_is_set = FALSE,
                               node_weights = NULL, missing = NULL, registry = NULL,
                               unknown = NULL, inapplicable = NULL) {
  candidates <- .strings(candidates, "candidates")
  other <- .strings(other, "other")
  if (!other_is_set && length(other) != 1L) {
    stop("merkmal: other must be one grapheme; pass other_is_set = TRUE for a set")
  }
  res <- .Call(r_mk_candidates_compare, .registry_ptr(registry), system, candidates, other,
               other_is_set, node_weights, .policies(missing, unknown, inapplicable))
  list(
    minimum = res[[1]], maximum = res[[2]], mean = res[[3]],
    nearest = c(res[[4]], res[[5]]), farthest = c(res[[6]], res[[7]]),
    pairs = res[[8]], candidates = res[[9]]
  )
}
