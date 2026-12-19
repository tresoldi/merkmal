test_that("an abstract segment is bounded over its completions", {
  # The column names below are distinctive's.
  p <- abstract_segment_from_grapheme("p", system = "distinctive")
  b <- abstract_segment_from_grapheme("b", system = "distinctive")
  exact <- compare(p, b)
  expect_equal(exact$distance, distance("p", "b", system = "distinctive"))
  expect_equal(exact$minimum, exact$maximum)
  place <- c("labial", "coronal", "dorsal", "labial_place", "coronal_place", "dorsal_place",
             "anterior", "distributed")
  unknown <- do.call(with_cells, c(list(p), stats::setNames(as.list(rep("*", length(place))), place)))
  cmp <- compare(unknown, b)
  expect_lte(cmp$minimum, cmp$distance)
  expect_lte(cmp$distance, cmp$maximum)
  expect_identical(compatible(unknown, c("t", "k", "b", "a")), c(TRUE, TRUE, FALSE, FALSE))
  expect_true(all(c("p", "t", "k") %in% compatible_graphemes(unknown)))
})

test_that("with_cells returns a new segment and leaves the old one", {
  p <- abstract_segment_from_grapheme("p")
  before <- as.character(p)
  q <- with_cells(p, voice = "+")
  expect_identical(as.character(p), before)
  expect_identical(cells(q)[["voice"]], "+")
  expect_true("+" %in% abstract_segment_columns()[["voice"]])
  expect_error(with_cells(p, nonesuch = "+"), "nonesuch")
  expect_identical(as.character(abstract_segment(as.character(p))), before)
})

test_that("segments outlive the registry object that made them", {
  make <- function() {
    reg <- registry()
    add_model_text(reg, paste("@model toy", "@type categorical",
                         "grapheme p consonant voiceless bilabial stop", sep = "\n"))
    abstract_segment_from_grapheme("p", system = "toy", registry = reg)
  }
  seg <- make()
  gc()
  gc()
  expect_match(as.character(seg), "voice=-")
  rm(seg)
  expect_silent(gc())
})

test_that("an open duration cell admits long segments", {
  blank <- abstract_segment("")
  expect_true(compatible(blank, "s\u02d0"))
  long_or_unmarked <- abstract_segment("duration=long|0")
  expect_identical(compatible(long_or_unmarked, c("t\u02d0", "t")), c(TRUE, TRUE))
  expect_false(compatible(abstract_segment("duration=long"), "t"))
  expect_true(compatible(abstract_segment_covering(c("t\u02d0", "t")), "t\u02d0"))
  expect_true(compatible(abstract_segment_covering(c("t\u02d0", "p")), "t\u02d0"))
})

test_that("a privative column is present or absent, never minus", {
  blank <- abstract_segment("")
  columns <- abstract_segment_columns()
  expect_identical(columns[["spread_glottis"]], "+")
  expect_identical(columns[["voice"]], c("+", "-"))
  expect_error(abstract_segment("spread_glottis=-"), "spread_glottis is privative")
  expect_error(with_cells(abstract_segment("", system = "distinctive"), nasal = "-"), "nasal is privative")
  expect_identical(cells(abstract_segment("spread_glottis=?"))[["spread_glottis"]], "*")
  cmp <- compare(blank, blank)
  expect_equal(cmp$maximum, 1)
  expect_lte(compare(blank, abstract_segment_from_grapheme("p"))$maximum, 1)
})

test_that("compare() dispatches on abstract segments, as in Python", {
  p <- abstract_segment_from_grapheme("p")
  expect_identical(compare(p, "b"), compare(p, abstract_segment_from_grapheme("b")))
  expect_named(compare(p, "b"), c("distance", "coverage", "minimum", "maximum", "comparability"))
  expect_error(compare(p, abstract_segment_from_grapheme("p", system = "distinctive")),
               "different systems")
  expect_error(compare(p, "b", nonsense = 1), "unused argument")
  expect_identical(with_cells(p, voice = "+")$anchor, "p")
})

test_that("bundle text errors name the column or cell", {
  expect_error(abstract_segment("voice=+;voice=-"), "column 'voice' given twice")
  expect_error(abstract_segment("voiced=+"), "unknown column 'voiced'")
  expect_error(abstract_segment("voice=x"), "cell voice='x' does not parse")
  expect_error(with_cells(abstract_segment(""), voice = "+", voice = "-"), "given twice")
  expect_identical(as.character(abstract_segment(" voice = + ; vocoid=- ")),
                   as.character(abstract_segment("voice=+;vocoid=-")))
  expect_identical(matching(" vocoid = - ; voice=- "), matching("vocoid=-;voice=-"))
  expect_error(matching("voice=+;voice=-"), "column 'voice' given twice")
  expect_error(abstract_segment_from_grapheme("xx%"), "unknown grapheme 'xx%'")
  expect_error(compatible_graphemes(abstract_segment("voice=+"), anchor = "xx%"),
               "unknown grapheme 'xx%' \\(anchor\\)")
})
