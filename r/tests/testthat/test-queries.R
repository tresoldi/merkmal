test_that("weight_presets returns compiled-in preset names", {
  presets <- weight_presets()
  expect_type(presets, "character")
  expect_true(all(c("flat", "ignore-tone", "ignore-length", "segmental") %in% presets))
})

test_that("abstract_segment_covering covers its members and tightens bounds", {
  cov <- abstract_segment_covering(c("m", "n", "\u014b"))
  expect_s3_class(cov, "merkmal_abstract_segment")
  expect_equal(is_compatible(cov, c("m", "n", "\u014b", "p")), c(TRUE, TRUE, TRUE, FALSE))
  cmp <- compare_abstract(cov, abstract_segment_from_grapheme("p"))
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
  expect_identical(merkmal:::.maximal_cliques(3L, list(2L, c(1L, 3L), 2L)), list(1:2, 2:3))
  expect_identical(
    merkmal:::.maximal_cliques(4L, list(c(2L, 3L), c(1L, 3L), c(1L, 2L), integer(0))),
    list(1:3)
  )
})

test_that("matching an empty query returns every segment but placeholders", {
  found <- matching("")
  inventory <- system_inventory("descriptive")
  expected <- inventory[!startsWith(inventory, "\u00d8")]
  expect_setequal(found, expected)
})
