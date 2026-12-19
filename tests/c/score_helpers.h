#ifndef MK_TEST_SCORE_HELPERS_H
#define MK_TEST_SCORE_HELPERS_H

/* Short forms of the scoring calls the tests make most often: a distance
 * under a weight preset, and a distance with its coverage and comparability.
 * They go through the public entry points (mk_system_segment_distance and
 * mk_system_segment_compare) and add nothing to them. */

#include "merkmal.h"

/* Options naming only a weight preset, or NULL (the defaults) for NULL. The
 * pointer is to static storage, valid until the next call. */
static inline const mk_score_options *test_weights(const char *node_weights)
{
    static mk_score_options options;

    if (node_weights == NULL) {
        return NULL;
    }
    mk_score_options_init(&options);
    options.node_weights = node_weights;
    return &options;
}

static inline mk_status test_distance_weights(
    const mk_system *system,
    const char *a,
    const char *b,
    const char *node_weights,
    double *out
)
{
    return mk_system_segment_distance(system, a, b, test_weights(node_weights), out);
}

/* The distance, its coverage and (when `why` is non-NULL) its comparability,
 * from mk_system_segment_compare. All three are 0 on failure. */
static inline mk_status test_distance_ex(
    const mk_system *system,
    const char *a,
    const char *b,
    const char *node_weights,
    double *out,
    double *coverage,
    mk_comparability *why
)
{
    mk_segment_comparison c;
    mk_status status;

    mk_segment_comparison_init(&c);
    status = mk_system_segment_compare(system, a, b, test_weights(node_weights), &c);
    *out = c.distance;
    *coverage = c.coverage;
    if (why != NULL) {
        *why = c.comparability;
    }
    return status;
}

#endif
