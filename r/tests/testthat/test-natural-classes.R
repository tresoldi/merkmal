test_that("natural classes of a two-by-two stop inventory", {
  nc <- natural_classes(c("p", "b", "t", "d", "p"), system = "phoible")
  expect_equal(nc$segments, c("p", "b", "t", "d"))
  expect_length(nc$classes, 9L)
  expect_equal(nc$similarity["p", "b"], 1 / 3)
  expect_equal(nc$shared["p", "d"], 1L)
  expect_equal(unname(diag(nc$similarity)), rep(1, 4))
  expect_equal(nc$similarity, t(nc$similarity))
})

test_that("similarity depends on the inventory", {
  a <- natural_classes(c("i", "u", "a"), system = "phoible")
  b <- natural_classes(c("i", "u", "a", "e"), system = "phoible")
  expect_equal(a$similarity["i", "u"], a$similarity["a", "u"])
  expect_gt(b$similarity["i", "u"], b$similarity["a", "u"])
  expect_error(natural_classes(c("p", "str")), "str")
})
