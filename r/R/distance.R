#' Distances between segments
#'
#' `distance()` scores pairs of segments in a feature system, as a number in
#' \[0, 1\]. `distance_with_coverage()` also reports what each comparison
#' compared: `coverage` is the share of the system's declared dimensions that
#' the score compared, and `comparability` is `"ok"`, `"cross-tier"` (a tone
#' against a segment, scored at a declared constant) or `"no-shared-dimension"`
#' (a valued system's 0 here means that nothing was compared, not that the
#' segments are identical). `distance_matrix()` scores every pair of a vector of
#' segments; [stats::as.dist()] turns it into a `dist` for clustering.
#'
#' The distance is a weighted mean of differences over the dimensions either
#' segment defines, scored through a declared feature geometry. It is not a
#' metric in the valued systems, and it measures phonetic dissimilarity under a
#' description, not the probability of a sound change. Values are not on a
#' common scale across systems; compare orders of distances within a system.
#'
#' @param a,b Character vectors of graphemes, recycled to a common length.
#' @param node_weights `NULL` for the default weights, or a preset
#'   ([weight_presets()]): `"ignore-tone"`, `"ignore-length"`,
#'   `"ignore-secondary"`, `"ignore-prosodic"`, `"segmental"`, `"tone-heavy"`,
#'   `"tone-only"`, `"flat"` or `"balanced"`; an unknown one is an error that
#'   lists them. Record a preset with the result ([operation_fingerprint()]).
#' @param missing How a dimension with a value on one side only is scored:
#'   `NULL` or `"system"` for the system's own rule (half the weight of a
#'   binary dimension and the full weight of a privative one or a node group
#'   in the categorical systems; not compared in the valued ones), `"joint"`
#'   (not compared), `"half"` or `"full"` (half or all of its weight).
#' @param unknown,inapplicable Refine `missing` by why the other side has no
#'   value: `NULL` follows `missing`; otherwise `"skip"`, `"half"` or
#'   `"full"`. Unknown is a valued system's `?` or `.`; inapplicable its `0`,
#'   and in a categorical system any dimension one segment leaves unset. Two
#'   cells of the same kind are never compared.
#' @param ... Not used by the methods for graphemes; see [abstract_segment()]
#'   and [candidate_set()] for the other methods of `compare()`.
#' @inheritParams list_systems
#' @return `distance()` and `fixed_space_distance()` a numeric vector;
#'   `distance_with_coverage()` and `compare()` a data frame;
#'   `distance_matrix()` a symmetric matrix named by the segments. A pair with
#'   a segment the system cannot read is `NA`, with a warning naming the
#'   segment, the argument it came from and why.
#' @export
#' @examples
#' distance("p", c("b", "t", "a"))
#' distance("p", "b", system = "phoible")
#' distance_with_coverage("ai", "au", system = "phoible")
#' compare("p", "a", missing = "joint")
#' compare("p", "a", system = "phoible", inapplicable = "full")
#' d <- distance_matrix(c("p", "b", "t", "d", "a"))
#' hclust(as.dist(d))
distance <- function(a, b, system = "descriptive", node_weights = NULL, registry = NULL,
                     missing = NULL, unknown = NULL, inapplicable = NULL) {
  res <- .pairs(a, b, system, node_weights, registry, .policies(missing, unknown, inapplicable),
                "distance")
  res$distance
}

#' @rdname distance
#' @export
distance_with_coverage <- function(a, b, system = "descriptive", node_weights = NULL,
                                   registry = NULL, missing = NULL, unknown = NULL, inapplicable = NULL) {
  res <- .pairs(a, b, system, node_weights, registry, .policies(missing, unknown, inapplicable),
                "distance_with_coverage")
  data.frame(
    a = res$a, b = res$b, distance = res$distance, coverage = res$coverage,
    comparability = res$comparability, stringsAsFactors = FALSE
  )
}

#' @rdname distance
#' @details `compare()` returns, per pair, the distance with the terms it is
#'   the ratio of (`numerator`, `denominator`) and the dimension counts it
#'   rests on: `dimensions_declared` (what the system's scorer can read),
#'   `dimensions_either` (with a value on at least one side),
#'   `dimensions_both` (on both) and `dimensions_compared` (in the
#'   denominator, which depends on `missing`); `joint_specification` is
#'   `dimensions_both / dimensions_either`. `composite` is `TRUE` for a
#'   cluster, a cross-tier pair or an abstract segment, whose score combines
#'   several comparisons; its terms and counts are then 0.
#'
#'   `compare()` is generic: for graphemes (character vectors) it is the
#'   method above; for an abstract segment it gives the bounds of
#'   [abstract_segment()], and for a candidate set those of [candidate_set()],
#'   as `compare()` does on the Python package's `AbstractSegment` and
#'   `CandidateSet`.
#' @export
compare <- function(a, b, ...) {
  UseMethod("compare")
}

#' @rdname distance
#' @export
compare.default <- function(a, b, system = "descriptive", node_weights = NULL, registry = NULL,
                            missing = NULL, unknown = NULL, inapplicable = NULL, ...) {
  .no_dots(..., what = "compare")
  res <- .pairs(a, b, system, node_weights, registry, .policies(missing, unknown, inapplicable),
                "compare")
  data.frame(
    a = res$a, b = res$b, distance = res$distance, numerator = res$numerator,
    denominator = res$denominator, dimensions_declared = res$dimensions_declared,
    dimensions_either = res$dimensions_either, dimensions_both = res$dimensions_both,
    dimensions_compared = res$dimensions_compared,
    joint_specification = res$joint_specification, coverage = res$coverage,
    comparability = res$comparability, composite = res$composite,
    stringsAsFactors = FALSE
  )
}

