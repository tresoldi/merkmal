#ifndef MK_MINIMAL_MATRIX_H
#define MK_MINIMAL_MATRIX_H

/* mk_minimal_matrix_new with its two limits as arguments, so a test can reach
 * the greedy fallbacks without a large or slow input: the exact search runs
 * for at most `exact_limit` distinct segments and visits at most
 * `node_budget` search nodes. The public function passes
 * MK_MINIMAL_MATRIX_EXACT_LIMIT and MK_MINIMAL_MATRIX_NODE_BUDGET. */

#include "merkmal.h"

#include <stddef.h>

mk_status mki_minimal_matrix_new_limited(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    size_t exact_limit,
    size_t node_budget,
    mk_minimal_matrix **out,
    size_t *failed_index
);

#endif
