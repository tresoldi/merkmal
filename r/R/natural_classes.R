#' Natural classes of an inventory
#'
#' Reads each segment of `inventory` as a fully specified abstract segment and
#' finds its natural classes: the distinct sets of segments that a conjunction
#' of feature values picks out. A binary pole and a node-group label are one
#' value each; an ordered scale (vowel height, say) gives threshold values,
#' "at or below" and "above" each level, so that classes keep its order. The
#' similarity of two segments is that of Frisch, Pierrehumbert and Broe (2004):
#' the classes containing both over those containing both or one of them.
#' Unlike [distance()], it depends on the inventory.
#'
#' @param inventory A character vector of single segments; a repeated one
#'   counts once.
#' @inheritParams distance
#' @return A list with `segments` (the distinct segments), `classes` (each a
#'   list of `members` and `features`, the `column=value` values all members
#'   share), `similarity` (a matrix) and `shared` (the number of classes each
#'   pair shares).
#' @export
#' @examples
#' nc <- natural_classes(c("p", "b", "t", "d"), system = "phoible")
#' length(nc$classes)
#' nc$similarity["p", "b"]
natural_classes <- function(inventory, system = "descriptive", registry = NULL) {
  inventory <- .strings(inventory, "inventory")
  res <- .Call(r_mk_natural_classes, .registry_ptr(registry), system, inventory)
  segs <- res[[1]]
  sim <- res[[3]]
  shared <- res[[4]]
  dimnames(sim) <- list(segs, segs)
  dimnames(shared) <- list(segs, segs)
  list(
    segments = segs,
    classes = lapply(res[[2]], function(p) list(members = p[[1]], features = p[[2]])),
    similarity = sim,
    shared = shared
  )
}
