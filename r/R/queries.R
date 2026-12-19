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
#' @return
#' - `matching()`: a character vector of compatible graphemes, nearest first.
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
  if (isTRUE(exact)) {
    parts <- if (nzchar(text)) strsplit(text, ";", fixed = TRUE)[[1L]] else character(0)
    given <- vapply(
      parts[grepl("=", parts, fixed = TRUE)],
      function(p) trimws(sub("=.*$", "", p)),
      ""
    )
    blank <- abstract_segment("", system = system, registry = registry)
    cols <- segment_columns(blank)
    rest <- cols[!(cols %in% given)]
    if (length(rest) > 0L) {
      rest_text <- paste0(rest, "=0", collapse = ";")
      text <- if (nzchar(text)) paste(text, rest_text, sep = ";") else rest_text
    }
  }
  seg <- abstract_segment(text, system = system, registry = registry)
  compatible_graphemes(seg)
}

.is_single_cell <- function(cell) {
  nzchar(cell) && !(cell %in% c("0", "?", "*")) &&
    !grepl("|", cell, fixed = TRUE) &&
    !grepl("..", cell, fixed = TRUE) &&
    !grepl("&", cell, fixed = TRUE)
}

#' @rdname matching
#' @export
shared_features <- function(graphemes, system = "descriptive", registry = NULL) {
  cover <- abstract_segment_covering(graphemes, system = system, registry = registry)
  cs <- cells(cover)
  keep <- vapply(cs, .is_single_cell, logical(1))
  cs[keep]
}

.cells_differ <- function(x, y) {
  if (x %in% c("?", "*") || y %in% c("?", "*")) {
    return(FALSE)
  }
  x != y
}

.greedy_cover <- function(col_mat) {
  n_pairs <- nrow(col_mat)
  n_cols <- ncol(col_mat)
  covered <- rep(FALSE, n_pairs)
  chosen <- integer(0)
  while (!all(covered)) {
    rem <- !covered
    gains <- colSums(col_mat[rem, , drop = FALSE])
    best <- which.max(gains)
    if (gains[best] == 0L) {
      break
    }
    chosen <- c(chosen, best)
    covered <- covered | col_mat[, best]
  }
  sort(chosen)
}

.exact_cover <- function(col_mat, upper, budget = 500000L) {
  n_pairs <- nrow(col_mat)
  n_cols <- ncol(col_mat)
  suffix <- matrix(FALSE, nrow = n_pairs, ncol = n_cols + 1L)
  for (i in seq(n_cols, 1L, by = -1L)) {
    suffix[, i] <- suffix[, i + 1L] | col_mat[, i]
  }
  widest <- max(colSums(col_mat))
  visited <- 0L
  timed_out <- FALSE

  search <- function(k, start, covered, chosen) {
    visited <<- visited + 1L
    if (visited > budget) {
      timed_out <<- TRUE
      return(NULL)
    }
    if (all(covered)) {
      return(chosen)
    }
    left <- k - length(chosen)
    missing <- !covered
    n_miss <- sum(missing)
    if (left == 0L || start > n_cols || !all(suffix[missing, start])) {
      return(NULL)
    }
    if (n_miss > left * widest) {
      return(NULL)
    }
    for (i in seq.int(start, n_cols)) {
      if (timed_out) {
        return(NULL)
      }
      if (!all(suffix[missing, i])) {
        return(NULL)
      }
      if (!any(col_mat[missing, i])) {
        next
      }
      found <- search(k, i + 1L, covered | col_mat[, i], c(chosen, i))
      if (!is.null(found)) {
        return(found)
      }
    }
    NULL
  }

  lower <- as.integer(ceiling(n_pairs / widest))
  for (k in seq.int(lower, upper)) {
    found <- search(k, 1L, rep(FALSE, n_pairs), integer(0))
    if (timed_out) {
      return(NULL)
    }
    if (!is.null(found)) {
      return(found)
    }
  }
  NULL
}

