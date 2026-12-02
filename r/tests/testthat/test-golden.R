# The golden fixtures of the C test suite, copied by tools/sync_r_sources.py:
# the R package must return the library's contract values exactly.

read_golden <- function(name) {
  path <- test_path("golden", name)
  utils::read.delim(path, quote = "", na.strings = character(), colClasses = "character",
                    encoding = "UTF-8", stringsAsFactors = FALSE)
}

systems <- c("descriptive", "distinctive", "phoible", "pbase-hc", "pbase-jfh", "pbase-spe", "pbase-uftc")

for (system in systems) {
  test_that(paste("golden distances:", system), {
    g <- read_golden(paste0(system, "_distances.tsv"))
    expect_gt(nrow(g), 0)
    got <- distance(g$GRAPHEME_A, g$GRAPHEME_B, system = system)
    expected <- as.numeric(g$DISTANCE)
    # The fixtures are rounded to ten decimal places.
    off <- which(is.na(got) | abs(got - expected) > 1e-10)
    expect_identical(off, integer(0), label = paste(system, "pairs off the fixtures"))
  })
}

for (system in c("descriptive", "distinctive")) {
  test_that(paste("golden features:", system), {
    g <- read_golden(paste0(system, "_features.tsv"))
    got <- get_features(g$GRAPHEME, system = system)
    expected <- lapply(strsplit(g$FEATURES, "|", fixed = TRUE), sort, method = "radix")
    expect_identical(unname(got), expected)
  })
}

test_that("golden phonological relations hold", {
  g <- read_golden("relations.tsv")
  expect_gt(nrow(g), 0)
  for (i in seq_len(nrow(g))) {
    sys <- g$SYSTEM[[i]]
    w <- if (identical(g$WEIGHTS[[i]], "-")) NULL else g$WEIGHTS[[i]]
    lhs <- distance(g$A[[i]], g$B[[i]], system = sys, node_weights = w)
    rhs <- if (identical(g$C[[i]], "0") && identical(g$D[[i]], "-")) {
      0
    } else {
      distance(g$C[[i]], g$D[[i]], system = sys, node_weights = w)
    }
    op <- g$OP[[i]]
    ok <- switch(
      op,
      "<" = lhs < rhs,
      ">" = lhs > rhs,
      "=" = abs(lhs - rhs) <= 1e-12,
      "!=" = abs(lhs - rhs) > 1e-12,
      stop("unknown operator: ", op)
    )
    expect_true(ok, info = paste(sys, g$A[[i]], g$B[[i]], op, g$C[[i]], g$D[[i]], g$NOTE[[i]]))
  }
})
