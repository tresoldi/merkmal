test_that("compare() agrees with distance() and its ratio", {
  pairs <- data.frame(a = c("p", "p", "i", "k"), b = c("b", "a", "u", "j"))
  for (system in list_systems()) {
    c0 <- compare(pairs$a, pairs$b, system = system)
    expect_equal(c0$distance, distance(pairs$a, pairs$b, system = system))
    expect_equal(c0$numerator / c0$denominator, c0$distance, tolerance = 1e-12)
    expect_false(any(c0$composite))
    expect_true(all(c0$dimensions_both <= c0$dimensions_either))
  }
})

test_that("missing-value policies set what enters the denominator", {
  joint <- compare("p", "a", missing = "joint")
  full <- compare("p", "a", missing = "full")
  expect_equal(joint$dimensions_compared, joint$dimensions_both)
  expect_equal(full$dimensions_compared, full$dimensions_either)
  expect_equal(distance("k", "j", missing = "joint"), compare("k", "j", missing = "joint")$distance)
  expect_false(distance("k", "j", missing = "joint") == distance("k", "j"))
  m <- distance_matrix(c("k", "j"), missing = "joint")
  expect_equal(m[1, 2], distance("k", "j", missing = "joint"))
  expect_error(distance("p", "b", missing = "none"), "missing-value policy")
})

test_that("a cluster is composite", {
  c0 <- compare("ai", "a")
  expect_true(c0$composite)
  expect_equal(c0$denominator, 0)
})

test_that("unknown and inapplicable split what missing charges as a block", {
  joint <- compare("p", "a", system = "phoible", missing = "joint")$dimensions_compared
  full <- compare("p", "a", system = "phoible", missing = "full")$dimensions_compared
  inap <- compare("p", "a", system = "phoible", inapplicable = "full")$dimensions_compared
  unk <- compare("p", "a", system = "phoible", unknown = "full")$dimensions_compared
  expect_equal((inap - joint) + (unk - joint), full - joint)
  expect_equal(
    compare("p", "a", inapplicable = "skip")$distance,
    compare("p", "a", missing = "joint")$distance
  )
  expect_equal(distance("p", "a", unknown = "full"), distance("p", "a"))
  expect_equal(
    distance_matrix(c("p", "a"), system = "phoible", inapplicable = "full")[1, 2],
    distance("p", "a", system = "phoible", inapplicable = "full")
  )
  expect_error(distance("p", "a", unknown = "joint"), "invalid unknown policy")
  expect_error(distance("p", "a", inapplicable = "default"), "invalid inapplicable policy")
})
