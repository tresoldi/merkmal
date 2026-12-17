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
