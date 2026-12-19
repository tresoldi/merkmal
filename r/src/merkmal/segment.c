/* Scoring resolved segments, and the resolved-segment handle. See segment.h,
 * and merkmal.h for the contract. */

#include "segment.h"

#include "abi.h"
#include "cluster.h"
#include "string_list.h"
#include "strings.h"
#include "system.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool mki_view_is_tone(mk_feature_view view)
{
    return mki_features_contain(view.features, view.count, "tonal-autosegment") ||
        mki_features_contain(view.features, view.count, "tone=+");
}

static mk_status mk_score_resolved(
    const mk_system *system,
    const mki_resolution *a,
    const mki_resolution *b,
    const mki_score_params *params,
    double *out,
    double *coverage,
    mk_comparability *why,
    mki_score_detail *detail,
    bool *composite
);

/* U+02D0 MODIFIER LETTER TRIANGULAR COLON, the length mark. */
#define MK_LENGTH_MARK "\xcb\x90"

/* Whether a resolution is a doubled segment, `aa` or `tt`, whose part is not
 * itself marked for length. */
static bool mk_is_plain_geminate(const mki_resolution *r)
{
    mk_feature_view view = mki_view_of(r);
    mk_feature_view part;

    if (mki_resolution_component_count(r) != 2 ||
        !mki_features_contain(view.features, view.count, "geminate")) {
        return false;
    }
    part = mki_resolution_component_view(r, 0);
    return !mki_features_contain(part.features, part.count, "long") &&
        !mki_features_contain(part.features, part.count, "mid-long") &&
        !mki_features_contain(part.features, part.count, "ultra-long") &&
        !mki_features_contain(part.features, part.count, "extra-short");
}

/* A doubled segment against a single one is scored as its long counterpart:
 * `aa` as `aː`, `tt` as `tː`. Doubling is how Uralic, Austronesian and much
 * African data write length, so `d(aa, aː) = 0` and `d(aa, a) = d(aː, a)`.
 * Whether a given doubled spelling means length or a sequence of two segments
 * is a property of the source, which a caller that knows it can express by
 * segmenting the form. Two clusters are left to the cluster scorer.
 *
 * Sets *handled to true when the rule applied, with the result in *out. */
static mk_status mk_score_geminate_as_long(
    const mk_system *system,
    const mki_resolution *a,
    const mki_resolution *b,
    const mki_score_params *params,
    double *out,
    double *coverage,
    mk_comparability *why,
    mki_score_detail *detail,
    bool *composite,
    bool *handled
)
{
    const mki_resolution *doubled;
    const mki_resolution *single;
    mki_resolution long_form;
    const char *part;
    size_t length;
    char *spelling;
    mk_status status;

    *handled = false;
    if (mk_is_plain_geminate(a) && mki_resolution_component_count(b) == 0) {
        doubled = a;
        single = b;
    } else if (mk_is_plain_geminate(b) && mki_resolution_component_count(a) == 0) {
        doubled = b;
        single = a;
    } else {
        return MK_OK;
    }
    part = mki_component_grapheme(mki_resolution_component_at(doubled, 0));
    if (part == NULL) {
        return MK_OK;
    }
    length = strlen(part);
    spelling = malloc(length + sizeof(MK_LENGTH_MARK));
    if (spelling == NULL) {
        return MK_ERR_OOM;
    }
    memcpy(spelling, part, length);
    memcpy(spelling + length, MK_LENGTH_MARK, sizeof(MK_LENGTH_MARK));
    memset(&long_form, 0, sizeof(long_form));
    status = mki_resolve(system, spelling, &long_form);
    free(spelling);
    if (status == MK_ERR_OOM) {
        return status;
    }
    if (status != MK_OK || mki_resolution_component_count(&long_form) != 0) {
        /* No long counterpart this system can read: score the spelling. */
        mki_resolution_clear(&long_form);
        return MK_OK;
    }
    status = doubled == a
        ? mk_score_resolved(system, &long_form, single, params, out, coverage, why, detail, composite)
        : mk_score_resolved(system, single, &long_form, params, out, coverage, why, detail, composite);
    mki_resolution_clear(&long_form);
    *handled = status == MK_OK;
    return status;
}

