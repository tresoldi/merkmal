# tests/golden/bindings.tsv, recorded from the Python package by
# tools/record_bindings.py and copied here by tools/sync_r_sources.py: every
# public function R shares with Python must return what Python returns. The
# format is described in the recorder; numbers are compared to 1e-12.

bindings_rows <- function() {
  lines <- readLines(test_path("golden", "bindings.tsv"), encoding = "UTF-8", warn = FALSE)
  lines <- enc2utf8(lines)
  lapply(lines[-1L], function(line) strsplit(line, "\t", fixed = TRUE)[[1L]])
}

# strsplit drops a trailing empty field; the recorder writes fixed widths.
field <- function(row, i) if (length(row) >= i) row[[i]] else ""

split_on <- function(x, sep) {
  if (!nzchar(x)) character(0) else strsplit(x, sep, fixed = TRUE)[[1L]]
}

parse_options <- function(text) {
  named <- list()
  extra <- list()
  for (item in split_on(text, ";")) {
    key <- sub("=.*$", "", item)
    value <- sub("^[^=]*=", "", item)
    if (startsWith(key, "opt.")) {
      extra[[substring(key, 5L)]] <- if (grepl("^-?[0-9]+$", value)) as.integer(value) else value
    } else {
      named[[key]] <- value
    }
  }
  list(named = named, extra = extra)
}

num <- function(x) {
  out <- sprintf("%.17g", as.numeric(x))
  out[is.nan(x)] <- "NaN"
  structure(paste(out, collapse = " "), numeric = TRUE)
}
bool <- function(x) paste(ifelse(x, "true", "false"), collapse = " ")
words <- function(x) paste(x, collapse = " ")
texts <- function(x, sep = "|") paste(x, collapse = sep)

# The fields of one row, or "!error": R signals an error, or a vectorized
# function returns NA with a warning, where Python raises.
replay_row <- function(kind, system, a, b, options, registries) {
  reg <- if (nzchar(system)) registries[[system]] else NULL
  sys <- if (nzchar(system)) system else "descriptive"
  o <- parse_options(options)
  call <- function(f, ...) do.call(f, c(list(...), o$named))
  na_is_error <- function(x) if (any(is.na(x) & !is.nan(x))) stop("NA") else x
  switch(kind,
    list_systems = list(words(list_systems(registry = reg))),
    weight_presets = list(words(weight_presets())),
    normalize = list(normalize(a)),
    ascii_chao_digits = list(ascii_chao_digits(a)),
    segment_ipa = list(words(segment_ipa(a)[[1L]])),
    segment_ipa_merged = list(words(segment_ipa_merged(a)[[1L]])),
    merge_tone_digits = list(words(merge_tone_digits(split_on(a, " ")))),
    split_tone = {
      s <- split_tone(a)
      na_is_error(s$base)
      list(s$base, if (is.na(s$tone)) "<none>" else s$tone)
    },
    feature_distance = list(as.character(na_is_error(feature_distance(a, b)))),
    sound_distance = list(num(call(sound_distance, split_on(a, " "), split_on(b, " ")))),
    system_fingerprint = list(system_fingerprint(sys, registry = reg)$digest),
    operation_fingerprint = list(do.call(
      operation_fingerprint, c(list(system = sys, registry = reg), o$named, o$extra)
    )$digest),
    inventory = {
      rows <- inventory(sys, registry = reg)
      list(as.character(length(rows)), words(rows[seq(1L, length(rows), by = 37L)]))
    },
    vector_labels = list(texts(vector_labels(sys, registry = reg))),
    distance = list(num(na_is_error(call(distance, a, b, system = sys, registry = reg)))),
    compare = {
      c <- call(compare, a, b, system = sys, registry = reg)
      na_is_error(c$distance)
      list(
        num(c(c$distance, c$numerator, c$denominator, c$dimensions_declared,
              c$dimensions_either, c$dimensions_both, c$dimensions_compared,
              c$joint_specification, c$coverage)),
        c$comparability, bool(c$composite)
      )
    },
    distance_with_coverage = {
      c <- call(distance_with_coverage, a, b, system = sys, registry = reg)
      na_is_error(c$distance)
      list(num(c(c$distance, c$coverage)), c$comparability)
    },
    fixed_space_distance = list(num(na_is_error(fixed_space_distance(a, b, sys, registry = reg)))),
    is_segment = list(bool(is_segment(a, sys, registry = reg))),
    get_features = {
      f <- get_features(a, sys, registry = reg)[[1L]]
      if (is.null(f)) stop("refused")
      list(texts(f))
    },
    feature_vector = {
      v <- feature_vector(a, sys, registry = reg)[1L, ]
      if (all(is.na(v) & !is.nan(v))) stop("refused")
      list(num(unname(v)))
    },
    diagnose = {
      d <- diagnose(a, sys, registry = reg)
      list(d$status, bool(d$ok), d$valid_prefix, as.character(d$offset), d$offending)
    },
    reading = {
      r <- reading(a, sys, registry = reg)
      list(r$status, bool(r$ok), r$path, if (is.na(r$read_as)) "<none>" else r$read_as,
           words(r$kinds[[1L]]), texts(r$steps[[1L]]))
    },
    system_segment_ipa = list(words(system_segment_ipa(a, sys, registry = reg)[[1L]])),
    distance_matrix = {
      m <- call(distance_matrix, split_on(a, " "), system = sys, registry = reg)
      list(num(na_is_error(as.vector(t(unname(m))))))
    },
    candidate_set = list(words(candidate_set(split_on(a, " "), sys, registry = reg)$candidates)),
    candidate_compare = ,
    candidate_compare_set = {
      x <- candidate_set(split_on(a, " "), sys, registry = reg)
      other <- if (kind == "candidate_compare_set") candidate_set(split_on(b, " "), sys, registry = reg) else b
      c <- call(compare, x, other)
      list(num(c(c$minimum, c$maximum, c$mean, c$pairs)), words(c$nearest), words(c$farthest))
    },
    natural_classes = {
      nc <- natural_classes(split_on(a, " "), sys, registry = reg)
      list(
        words(nc$segments),
        texts(vapply(nc$classes, function(k) words(k$members), "")),
        texts(vapply(nc$classes, function(k) words(k$features), "")),
        num(as.vector(t(unname(nc$similarity)))),
        num(as.vector(t(unname(nc$shared))))
      )
    },
    bundle_columns = {
      cols <- abstract_segment_columns(sys, registry = reg)
      list(texts(paste0(names(cols), "=", vapply(cols, paste, "", collapse = ",")), ";"))
    },
    bundle_from_grapheme = list(as.character(abstract_segment_from_grapheme(a, sys, registry = reg))),
    bundle_text = list(as.character(abstract_segment(a, sys, registry = reg))),
    cells = {
      x <- cells(abstract_segment(a, sys, registry = reg))
      list(texts(paste0(names(x), "=", x), ";"))
    },
    compatible = list(bool(compatible(abstract_segment(a, sys, registry = reg), split_on(b, " ")))),
    bundle_compare = ,
    bundle_compare_grapheme = {
      x <- abstract_segment(a, sys, registry = reg)
      other <- if (kind == "bundle_compare") abstract_segment(b, sys, registry = reg) else b
      c <- call(compare, x, other)
      list(num(c(c$distance, c$coverage, c$minimum, c$maximum)), c$comparability)
    },
    with_cells = ,
    compatible_graphemes = {
      items <- split_on(b, ";")
      edits <- as.list(sub("^[^=]*=", "", items))
      names(edits) <- sub("=.*$", "", items)
      edited <- do.call(with_cells, c(list(abstract_segment_from_grapheme(a, sys, registry = reg)), edits))
      if (kind == "with_cells") {
        list(as.character(edited))
      } else {
        list(words(utils::head(compatible_graphemes(edited), 25L)))
      }
    },
    stop("unknown kind: ", kind)
  )
}

