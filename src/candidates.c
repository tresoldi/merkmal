/* Finite candidate sets. See merkmal.h for the contract.
 *
 * A candidate set is a list of segments, so its bounds are computed by scoring
 * every candidate: there is nothing to relax and nothing to search. Each
 * candidate is resolved once, as an mk_segment, and every comparison goes
 * through mk_segment_distance (or the matrix built from it), so a candidate
 * scores exactly as the same grapheme does anywhere else in the library. */

#include "merkmal.h"

#include "abi.h"
#include "segment.h"
#include "strings.h"
#include "system.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct mk_candidates {
    const mk_system *system;
    mk_segment **segments;
    size_t count;
};

void mk_candidates_free(mk_candidates *candidates)
{
    size_t i;

    if (candidates == NULL) {
        return;
    }
    for (i = 0; i < candidates->count; i++) {
        mk_segment_free(candidates->segments[i]);
    }
    free(candidates->segments);
    free(candidates);
}

mk_status mk_candidates_new(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_candidates **out,
    size_t *failed_index
)
{
    mk_candidates *set;
    size_t i;
    size_t j;

    if (out != NULL) {
        *out = NULL;
    }
    if (system == NULL || utf8_graphemes == NULL || count == 0 || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    set = calloc(1, sizeof(*set));
    if (set == NULL) {
        return MK_ERR_OOM;
    }
    set->segments = calloc(count, sizeof(*set->segments));
    if (set->segments == NULL) {
        free(set);
        return MK_ERR_OOM;
    }
    set->system = system;
    for (i = 0; i < count; i++) {
        bool seen = false;
        mk_status status;

        if (utf8_graphemes[i] == NULL) {
            status = MK_ERR_INVALID_ARGUMENT;
        } else {
            for (j = 0; j < set->count; j++) {
                if (mki_streq(set->segments[j]->grapheme, utf8_graphemes[i])) {
                    seen = true;
                    break;
                }
            }
            if (seen) {
                continue;
            }
            status = mk_segment_new(system, utf8_graphemes[i], &set->segments[set->count]);
        }
        if (status != MK_OK) {
            if (failed_index != NULL && status != MK_ERR_OOM) {
                *failed_index = i;
            }
            mk_candidates_free(set);
            return status;
        }
        set->count++;
    }
    *out = set;
    return MK_OK;
}

size_t mk_candidates_size(const mk_candidates *candidates)
{
    return candidates != NULL ? candidates->count : 0;
}

const char *mk_candidates_get(const mk_candidates *candidates, size_t index)
{
    if (candidates == NULL || index >= candidates->count) {
        return NULL;
    }
    return candidates->segments[index]->grapheme;
}

/* Whether two sets hold the same segments in the same order. */
static bool mk_same_candidates(const mk_candidates *a, const mk_candidates *b)
{
    size_t i;

    if (a == b) {
        return true;
    }
    if (a->count != b->count) {
        return false;
    }
    for (i = 0; i < a->count; i++) {
        if (!mki_streq(a->segments[i]->grapheme, b->segments[i]->grapheme)) {
            return false;
        }
    }
    return true;
}

/* A set against itself is a symmetric matrix: mk_segment_distance_matrix
 * scores each unordered pair once. NULL when it does not apply or cannot be
 * had cheaply (no memory, or a pair it leaves NaN, whose error the plain scan
 * then reports), so the caller scores pair by pair. */
static double *mk_self_matrix(const mk_candidates *a, const mk_candidates *b, const mk_score_options *options)
{
    size_t n = a->count;
    double *matrix;
    size_t k;

    if (b == NULL || !mk_same_candidates(a, b) || n > ((size_t)-1) / sizeof(double) / n) {
        return NULL;
    }
    matrix = (double *)malloc(n * n * sizeof(*matrix));
    if (matrix == NULL) {
        return NULL;
    }
    if (mk_segment_distance_matrix(
            (const mk_segment *const *)a->segments, n, NULL, 0, options, matrix, NULL
        ) != MK_OK) {
        free(matrix);
        return NULL;
    }
    for (k = 0; k < n * n; k++) {
        if (isnan(matrix[k])) {
            free(matrix);
            return NULL;
        }
    }
    return matrix;
}

/* Scores the pairs (a_i, b_j) for every i, and for every j of `b`, or against
 * `segment` when `b` is NULL, in that order: the order decides the first
 * minimum and maximum on a tie, and the sum behind the mean. */
static mk_status mk_candidates_scan(
    const mk_candidates *a,
    const mk_candidates *b,
    const mk_segment *segment,
    const mk_score_options *options,
    mk_candidate_comparison *out
)
{
    size_t nb = b != NULL ? b->count : 1;
    double *matrix = mk_self_matrix(a, b, options);
    double total = 0.0;
    size_t i;
    size_t j;

    MKI_STRUCT_CLEAR(out);
    for (i = 0; i < a->count; i++) {
        for (j = 0; j < nb; j++) {
            double d = 0.0;

            if (matrix != NULL) {
                d = matrix[i * nb + j];
            } else {
                mk_status status = mk_segment_distance(
                    a->segments[i], b != NULL ? b->segments[j] : segment, options, &d
                );

                if (status != MK_OK) {
                    MKI_STRUCT_CLEAR(out);
                    return status;
                }
            }
            if (out->pairs == 0 || d < out->minimum) {
                out->minimum = d;
                out->argmin_a = i;
                out->argmin_b = b != NULL ? j : 0;
            }
            if (out->pairs == 0 || d > out->maximum) {
                out->maximum = d;
                out->argmax_a = i;
                out->argmax_b = b != NULL ? j : 0;
            }
            total += d;
            out->pairs++;
        }
    }
    free(matrix);
    out->mean = total / (double)out->pairs;
    return MK_OK;
}

mk_status mk_candidates_compare_segment(
    const mk_candidates *candidates,
    const char *utf8_segment,
    const mk_score_options *options,
    mk_candidate_comparison *out
)
{
    mk_segment *segment = NULL;
    mk_status status;

    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (candidates == NULL || utf8_segment == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mk_segment_new(candidates->system, utf8_segment, &segment);
    if (status == MK_OK) {
        status = mk_candidates_scan(candidates, NULL, segment, options, out);
    }
    mk_segment_free(segment);
    return status;
}

mk_status mk_candidates_compare(
    const mk_candidates *a,
    const mk_candidates *b,
    const mk_score_options *options,
    mk_candidate_comparison *out
)
{
    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (a == NULL || b == NULL || a->system != b->system) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mk_candidates_scan(a, b, NULL, options, out);
}