/* The score for two resolved segments, with coverage and comparability when
 * asked for. The caller owns and clears both resolutions.
 *
 * `detail` and `composite` may be NULL. When the score comes from one scorer
 * call on two single segments, `detail` receives that call's terms and
 * *composite is left as it is; any other path (cross-tier, a cluster, an
 * abstract segment) sets *composite to true and leaves `detail` zeroed. */
static mk_status mk_score_resolved(
    const mk_system *system,
    const mki_resolution *a,
    const mki_resolution *b,
    const mki_score_params *params,
    double *out,
    double *coverage,
    mk_comparability *why,
    mki_score_detail *detail,
    bool *composite
)
{
    mki_scorer scorer;
    mk_status status;

    if (!mki_weight_preset_valid(params->node_weights) || !mki_score_params_valid(params)) {
        return MK_ERR_INVALID_ARGUMENT;
    }

    /* Cross-tier before anything else. A tone and a segment share no dimension
     * by construction, so scoring them through the geometry would return a
     * number built entirely from how many features the *other* one has, which
     * is not a statement about tone and sits below the cost at which an aligner
     * stops matching the two. Gold alignments never put them in one column.
     * See docs/guide/c-api.md, Distance with coverage. */
    if (mki_view_is_tone(mki_view_of(a)) != mki_view_is_tone(mki_view_of(b))) {
        *out = mki_geometry_cross_tier_cost;
        if (composite != NULL) {
            *composite = true;
        }
        if (coverage != NULL) {
            *coverage = 0.0;
        }
        if (why != NULL) {
            *why = MK_CMP_CROSS_TIER;
        }
        return MK_OK;
    }

    /* Two tones in a valued system. PHOIBLE lists the tone letters, but each
     * row carries tone=+ and nothing else, so every pair of them would score
     * 0.0 (`˥` against `˩`): nothing in the table tells one tone from another,
     * which is the reason a valued system refuses a tone mark. A tone against
     * a segment stays cross-tier, above. */
    if (system->builtin->kind == MKI_SYSTEM_VALUED && mki_view_is_tone(mki_view_of(a)) &&
        mki_view_is_tone(mki_view_of(b)) &&
        !mki_streq(mki_resolution_grapheme(a), mki_resolution_grapheme(b))) {
        return MK_ERR_UNSUPPORTED_MODEL;
    }

    scorer = mki_scorer_for(system->builtin);
    if (scorer == NULL) {
        return MK_ERR_UNSUPPORTED_MODEL;
    }
    if (mki_resolution_component_count(a) > 0 || mki_resolution_component_count(b) > 0) {
        bool handled;

        status = mk_score_geminate_as_long(
            system, a, b, params, out, coverage, why, detail, composite, &handled
        );
        if (status != MK_OK || handled) {
            return status;
        }
        /* Only a categorical system synthesizes clusters, so this never runs
         * for a valued one. See mk_admits_synthesized_clusters in the resolver. */
        if (composite != NULL) {
            *composite = true;
        }
        status = mki_cluster_distance(system, a, b, params, out, coverage);
    } else if ((mki_view_is_underspecified(mki_view_of(a)) ||
                mki_view_is_underspecified(mki_view_of(b))) &&
               !mki_view_is_tone(mki_view_of(a)) && !mki_view_is_tone(mki_view_of(b))) {
        /* A placeholder consonant is an abstract segment: its unspecified
         * columns are open, and the comparison is the bundle's point score with
         * its coverage. Checked here rather than where the two are resolved so
         * a doubled placeholder rewritten by mk_score_geminate_as_long (`ØØ` ->
         * `Øː`) also reaches it. */
        if (composite != NULL) {
            *composite = true;
        }
        return mki_bundle_score_views(
            system, mki_view_of(a), mki_view_of(b), params->node_weights, out, coverage, why
        );
    } else if (coverage == NULL && detail == NULL && mki_streq(a->grapheme, b->grapheme)) {
        /* Two spellings of one segment. The scorer would reach 0.0 anyway; this
         * skips the walk over every leaf, group, and scale.
         *
         * Only when no coverage was asked for. A segment compared with itself
         * is not necessarily fully covered: a valued system skips the
         * dimensions the segment leaves unset (PHOIBLE's /p/ has gaps), so
         * answering 1.0 here would be coverage relative to the segment, not the
         * system-relative quantity mk_segment_compare documents. */
        *out = 0.0;
        status = MK_OK;
    } else {
        status = scorer(
            system->builtin, mki_view_of(a), mki_view_of(b), params, out, coverage, detail
        );
    }

    /* Same tier, nothing in common. The score is 0.0 and does not mean
     * "identical"; saying which is the whole point of this channel. */
    if (status == MK_OK && why != NULL && coverage != NULL && *coverage == 0.0) {
        *why = MK_CMP_NO_SHARED_DIMENSION;
    }
    return status;
}


