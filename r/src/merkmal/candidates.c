/* Finite candidate sets. See merkmal.h for the contract.
 *
 * A candidate set is a list of segments, so its bounds are computed by scoring
 * every candidate: there is nothing to relax and nothing to search. It keeps
 * the graphemes rather than their resolutions, and every comparison goes
 * through mk_system_segment_compare, so a candidate scores exactly as the same
 * grapheme does anywhere else in the library. */

#include "merkmal.h"

#include "strings.h"
#include "system.h"

#include <stdlib.h>
#include <string.h>

struct mk_candidates {
    const mk_system *system;
    char **graphemes;
    size_t count;
};

void mk_candidates_free(mk_candidates *candidates)
{
    size_t i;

    if (candidates == NULL) {
        return;
    }
    for (i = 0; i < candidates->count; i++) {
        free(candidates->graphemes[i]);
    }
    free(candidates->graphemes);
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
    for (i = 0; i < count; i++) {
        bool ok = false;
        mk_status status;

        if (utf8_graphemes[i] == NULL) {
            if (failed_index != NULL) {
                *failed_index = i;
            }
            return MK_ERR_INVALID_ARGUMENT;
        }
        status = mk_system_is_segment(system, utf8_graphemes[i], &ok);
        if (status == MK_OK && !ok) {
            mk_diagnosis d;

            status = mk_system_diagnose(system, utf8_graphemes[i], &d);
            if (status == MK_OK) {
                status = d.status != MK_OK ? d.status : MK_ERR_UNKNOWN_GRAPHEME;
            }
        }
        if (status != MK_OK) {
            if (failed_index != NULL) {
                *failed_index = i;
            }
            return status;
        }
    }
    set = calloc(1, sizeof(*set));
    if (set == NULL) {
        return MK_ERR_OOM;
    }
    set->graphemes = calloc(count, sizeof(*set->graphemes));
    if (set->graphemes == NULL) {
        free(set);
        return MK_ERR_OOM;
    }
    set->system = system;
    for (i = 0; i < count; i++) {
        bool seen = false;

        for (j = 0; j < set->count; j++) {
            if (mki_streq(set->graphemes[j], utf8_graphemes[i])) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        set->graphemes[set->count] = mki_strdup_internal(utf8_graphemes[i]);
        if (set->graphemes[set->count] == NULL) {
            mk_candidates_free(set);
            return MK_ERR_OOM;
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
    return candidates->graphemes[index];
}

/* Scores the pairs (a_i, b_j) for every i, and for every j of `b`, or against
 * `segment` when `b` is NULL. */
static mk_status mk_candidates_scan(
    const mk_candidates *a,
    const mk_candidates *b,
    const char *segment,
    const mk_score_options *options,
    mk_candidate_comparison *out
)
{
    size_t nb = b != NULL ? b->count : 1;
    double total = 0.0;
    size_t i;
    size_t j;

    memset(out, 0, sizeof(*out));
    for (i = 0; i < a->count; i++) {
        for (j = 0; j < nb; j++) {
            mk_comparison_detail d;
            mk_status status = mk_system_segment_compare(
                a->system, a->graphemes[i], b != NULL ? b->graphemes[j] : segment, options, &d
            );

            if (status != MK_OK) {
                memset(out, 0, sizeof(*out));
                return status;
            }
            if (out->pairs == 0 || d.distance < out->minimum) {
                out->minimum = d.distance;
                out->argmin_a = i;
                out->argmin_b = b != NULL ? j : 0;
            }
            if (out->pairs == 0 || d.distance > out->maximum) {
                out->maximum = d.distance;
                out->argmax_a = i;
                out->argmax_b = b != NULL ? j : 0;
            }
            total += d.distance;
            out->pairs++;
        }
    }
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
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (candidates == NULL || utf8_segment == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mk_candidates_scan(candidates, NULL, utf8_segment, options, out);
}

mk_status mk_candidates_compare(
    const mk_candidates *a,
    const mk_candidates *b,
    const mk_score_options *options,
    mk_candidate_comparison *out
)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (a == NULL || b == NULL || out == NULL || a->system != b->system) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mk_candidates_scan(a, b, NULL, options, out);
}