same_field <- function(expected, got) {
  if (identical(expected, as.character(got))) {
    return(TRUE)
  }
  if (!isTRUE(attr(got, "numeric"))) {
    return(FALSE)
  }
  e <- suppressWarnings(as.numeric(split_on(expected, " ")))
  g <- suppressWarnings(as.numeric(split_on(as.character(got), " ")))
  length(e) == length(g) && !anyNA(e[!is.nan(e)]) &&
    all((is.nan(e) & is.nan(g)) | (!is.nan(e) & !is.nan(g) & abs(e - g) <= 1e-12))
}

test_that("every public function returns what the Python package returns", {
  registries <- list()
  replayed <- 0L
  for (row in bindings_rows()) {
    kind <- field(row, 1L)
    system <- field(row, 2L)
    a <- gsub("\\n", "\n", field(row, 3L), fixed = TRUE)
    b <- field(row, 4L)
    options <- field(row, 5L)
    expected <- if (length(row) > 5L) row[-(1:5)] else ""
    # strsplit drops a trailing empty field; pad to the width of the result.
    if (kind == "model") {
      reg <- registry()
      add_model_text(reg, a)
      registries[[system]] <- reg
      expect_identical(expected, system)
      next
    }
    got <- tryCatch(
      suppressWarnings(replay_row(kind, system, a, b, options, registries)),
      error = function(e) list("!error")
    )
    got <- lapply(got, function(x) x)
    width <- max(length(expected), length(got))
    expected <- c(expected, rep("", width - length(expected)))
    got <- c(got, rep(list(""), width - length(got)))
    ok <- all(mapply(same_field, expected, got))
    expect_true(ok, label = paste(c(row[1:min(5L, length(row))], "->", vapply(got, as.character, "")),
                                  collapse = " | "))
    replayed <- replayed + 1L
  }
  expect_gte(replayed, 2500L)
})