/* The full breakdown of two resolutions into `out`, whose struct_size the
 * caller has checked. On failure `out` is cleared. */
static mk_status mk_compare_resolved(
    const mk_system *system,
    const mki_resolution *a,
    const mki_resolution *b,
    const mki_score_params *params,
    mk_segment_comparison *out
)
{
    mki_score_detail detail;
    bool composite = false;
    mk_status status;

    MKI_STRUCT_CLEAR(out);
    out->comparability = MK_CMP_OK;
    memset(&detail, 0, sizeof(detail));
    /* Coverage is not seeded here: every scorer reports its own, and a value
     * set by this caller would speak for a scorer it never looked inside. */
    status = mk_score_resolved(
        system, a, b, params, &out->distance, &out->coverage, &out->comparability, &detail, &composite
    );
    if (status != MK_OK) {
        MKI_STRUCT_CLEAR(out);
        return status;
    }
    out->composite = composite;
    if (!composite) {
        out->numerator = detail.numerator;
        out->denominator = detail.denominator;
        out->dimensions_declared = detail.declared;
        out->dimensions_either = detail.either;
        out->dimensions_both = detail.both;
        out->dimensions_compared = detail.compared;
        out->joint_specification = detail.either > 0
            ? (double)detail.both / (double)detail.either
            : 0.0;
    }
    return MK_OK;
}

/* The dissimilarity alone: no coverage, so two spellings of one segment skip
 * the scorer. `*out` is 0.0 on failure. */
static mk_status mk_distance_resolved(
    const mk_system *system,
    const mki_resolution *a,
    const mki_resolution *b,
    const mki_score_params *params,
    double *out
)
{
    mk_status status = mk_score_resolved(system, a, b, params, out, NULL, NULL, NULL, NULL);

    if (status != MK_OK) {
        *out = 0.0;
    }
    return status;
}

/* Handles */