#' @rdname distance
#' @export
fixed_space_distance <- function(a, b, system = "descriptive", registry = NULL) {
  a <- .strings(a, "a")
  b <- .strings(b, "b")
  n <- if (length(a) == 0L || length(b) == 0L) 0L else max(length(a), length(b))
  if (n == 0L) {
    return(numeric(0))
  }
  a <- rep_len(a, n)
  b <- rep_len(b, n)
  labels <- vector_labels(system = system, registry = registry)
  comp_idx <- match("components", labels)
  va <- feature_vector(a, system = system, registry = registry)
  vb <- feature_vector(b, system = system, registry = registry)
  out <- rep(NA_real_, n)
  for (i in seq_len(n)) {
    left <- va[i, ]
    right <- vb[i, ]
    if (all(is.na(left) & !is.nan(left)) || all(is.na(right) & !is.nan(right))) {
      next
    }
    # Drop the cluster columns when neither grapheme is a cluster. `left` is a
    # named vector, so its cells are compared as values, not with identical().
    if (!is.na(comp_idx) && isTRUE(left[[comp_idx]] == 0) && isTRUE(right[[comp_idx]] == 0)) {
      keep <- seq_len(comp_idx - 1L)
      left <- left[keep]
      right <- right[keep]
    }
    out[i] <- mean(abs(left - right))
  }
  out
}

#' @rdname distance
#' @param x A character vector of graphemes.
#' @export
distance_matrix <- function(x, system = "descriptive", node_weights = NULL, registry = NULL,
                            missing = NULL, unknown = NULL, inapplicable = NULL) {
  x <- .strings(x)
  res <- .Call(r_mk_distance_matrix, .registry_ptr(registry), system, x, node_weights,
               .policies(missing, unknown, inapplicable))
  .warn_refused(x, res[[2]], "distance_matrix", "x")
  m <- res[[1]]
  dimnames(m) <- list(x, x)
  m
}

.policies <- function(missing, unknown, inapplicable) {
  if (is.null(missing) && is.null(unknown) && is.null(inapplicable)) {
    return(NULL)
  }
  list(missing, unknown, inapplicable)
}

.pairs <- function(a, b, system, node_weights, registry, missing = NULL, what = "distance") {
  a <- .strings(a, "a")
  b <- .strings(b, "b")
  n <- if (length(a) == 0 || length(b) == 0) 0L else max(length(a), length(b))
  a <- rep_len(a, n)
  b <- rep_len(b, n)
  res <- .Call(r_mk_distance, .registry_ptr(registry), system, a, b, node_weights, missing)
  status <- res$status
  bad <- !is.na(status) & status != "ok"
  if (any(bad)) {
    # Name the grapheme the system cannot read, and the argument it came
    # from; a pair refused as a whole (two tones of a valued system) names `a`.
    a_read <- diagnose(a[bad], system, registry)
    b_read <- diagnose(b[bad], system, registry)
    in_b <- a_read$ok & !b_read$ok
    reason <- ifelse(in_b, b_read$status, ifelse(a_read$ok, status[bad], a_read$status))
    .warn_refused(ifelse(in_b, b[bad], a[bad]), reason, what, ifelse(in_b, "b", "a"))
  }
  c(list(a = a, b = b), res)
}

# Methods of a generic take `...`; an argument no method knows is an error,
# not silently dropped.
.no_dots <- function(..., what) {
  extra <- list(...)
  if (length(extra) > 0) {
    shown <- names(extra) %||% rep("", length(extra))
    shown[shown == ""] <- "(unnamed)"
    stop(sprintf("merkmal: %s: unused argument(s): %s", what, paste(shown, collapse = ", ")),
         call. = FALSE)
  }
}

#' Distances in the feature geometry
#'
#' `feature_distance()` counts the edges between two features in the geometry
#' tree (`NA`, with a warning, for a label that is not a node of the tree,
#' as many returned labels are not). `sound_distance()` scores two feature sets through the geometry
#' without any system or grapheme. Both measure the geometry, not segments;
#' compare segments with [distance()].
#'
#' @param a,b For `feature_distance()`, two feature names; for
#'   `sound_distance()`, two character vectors of feature labels.
#' @inheritParams distance
#' @return An integer, or a number in \[0, 1\].
#' @export
#' @examples
#' feature_distance("voiced", "voiceless")
#' sound_distance(c("consonant", "voiceless", "bilabial", "stop"),
#'                c("consonant", "voiced", "bilabial", "stop"))
feature_distance <- function(a, b) {
  hops <- .Call(r_mk_feature_distance, .strings(a, "a"), .strings(b, "b"))
  if (is.na(hops)) {
    warning(sprintf("merkmal: feature_distance: '%s' and '%s' have no path in the geometry tree",
                    a, b), call. = FALSE)
  }
  hops
}

#' @rdname feature_distance
#' @export
sound_distance <- function(a, b, node_weights = NULL) {
  .Call(r_mk_sound_distance, .strings(a, "a"), .strings(b, "b"), node_weights)
}