# The maximal cliques of two or more vertices of the graph whose adjacency
# lists are `same`, as sorted index vectors in lexicographic order
# (Bron-Kerbosch), as in Python's _maximal_cliques.
.maximal_cliques <- function(n, same) {
  out <- list()
  extend <- function(clique, candidates, excluded) {
    if (length(candidates) == 0L && length(excluded) == 0L) {
      if (length(clique) > 1L) {
        out[[length(out) + 1L]] <<- sort(clique)
      }
      return(invisible(NULL))
    }
    for (v in sort(candidates)) {
      extend(c(clique, v), intersect(candidates, same[[v]]), intersect(excluded, same[[v]]))
      candidates <- setdiff(candidates, v)
      excluded <- union(excluded, v)
    }
    invisible(NULL)
  }
  extend(integer(0), seq_len(n), integer(0))
  if (length(out) > 1L) {
    keys <- vapply(out, function(k) paste(sprintf("%06d", k), collapse = " "), "")
    out <- out[order(keys, method = "radix")]
  }
  out
}

#' @rdname matching
#' @export
minimal_matrix <- function(graphemes, system = "descriptive", registry = NULL) {
  order <- unique(.strings(graphemes, "graphemes"))
  if (length(order) == 0L || anyNA(order)) {
    stop("merkmal: minimal_matrix: graphemes must be non-empty without NA", call. = FALSE)
  }
  blank <- abstract_segment("", system = system, registry = registry)
  cols <- segment_columns(blank)
  n_seg <- length(order)
  n_col <- length(cols)

  row_mat <- matrix("", nrow = n_seg, ncol = n_col, dimnames = list(order, cols))
  for (i in seq_len(n_seg)) {
    seg <- abstract_segment_from_grapheme(order[i], system = system, registry = registry)
    row_mat[i, ] <- cells(seg)
  }

  same <- replicate(n_seg, integer(0), simplify = FALSE)

  pair_rows <- list()
  if (n_seg >= 2L) {
    for (i in seq_len(n_seg - 1L)) {
      for (j in seq.int(i + 1L, n_seg)) {
        diff_vec <- vapply(
          seq_len(n_col),
          function(c) .cells_differ(row_mat[i, c], row_mat[j, c]),
          logical(1)
        )
        if (any(diff_vec)) {
          pair_rows[[length(pair_rows) + 1L]] <- diff_vec
        } else {
          same[[i]] <- c(same[[i]], j)
          same[[j]] <- c(same[[j]], i)
        }
      }
    }
  }

  indistinguishable <- lapply(.maximal_cliques(n_seg, same), function(k) order[k])

  if (length(pair_rows) == 0L) {
    chosen_cols <- character(0)
    method <- "exact"
  } else {
    full_mat <- do.call(rbind, pair_rows)
    candidates <- integer(0)
    seen_keys <- character(0)
    for (c in seq_len(n_col)) {
      col_vec <- full_mat[, c]
      if (!any(col_vec)) {
        next
      }
      key <- paste(as.integer(col_vec), collapse = "")
      if (!(key %in% seen_keys)) {
        seen_keys <- c(seen_keys, key)
        candidates <- c(candidates, c)
      }
    }
    sub_mat <- full_mat[, candidates, drop = FALSE]
    greedy <- .greedy_cover(sub_mat)
    found <- NULL
    if (n_seg <= 40L) {
      found <- .exact_cover(sub_mat, length(greedy))
    }
    if (!is.null(found)) {
      chosen_idx <- found
      method <- "exact"
    } else {
      chosen_idx <- greedy
      method <- "greedy"
    }
    chosen_cols <- cols[candidates[chosen_idx]]
  }

  tbl <- row_mat[, chosen_cols, drop = FALSE]
  structure(
    list(
      columns = chosen_cols,
      table = tbl,
      method = method,
      indistinguishable = indistinguishable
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