mk_status mk_segment_new(const mk_system *system, const char *utf8_grapheme, mk_segment **out)
{
    mk_segment *segment;
    mk_status status;

    if (out != NULL) {
        *out = NULL;
    }
    if (system == NULL || system->builtin == NULL || utf8_grapheme == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    segment = (mk_segment *)calloc(1, sizeof(*segment));
    if (segment == NULL) {
        return MK_ERR_OOM;
    }
    segment->system = system;
    segment->grapheme = mki_strdup_internal(utf8_grapheme);
    if (segment->grapheme == NULL) {
        free(segment);
        return MK_ERR_OOM;
    }
    status = mki_resolve(system, utf8_grapheme, &segment->resolution);
    if (status != MK_OK) {
        free(segment->grapheme);
        free(segment);
        return status;
    }
    *out = segment;
    return MK_OK;
}

void mk_segment_free(mk_segment *segment)
{
    if (segment == NULL) {
        return;
    }
    mki_resolution_clear(&segment->resolution);
    free(segment->grapheme);
    free(segment);
}

const mk_system *mk_segment_system(const mk_segment *segment)
{
    return segment != NULL ? segment->system : NULL;
}

const char *mk_segment_grapheme(const mk_segment *segment)
{
    return segment != NULL ? segment->grapheme : NULL;
}

const char *mk_segment_normalized(const mk_segment *segment)
{
    return segment != NULL ? mki_resolution_grapheme(&segment->resolution) : NULL;
}

mk_status mk_segment_features(const mk_segment *segment, mk_string_list **out)
{
    mk_feature_view view;

    if (out != NULL) {
        *out = NULL;
    }
    if (segment == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    view = mki_view_of(&segment->resolution);
    return mki_string_list_from_borrowed(view.features, view.count, out);
}

mk_status mk_segment_compare(
    const mk_segment *a,
    const mk_segment *b,
    const mk_score_options *options,
    mk_segment_comparison *out
)
{
    mki_score_params params;
    mk_status status;

    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (a == NULL || b == NULL || a->system != b->system) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    return mk_compare_resolved(a->system, &a->resolution, &b->resolution, &params, out);
}

mk_status mk_segment_distance(
    const mk_segment *a,
    const mk_segment *b,
    const mk_score_options *options,
    double *out
)
{
    mki_score_params params;
    mk_status status;

    if (out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = 0.0;
    if (a == NULL || b == NULL || a->system != b->system) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    return mk_distance_resolved(a->system, &a->resolution, &b->resolution, &params, out);
}

/* Graphemes */

/* Resolves both graphemes into the caller's stack resolutions; on MK_OK the
 * caller clears both. */
static mk_status mk_resolve_pair(
    const mk_system *system,
    const char *utf8_a,
    const char *utf8_b,
    mki_resolution *a,
    mki_resolution *b
)
{
    mk_status status = mki_resolve(system, utf8_a, a);

    if (status != MK_OK) {
        return status;
    }
    status = mki_resolve(system, utf8_b, b);
    if (status != MK_OK) {
        mki_resolution_clear(a);
    }
    return status;
}

mk_status mk_system_segment_compare(
    const mk_system *system,
    const char *utf8_a,
    const char *utf8_b,
    const mk_score_options *options,
    mk_segment_comparison *out
)
{
    mki_score_params params;
    mki_resolution a;
    mki_resolution b;
    mk_status status;

    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (system == NULL || system->builtin == NULL || utf8_a == NULL || utf8_b == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    status = mk_resolve_pair(system, utf8_a, utf8_b, &a, &b);
    if (status != MK_OK) {
        return status;
    }
    status = mk_compare_resolved(system, &a, &b, &params, out);
    mki_resolution_clear(&a);
    mki_resolution_clear(&b);
    return status;
}

mk_status mk_system_segment_distance(
    const mk_system *system,
    const char *utf8_a,
    const char *utf8_b,
    const mk_score_options *options,
    double *out
)
{
    mki_score_params params;
    mki_resolution a;
    mki_resolution b;
    mk_status status;

    if (out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = 0.0;
    if (system == NULL || system->builtin == NULL || utf8_a == NULL || utf8_b == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    status = mk_resolve_pair(system, utf8_a, utf8_b, &a, &b);
    if (status != MK_OK) {
        return status;
    }
    status = mk_distance_resolved(system, &a, &b, &params, out);
    mki_resolution_clear(&a);
    mki_resolution_clear(&b);
    return status;
}

/* Matrices */

/* One cell: the distance, and the coverage when asked for. A pair the system
 * refuses to score is NaN in both; any other failure is returned. */
static mk_status mk_matrix_cell(
    const mk_segment *a,
    const mk_segment *b,
    const mki_score_params *params,
    double *distance,
    double *coverage
)
{
    mk_status status;

    if (coverage != NULL) {
        mk_segment_comparison c;

        mk_segment_comparison_init(&c);
        status = mk_compare_resolved(a->system, &a->resolution, &b->resolution, params, &c);
        *distance = c.distance;
        *coverage = c.coverage;
    } else {
        status = mk_distance_resolved(a->system, &a->resolution, &b->resolution, params, distance);
    }
    if (status == MK_ERR_UNSUPPORTED_MODEL) {
        *distance = (double)NAN;
        if (coverage != NULL) {
            *coverage = (double)NAN;
        }
        return MK_OK;
    }
    return status;
}

/* Whether every one of `count` segments is non-NULL and of `system`. */
static bool mk_segments_of(const mk_segment *const *segments, size_t count, const mk_system *system)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (segments[i] == NULL || segments[i]->system != system) {
            return false;
        }
    }
    return true;
}

mk_status mk_segment_distance_matrix(
    const mk_segment *const *rows,
    size_t row_count,
    const mk_segment *const *columns,
    size_t column_count,
    const mk_score_options *options,
    double *distances,
    double *coverage
)
{
    const mk_system *system;
    mki_score_params params;
    bool square = columns == NULL;
    size_t i;
    size_t j;
    mk_status status;

    if (square) {
        columns = rows;
        column_count = row_count;
    }
    if (row_count == 0 || column_count == 0) {
        return MK_OK;
    }
    if (rows == NULL || distances == NULL || rows[0] == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    system = rows[0]->system;
    if (!mk_segments_of(rows, row_count, system) ||
        (!square && !mk_segments_of(columns, column_count, system))) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    if (column_count > (size_t)-1 / row_count) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    for (i = 0; i < row_count; i++) {
        /* A square matrix is symmetric, because the comparison is: each
         * unordered pair is scored once, as (row, column) with row <= column,
         * and mirrored. */
        for (j = square ? i : 0; j < column_count; j++) {
            size_t at = i * column_count + j;

            status = mk_matrix_cell(
                rows[i], columns[j], &params, &distances[at], coverage != NULL ? &coverage[at] : NULL
            );
            if (status != MK_OK) {
                return status;
            }
            if (square && j != i) {
                size_t mirror = j * column_count + i;

                distances[mirror] = distances[at];
                if (coverage != NULL) {
                    coverage[mirror] = coverage[at];
                }
            }
        }
    }
    return MK_OK;
}

mk_status mk_system_distance_matrix(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    const mk_score_options *options,
    double *distances,
    double *coverage,
    size_t *failed_index
)
{
    mk_segment **segments;
    mki_score_params params;
    size_t made = 0;
    mk_status status;

    if (system == NULL || system->builtin == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    if (count == 0) {
        return MK_OK;
    }
    if (utf8_graphemes == NULL || distances == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    /* Options first, so that a bad option is not reported after resolving
     * every grapheme. */
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    segments = (mk_segment **)calloc(count, sizeof(*segments));
    if (segments == NULL) {
        return MK_ERR_OOM;
    }
    for (made = 0; made < count; made++) {
        status = utf8_graphemes[made] == NULL
            ? MK_ERR_INVALID_ARGUMENT
            : mk_segment_new(system, utf8_graphemes[made], &segments[made]);
        if (status != MK_OK) {
            if (failed_index != NULL && status != MK_ERR_OOM) {
                *failed_index = made;
            }
            break;
        }
    }
    if (status == MK_OK) {
        status = mk_segment_distance_matrix(
            (const mk_segment *const *)segments, count, NULL, 0, options, distances, coverage
        );
    }
    while (made > 0) {
        made--;
        mk_segment_free(segments[made]);
    }
    free(segments);
    return status;
}
