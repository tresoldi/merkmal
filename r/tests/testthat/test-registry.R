toy <- paste(
  "@format_version 1", "@model toy", "@type categorical",
  "grapheme p consonant voiceless bilabial stop",
  "grapheme t consonant voiceless alveolar stop",
  "grapheme b consonant voiced bilabial stop",
  sep = "\n"
)

test_that("a user model is scored through the same geometry", {
  reg <- registry()
  add_model_text(reg, toy)
  expect_true("toy" %in% list_systems(registry = reg))
  expect_false("toy" %in% list_systems())
  expect_lt(distance("p", "b", system = "toy", registry = reg),
            distance("p", "t", system = "toy", registry = reg))
  expect_output(print(reg), "toy")
})

test_that("a valued user model can be registered and scored", {
  valued <- paste(
    "@format_version 1", "@model toy-val", "@type valued",
    "@feature voice Laryngeal", "@feature labial Labial",
    "grapheme p voice=- labial=+",
    "grapheme b voice=+ labial=+",
    "grapheme t voice=- labial=-",
    sep = "\n"
  )
  reg <- registry()
  add_model_text(reg, valued)
  expect_identical(system_kind("toy-val", registry = reg), "valued")
  expect_equal(distance("p", "b", system = "toy-val", registry = reg), 0.6)
  expect_equal(distance("p", "t", system = "toy-val", registry = reg), 0.4)
  expect_equal(distance("b", "t", system = "toy-val", registry = reg), 1.0)
})

test_that("a refused model says why", {
  reg <- registry()
  add_model_text(reg, toy)
  expect_error(add_model_text(reg, toy), "already")
  expect_error(add_model_text(reg, "@model bad\n@type categorical\ngrapheme p nonesuch"), "not added")
  expect_error(add_model_text(list(), toy), "registry\\(\\)")
})

test_that("model text may start with a UTF-8 byte order mark", {
  marked <- registry()
  plain <- registry()
  add_model_text(marked, paste0("\ufeff", toy))
  add_model_text(plain, toy)
  expect_true("toy" %in% list_systems(registry = marked))
  expect_identical(system_fingerprint("toy", registry = marked),
                   system_fingerprint("toy", registry = plain))
})
