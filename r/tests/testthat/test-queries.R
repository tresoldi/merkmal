test_that("weight_presets returns compiled-in preset names", {
  presets <- weight_presets()
  expect_type(presets, "character")
  expect_true(all(c("flat", "ignore-tone", "ignore-length", "segmental") %in% presets))
})

test_that("abstract_segment_covering covers its members and tightens bounds", {
  cov <- abstract_segment_covering(c("m", "n", "\u014b"))
  expect_s3_class(cov, "merkmal_abstract_segment")
  expect_equal(compatible(cov, c("m", "n", "\u014b", "p")), c(TRUE, TRUE, TRUE, FALSE))
  cmp <- compare(cov, abstract_segment_from_grapheme("p"))
  expect_lte(cmp$minimum, cmp$maximum)
  expect_error(abstract_segment_covering(character(0)), "non-empty")
})

test_that("matching, shared_features, and minimal_matrix agree with system tables", {
  found <- matching(c(vocoid = "-", voice = "-", continuant = "+"))
  expect_true(all(c("f", "s", "x") %in% found))
  expect_false("p" %in% found)
  expect_equal(found, matching("vocoid=-;voice=-;continuant=+"))

  shared <- shared_features(c("t", "d", "s"))
  expect_equal(unname(shared["coronal_place"]), "alveolar")
  expect_equal(unname(shared["anterior"]), "+")

  mm <- minimal_matrix(c("p", "b", "m"))
  expect_s3_class(mm, "merkmal_minimal_matrix")
  expect_equal(mm$method, "exact")
  expect_equal(length(mm$columns), 2L)
  expect_equal(rownames(mm$table), c("p", "b", "m"))
  expect_equal(length(mm$indistinguishable), 0L)
})

test_that("fixed_space_distance computes vector mean absolute difference", {
  d_same <- fixed_space_distance("p", "p")
  d_pb <- fixed_space_distance("p", "b")
  expect_equal(d_same, 0)
  expect_gt(d_pb, 0)
  expect_equal(length(fixed_space_distance("p", c("b", "t"))), 2L)
  # Two segments are compared over the segment columns only, as in Python:
  # the cluster columns (`components` and after) are left out of the mean.
  labels <- vector_labels()
  keep <- seq_len(match("components", labels) - 1L)
  v <- feature_vector(c("p", "b"))
  expect_equal(d_pb, mean(abs(v[1, keep] - v[2, keep])), tolerance = 1e-12)
  expect_equal(d_pb, 1 / 35, tolerance = 1e-12)
})

test_that("minimal_matrix groups are pairwise indistinguishable", {
  # With an unknown cell, "differs in no column" is not transitive: N (0) and
  # R (+) differ in anterior, and each matches the unknown of the middle one.
  mm <- minimal_matrix(c("N", "\u0279\u032a\u0339\u0329", "R"), system = "phoible")
  expect_identical(mm$columns, "anterior")
  expect_identical(unname(mm$table[, "anterior"]), c("0", "?", "+"))
  expect_identical(
    mm$indistinguishable,
    list(c("N", "\u0279\u032a\u0339\u0329"), c("\u0279\u032a\u0339\u0329", "R"))
  )
})

test_that("matching an empty query returns every segment but placeholders", {
  found <- matching("")
  rows <- inventory("descriptive")
  expected <- rows[!startsWith(rows, "\u00d8")]
  expect_setequal(found, expected)
})

test_that("minimal_matrix is greedy past 40 segments", {
  rows <- inventory("descriptive")
  rows <- rows[!startsWith(rows, "\u00d8")]
  expect_identical(minimal_matrix(rows[1:41])$method, "greedy")
  expect_identical(minimal_matrix(c(rows[1:40], rows[1:3]))$method, "exact")
  expect_error(minimal_matrix(character(0)), "non-empty")
  expect_error(shared_features(c("p", "not-a-segment")), "not-a-segment")
  expect_error(matching("nasal=-"), "privative")
})

test_that("compatible_graphemes are ranked by the segment's anchor", {
  voiced <- abstract_segment("voice=+;vocoid=-")
  table <- inventory("descriptive")
  unranked <- compatible_graphemes(voiced)
  expect_identical(unranked, table[table %in% unranked])
  expect_identical(compatible_graphemes(voiced, anchor = "p")[1:3], c("b", "b\u032a", "g"))
  p <- abstract_segment_from_grapheme("p")
  edited <- with_cells(p, voice = "+", labial_place = "*")
  expect_identical(compatible_graphemes(edited), c("b", "b\u032a"))
  cover <- abstract_segment_covering(c("t", "d", "s", "t"))
  expect_identical(compatible_graphemes(cover), c("t", "d", "s", "z"))
  expect_identical(compatible_graphemes(cover), compatible_graphemes(cover, anchor = c("t", "d", "s")))
  expect_error(compatible_graphemes(voiced, anchor = "not-a-segment"), "unknown grapheme")
})

# tests/golden/queries.tsv, recorded from the Python implementation the C
# functions replaced (tools/record_queries.py); R reads the same record.
test_that("feature queries reproduce the recorded results", {
  path <- test_path("golden", "queries.tsv")
  rows <- utils::read.delim(
    path, quote = "", colClasses = "character", na.strings = character(0),
    encoding = "UTF-8", stringsAsFactors = FALSE
  )
  split1 <- function(x, sep) if (nzchar(x)) strsplit(x, sep, fixed = TRUE)[[1L]] else character(0)
  systems <- list_systems()
  replayed <- 0L
  for (i in seq_len(nrow(rows))) {
    r <- rows[i, ]
    if (!(r$system %in% systems)) next
    if (r$kind == "matching") {
      got <- c(paste(matching(r$input, system = r$system, exact = r$argument == "exact"), collapse = " "), "", "", "")
    } else if (r$kind == "ranked") {
      seg <- abstract_segment(r$input, system = r$system)
      got <- c(paste(compatible_graphemes(seg, anchor = split1(r$argument, " ")), collapse = " "), "", "", "")
    } else if (r$kind == "covering") {
      got <- c(as.character(abstract_segment_covering(split1(r$input, " "), system = r$system)), "", "", "")
    } else if (r$kind == "shared") {
      shared <- shared_features(split1(r$input, " "), system = r$system)
      items <- if (length(shared) == 0L) character(0) else paste0(names(shared), "=", unname(shared))
      got <- c(paste(items, collapse = ";"), "", "", "")
    } else {
      m <- minimal_matrix(split1(r$input, " "), system = r$system)
      rows_text <- if (length(m$columns) == 0L) {
        rep("", nrow(m$table))
      } else {
        apply(m$table, 1L, paste, collapse = ",")
      }
      got <- c(
        paste(m$columns, collapse = " "), m$method, paste(rows_text, collapse = " "),
        paste(vapply(m$indistinguishable, paste, "", collapse = " "), collapse = ";")
      )
    }
    expect_identical(got, c(r$expected, r$method, r$table, r$groups), label = paste(r$kind, r$system, r$input))
    replayed <- replayed + 1L
  }
  expect_gte(replayed, 70L)
})
