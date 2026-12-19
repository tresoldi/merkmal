#include "geometry.h"

#include "abi.h"
#include "basis.h"
#include "string_list.h"
#include "strings.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

typedef struct mk_node_group {
    const char *node;
    int touched;
    int differs;
    bool in_a;
    bool in_b;
} mk_node_group;

static bool mk_is_leaf_feature(const char *feature)
{
    size_t i;

    for (i = 0; i < mki_geometry_leaf_count; i++) {
        const mki_geometry_leaf *leaf = &mki_geometry_leaves[i];
        if ((leaf->positive[0] != '\0' && mki_streq(leaf->positive, feature)) ||
            (leaf->negative[0] != '\0' && mki_streq(leaf->negative, feature))) {
            return true;
        }
    }
    return false;
}

static const char *mk_feature_node(const char *feature)
{
    size_t i;

    for (i = 0; i < mki_geometry_feature_to_node_count; i++) {
        if (mki_streq(mki_geometry_feature_to_node[i].feature, feature)) {
            return mki_geometry_feature_to_node[i].node;
        }
    }
    return NULL;
}

static const mki_feature_path *mk_find_feature_path(const char *feature)
{
    size_t i;

    for (i = 0; i < mki_geometry_feature_path_count; i++) {
        if (mki_streq(mki_geometry_feature_paths[i].feature, feature)) {
            return &mki_geometry_feature_paths[i];
        }
    }
    return NULL;
}

static bool mk_is_ordinal_level_feature(const char *feature)
{
    size_t i;
    size_t j;

    for (i = 0; i < mki_geometry_ordinal_scale_count; i++) {
        const mki_ordinal_scale *scale = &mki_geometry_ordinal_scales[i];
        for (j = 0; j < scale->level_count; j++) {
            if (mki_streq(scale->levels[j], feature)) {
                return true;
            }
        }
    }
    return false;
}

/* Reports a feature set that sits at two points on one ordered scale. The
 * diacritic composer can build one: breve plus length mark yields both
 * `ultra-short` and `long`, which is not a segment any language contrasts. */
bool mki_ordinal_conflict(
    const char *const *features,
    size_t feature_count,
    const char **scale_out,
    const char **first_out,
    const char **second_out
)
{
    size_t i;
    size_t j;

    for (i = 0; i < mki_geometry_ordinal_scale_count; i++) {
        const mki_ordinal_scale *scale = &mki_geometry_ordinal_scales[i];
        const char *found = NULL;

        for (j = 0; j < scale->level_count; j++) {
            if (!mki_features_contain(features, feature_count, scale->levels[j])) {
                continue;
            }
            if (found != NULL) {
                if (scale_out != NULL) {
                    *scale_out = scale->name;
                }
                if (first_out != NULL) {
                    *first_out = found;
                }
                if (second_out != NULL) {
                    *second_out = scale->levels[j];
                }
                return true;
            }
            found = scale->levels[j];
        }
    }
    return false;
}

static bool mk_is_metadata_feature(const char *feature)
{
    size_t i;

    for (i = 0; i < mki_default_metadata_feature_count; i++) {
        if (mki_streq(mki_default_metadata_features[i], feature)) {
            return true;
        }
    }
    return false;
}

bool mki_geometry_knows_feature(const char *feature)
{
    if (feature == NULL || feature[0] == '\0') {
        return false;
    }
    return mk_is_metadata_feature(feature) || mki_geometry_scores_feature(feature);
}

bool mki_geometry_scores_feature(const char *feature)
{
    if (feature == NULL || feature[0] == '\0') {
        return false;
    }
    return mk_is_leaf_feature(feature) ||
        mk_is_ordinal_level_feature(feature) ||
        mk_feature_node(feature) != NULL ||
        mk_find_feature_path(feature) != NULL;
}

mk_status mk_feature_distance(
    const char *feature_a,
    const char *feature_b,
    int *out
)
{
    const mki_feature_path *path_a;
    const mki_feature_path *path_b;
    size_t common;
    size_t limit;

    if (feature_a == NULL || feature_b == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }

    /* The domain first, before any equality test: a feature the tree does not
     * contain -- a misspelt one included -- has no path against itself either,
     * not a distance of 0. With both paths in hand, identity needs no special
     * case: the two paths are the same, every element is common, and the
     * arithmetic below yields 0. */
    path_a = mk_find_feature_path(feature_a);
    path_b = mk_find_feature_path(feature_b);
    if (path_a == NULL || path_b == NULL) {
        return MK_ERR_NO_TREE_PATH;
    }

    common = 0;
    limit = path_a->path_count < path_b->path_count ? path_a->path_count : path_b->path_count;
    while (common < limit && mki_streq(path_a->path[common], path_b->path[common])) {
        common++;
    }

    *out = (int)((path_a->path_count - common) + (path_b->path_count - common));
    return MK_OK;
}

static double mk_node_depth_value(const char *node)
{
    size_t i;

    for (i = 0; i < mki_geometry_node_depth_count; i++) {
        if (mki_streq(mki_geometry_node_depths[i].node, node)) {
            return mki_geometry_node_depths[i].depth;
        }
    }
    return 2.0;
}

static const char *mk_geometry_node_parent(const char *node)
{
    size_t i;

    for (i = 0; i < mki_geometry_node_parent_count; i++) {
        if (mki_streq(mki_geometry_node_parents[i].node, node)) {
            return mki_geometry_node_parents[i].parent;
        }
    }
    return "";
}

static const mki_node_weight_preset *mk_find_weight_preset(const char *name)
{
    size_t i;

    if (name == NULL) {
        return NULL;
    }
    for (i = 0; i < mki_geometry_weight_preset_count; i++) {
        if (mki_streq(mki_geometry_weight_presets[i].name, name)) {
            return &mki_geometry_weight_presets[i];
        }
    }
    return NULL;
}

static mk_status mk_resolve_weight_preset(
    const char *node_weights,
    const mki_node_weight_preset **out
)
{
    if (out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    /* NULL alone is the default. "" and "None" are unknown names, so a caller
     * that built the name from a missing value gets an error rather than the
     * default. */
    if (node_weights == NULL) {
        return MK_OK;
    }
    *out = mk_find_weight_preset(node_weights);
    return *out == NULL ? MK_ERR_INVALID_ARGUMENT : MK_OK;
}

bool mki_weight_preset_valid(const char *node_weights)
{
    const mki_node_weight_preset *preset = NULL;

    return mk_resolve_weight_preset(node_weights, &preset) == MK_OK;
}

bool mk_weight_preset_valid(const char *node_weights)
{
    return mki_weight_preset_valid(node_weights);
}

mk_status mk_weight_presets(mk_string_list **out)
{
    const char *names[64];
    size_t i;

    if (out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (mki_geometry_weight_preset_count > sizeof(names) / sizeof(names[0])) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < mki_geometry_weight_preset_count; i++) {
        names[i] = mki_geometry_weight_presets[i].name;
    }
    return mki_string_list_from_borrowed(names, mki_geometry_weight_preset_count, out);
}

static double mk_direct_node_weight(
    const mki_node_weight_preset *preset,
    const char *node
)
{
    size_t i;

    if (preset == NULL) {
        return 1.0;
    }
    for (i = 0; i < preset->weight_count; i++) {
        if (mki_streq(preset->weights[i].node, node)) {
            return preset->weights[i].weight;
        }
    }
    return 1.0;
}

static double mk_resolved_node_weight(
    const mki_node_weight_preset *preset,
    const char *node
)
{
    const char *current;
    double weight = 1.0;

    if (preset == NULL) {
        return 1.0;
    }
    current = node;
    while (current != NULL && current[0] != '\0') {
        weight *= mk_direct_node_weight(preset, current);
        current = mk_geometry_node_parent(current);
    }
    return weight;
}

static double mk_dimension_weight(
    const mki_node_weight_preset *preset,
    const char *node,
    double base_weight
)
{
    if (preset != NULL && preset->flat) {
        return 1.0;
    }
    return base_weight * mk_resolved_node_weight(preset, node);
}

/* Finds or appends the group for `node`, without a bounds check. Groups are
 * made only for nodes mk_feature_node returns, so `groups` needs one slot per
 * distinct node in mki_geometry_feature_to_node; the 128 in mk_score_leaf
 * is far above what the compiled geometry has. */
static mk_node_group *mk_get_group(
    mk_node_group *groups,
    size_t *count,
    const char *node
)
{
    size_t i;

    for (i = 0; i < *count; i++) {
        if (mki_streq(groups[i].node, node)) {
            return &groups[i];
        }
    }
    groups[*count].node = node;
    groups[*count].touched = 1;
    groups[*count].differs = 0;
    groups[*count].in_a = false;
    groups[*count].in_b = false;
    (*count)++;
    return &groups[*count - 1];
}

static void mk_process_node_feature(
    mk_feature_view a,
    mk_feature_view b,
    const char *feature,
    mk_node_group *groups,
    size_t *group_count
)
{
    const char *node;
    mk_node_group *group;
    int in_a;
    int in_b;

    if (mk_is_leaf_feature(feature) || mk_is_ordinal_level_feature(feature)) {
        /* Scored by the leaf loop or by an ordered scale. Letting it also fire
         * the node-group boolean would charge one difference twice. */
        return;
    }
    node = mk_feature_node(feature);
    if (node == NULL) {
        return;
    }

    in_a = mki_view_has(a, feature);
    in_b = mki_view_has(b, feature);
    group = mk_get_group(groups, group_count, node);
    group->in_a = group->in_a || in_a;
    group->in_b = group->in_b || in_b;
    if (in_a != in_b) {
        group->differs = 1;
    }
}

bool mki_is_node_group_feature(const char *feature)
{
    if (feature == NULL || mk_is_leaf_feature(feature) || mk_is_ordinal_level_feature(feature)) {
        return false;
    }
    return mk_feature_node(feature) != NULL;
}

/* The first matching level, in scale order, wins. Compiled rows cannot carry
 * two labels from one scale (the generator refuses them) and neither can a
 * synthesized segment (the resolver refuses it); a runtime model row or a
 * feature set handed to mk_sound_distance can, and is read at whichever of
 * the two comes first in the scale. */
static int mk_ordinal_level(
    mk_feature_view view,
    const mki_ordinal_scale *scale
)
{
    size_t i;

    for (i = 0; i < scale->level_count; i++) {
        if (mki_view_has(view, scale->levels[i])) {
            return (int)i;
        }
    }
    return scale->default_level;
}

int mki_ordinal_level(mk_feature_view view, const mki_ordinal_scale *scale)
{
    return mk_ordinal_level(view, scale);
}

bool mki_ordinal_marked(mk_feature_view view, const mki_ordinal_scale *scale)
{
    size_t i;

    for (i = 0; i < scale->level_count; i++) {
        if (mki_view_has(view, scale->levels[i])) {
            return true;
        }
    }
    return false;
}

/* The share of a dimension's weight charged when it has a value on one side
 * only, under `policy`; `system_share` is the system's own rule for that
 * dimension. Returns false when the dimension is not compared at all. */
static bool mk_one_sided_share(mk_missing_policy policy, double system_share, double *share)
{
    switch (policy) {
    case MK_MISSING_JOINT:
        return false;
    case MK_MISSING_HALF:
        *share = 0.5;
        return true;
    case MK_MISSING_FULL:
        *share = 1.0;
        return true;
    case MK_MISSING_DEFAULT:
    default:
        if (system_share <= 0.0) {
            return false;
        }
        *share = system_share;
        return true;
    }
}

/* The missing-value policy that governs a one-sided dimension whose absent
 * side is a cell of the kind `cell` governs: `cell` itself, or `missing` when
 * `cell` is the default. */
static mk_missing_policy mk_cell_effective(mk_missing_policy missing, mk_missing_policy cell)
{
    return cell == MK_MISSING_DEFAULT ? missing : cell;
}

bool mki_score_params_valid(const mki_score_params *params)
{
    return params->missing >= MK_MISSING_DEFAULT && params->missing <= MK_MISSING_FULL &&
        params->unknown >= MK_MISSING_DEFAULT && params->unknown <= MK_MISSING_FULL &&
        params->inapplicable >= MK_MISSING_DEFAULT && params->inapplicable <= MK_MISSING_FULL;
}

mk_status mki_score_params_from(const mk_score_options *options, mki_score_params *out)
{
    mki_score_params params = MKI_SCORE_DEFAULTS;

    if (options != NULL) {
        if (!MKI_STRUCT_OK(options)) {
            return MK_ERR_INVALID_ARGUMENT;
        }
        params.node_weights = options->node_weights;
        params.missing = options->missing;
        params.unknown = options->unknown;
        params.inapplicable = options->inapplicable;
    }
    if (!mki_weight_preset_valid(params.node_weights) || !mki_score_params_valid(&params)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = params;
    return MK_OK;
}

/* Running totals of one scorer call: the ratio's two terms and the dimension
 * counts reported through mki_score_detail. */
typedef struct mk_tally {
    double weight;
    double diff;
    size_t either;
    size_t both;
    size_t compared;
} mk_tally;

/* One binary or privative dimension, valued -1, 0 (no value) or +1 on each
 * side. `divisor` is 2 for a dimension with two poles and 1 for a privative
 * one, so the system's own one-sided charge is 1/divisor of the weight. */
static void mk_tally_binary(
    mk_tally *t,
    const mki_score_params *params,
    double weight,
    double a_val,
    double b_val,
    double divisor
)
{
    double share;

    if (a_val == 0.0 && b_val == 0.0) {
        return;
    }
    t->either++;
    if (a_val != 0.0 && b_val != 0.0) {
        t->both++;
        t->compared++;
        t->weight += weight;
        t->diff += weight * fabs(a_val - b_val) / divisor;
        return;
    }
    if (!mk_one_sided_share(
            mk_cell_effective(params->missing, params->inapplicable), 1.0 / divisor, &share
        )) {
        return;
    }
    t->compared++;
    t->weight += weight;
    t->diff += weight * share;
}

static void mk_accumulate_ordinal_scales(
    mk_feature_view a,
    mk_feature_view b,
    const mki_node_weight_preset *preset,
    mk_tally *t
)
{
    size_t i;

    for (i = 0; i < mki_geometry_ordinal_scale_count; i++) {
        const mki_ordinal_scale *scale = &mki_geometry_ordinal_scales[i];
        int level_a = mk_ordinal_level(a, scale);
        int level_b = mk_ordinal_level(b, scale);
        bool marked = mki_ordinal_marked(a, scale) || mki_ordinal_marked(b, scale);
        double weight;
        double span;
        int steps;

        /* The property does not apply to at least one of the two segments:
         * a consonant has no vowel height, a toneless segment no tone level.
         * Major class and tone presence carry that difference already, so no
         * missing-value policy charges it, and it is not counted as specified
         * on one side: it is inapplicable, not missing. */
        if (level_a == MKI_ORDINAL_UNDEFINED || level_b == MKI_ORDINAL_UNDEFINED) {
            continue;
        }
        if (marked) {
            t->either++;
        }
        if (scale->level_count < 2) {
            continue;
        }
        /* A default level stands in for an unmarked segment so that `a` and
         * `aː` differ, but two segments that both leave the scale unmarked
         * have told it nothing. Counted, the agreement would make every pair
         * share a compared dimension, so coverage could never report a pair
         * that reaches nothing else, and it would dilute every other
         * difference. */
        if (!marked) {
            continue;
        }

        weight = mk_dimension_weight(preset, scale->node, scale->weight);
        t->both++;
        t->compared++;
        t->weight += weight;
        steps = level_a > level_b ? level_a - level_b : level_b - level_a;
        span = (double)(scale->level_count - 1);
        t->diff += weight * ((double)steps / span);
    }
}

static double mk_dimension_value(
    mk_feature_view view,
    const mki_scalar_dimension *dimension
)
{
    size_t i;

    for (i = 0; i < dimension->positive_count; i++) {
        if (mki_view_has(view, dimension->positive[i])) {
            return 1.0;
        }
    }
    for (i = 0; i < dimension->negative_count; i++) {
        if (mki_view_has(view, dimension->negative[i])) {
            return -1.0;
        }
    }
    return 0.0;
}

/* Every scorer opens the same way: zero what it will write, then resolve the
 * weight preset and check the policy, the only things that can fail before a
 * feature is read. */
static mk_status mk_score_begin(
    const mki_score_params *params,
    double *out,
    double *coverage,
    mki_score_detail *detail,
    const mki_node_weight_preset **preset
)
{
    if (out == NULL || params == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = 0.0;
    if (coverage != NULL) {
        *coverage = 0.0;
    }
    if (detail != NULL) {
        memset(detail, 0, sizeof(*detail));
    }
    if (!mki_score_params_valid(params)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mk_resolve_weight_preset(params->node_weights, preset);
}

/* Closes a scorer call: the ratio, and the detail when asked for. */
static void mk_score_end(const mk_tally *t, size_t declared, double *out, mki_score_detail *detail)
{
    *out = t->weight > 0.0 ? t->diff / t->weight : 0.0;
    if (detail != NULL) {
        detail->numerator = t->diff;
        detail->denominator = t->weight;
        detail->declared = declared;
        detail->either = t->either;
        detail->both = t->both;
        detail->compared = t->compared;
    }
}

/* Coverage for the two categorical scorers. Both skip a dimension neither
 * segment sets, so a pair that sets none of them arrives here having weighed
 * nothing: the 0.0 it scores means "nothing to compare", not "identical". Real
 * inventory rows always reach some dimension; feature sets handed straight to
 * mk_sound_distance need not. */
/* The coverage of a comparison, the same quantity in every system: the share
 * of the system's declared dimensions that entered the comparison. 0.0 means
 * that nothing was compared, so a score of 0.0 is not identity. */
static double mk_coverage(size_t compared, size_t declared)
{
    return declared > 0 ? (double)compared / (double)declared : 0.0;
}

/* The number of node groups the leaf scorer can form: the distinct nodes of
 * the features that are neither leaves nor scale levels. Counted only when a
 * caller asks for the detail. */
static size_t mk_group_node_count(void)
{
    size_t i;
    size_t j;
    size_t count = 0;

    for (i = 0; i < mki_geometry_feature_to_node_count; i++) {
        const mki_feature_node_map *entry = &mki_geometry_feature_to_node[i];
        bool seen = false;

        if (!mki_is_node_group_feature(entry->feature)) {
            continue;
        }
        for (j = 0; j < i; j++) {
            const mki_feature_node_map *earlier = &mki_geometry_feature_to_node[j];
            if (mki_is_node_group_feature(earlier->feature) && mki_streq(earlier->node, entry->node)) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            count++;
        }
    }
    return count;
}

static mk_status mk_score_scalar(
    const mki_builtin_system *system,
    mk_feature_view a,
    mk_feature_view b,
    const mki_score_params *params,
    double *out,
    double *coverage,
    mki_score_detail *detail
)
{
    size_t i;
    mk_tally t;
    const mki_node_weight_preset *preset = NULL;
    mk_status status = mk_score_begin(params, out, coverage, detail, &preset);

    if (status != MK_OK) {
        return status;
    }
    if (system == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }

    memset(&t, 0, sizeof(t));
    for (i = 0; i < system->scalar_dimension_count; i++) {
        const mki_scalar_dimension *dimension = &system->scalar_dimensions[i];

        mk_tally_binary(
            &t,
            params,
            mk_dimension_weight(preset, dimension->geometry_node, dimension->weight),
            mk_dimension_value(a, dimension),
            mk_dimension_value(b, dimension),
            dimension->negative_count == 0 ? 1.0 : 2.0
        );
    }

    mk_accumulate_ordinal_scales(a, b, preset, &t);

    mk_score_end(&t, system->scalar_dimension_count + mki_geometry_ordinal_scale_count, out, detail);
    if (coverage != NULL) {
        *coverage = mk_coverage(t.compared, system->scalar_dimension_count + mki_geometry_ordinal_scale_count);
    }
    return MK_OK;
}

static mk_status mk_score_leaf(
    const mki_builtin_system *system,
    mk_feature_view a,
    mk_feature_view b,
    const mki_score_params *params,
    double *out,
    double *coverage,
    mki_score_detail *detail
)
{
    size_t i;
    mk_tally t;
    mk_node_group groups[128];
    size_t group_count;
    const mki_node_weight_preset *preset = NULL;
    mk_status status = mk_score_begin(params, out, coverage, detail, &preset);

    /* Scores against the compiled geometry alone, so it has no use for the
     * system and tolerates a NULL one. */
    (void)system;
    if (status != MK_OK) {
        return status;
    }

    memset(&t, 0, sizeof(t));
    for (i = 0; i < mki_geometry_leaf_count; i++) {
        const mki_geometry_leaf *leaf = &mki_geometry_leaves[i];
        bool a_pos = leaf->positive[0] != '\0' && mki_view_has(a, leaf->positive);
        bool a_neg = leaf->negative[0] != '\0' && mki_view_has(a, leaf->negative);
        bool b_pos = leaf->positive[0] != '\0' && mki_view_has(b, leaf->positive);
        bool b_neg = leaf->negative[0] != '\0' && mki_view_has(b, leaf->negative);

        mk_tally_binary(
            &t,
            params,
            mk_dimension_weight(preset, leaf->parent, leaf->weight),
            a_pos ? 1.0 : (a_neg ? -1.0 : 0.0),
            b_pos ? 1.0 : (b_neg ? -1.0 : 0.0),
            leaf->negative[0] == '\0' ? 1.0 : 2.0
        );
    }

    memset(groups, 0, sizeof(groups));
    group_count = 0;
    for (i = 0; i < a.count; i++) {
        mk_process_node_feature(a, b, a.features[i], groups, &group_count);
    }
    for (i = 0; i < b.count; i++) {
        if (!mki_view_has(a, b.features[i])) {
            mk_process_node_feature(a, b, b.features[i], groups, &group_count);
        }
    }

    /* A node group is a label set: two labels at one node that differ cost the
     * group's weight, and so, by the system's own rule, does a label against
     * none at that node. */
    for (i = 0; i < group_count; i++) {
        double weight = mk_dimension_weight(
            preset,
            groups[i].node,
            1.0 / mk_node_depth_value(groups[i].node)
        );
        double share;

        t.either++;
        if (groups[i].in_a && groups[i].in_b) {
            t.both++;
            t.compared++;
            t.weight += weight;
            if (groups[i].differs) {
                t.diff += weight;
            }
        } else if (mk_one_sided_share(
                       mk_cell_effective(params->missing, params->inapplicable), 1.0, &share
                   )) {
            t.compared++;
            t.weight += weight;
            t.diff += weight * share;
        }
    }

    mk_accumulate_ordinal_scales(a, b, preset, &t);

    {
        size_t declared = detail != NULL || coverage != NULL
            ? mki_geometry_leaf_count + mk_group_node_count() + mki_geometry_ordinal_scale_count
            : 0;

        mk_score_end(&t, detail != NULL ? declared : 0, out, detail);
        if (coverage != NULL) {
            *coverage = mk_coverage(t.compared, declared);
        }
    }
    return MK_OK;
}

static bool mk_label_value(
    mk_feature_view view,
    const char *feature,
    double *out
)
{
    char state = mki_view_valued_state(view, feature);

    if (state == '\0') {
        return false;
    }
    /* Not compared: '0' the feature does not apply, '?' its value is
     * unknown here, '.' a table that does not say which of the two. */
    if (state == '.' || state == '0' || state == '?') {
        return false;
    }
    if (state == '+') {
        *out = 1.0;
    } else if (state == '-') {
        *out = -1.0;
    } else {
        *out = 0.0;
    }
    return true;
}

static mk_status mk_score_valued(
    const mki_builtin_system *system,
    mk_feature_view a,
    mk_feature_view b,
    const mki_score_params *params,
    double *out,
    double *coverage,
    mki_score_detail *detail
)
{
    size_t i;
    mk_tally t;
    const mki_node_weight_preset *preset = NULL;
    mk_status status = mk_score_begin(params, out, coverage, detail, &preset);

    if (status != MK_OK) {
        return status;
    }
    /* Reads the system's geometry map, so unlike the two categorical scorers it
     * cannot answer without one. mki_scorer_for never hands a NULL system here. */
    if (system == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }

    memset(&t, 0, sizeof(t));
    for (i = 0; i < system->geometry_map_count; i++) {
        double a_val = 0.0;
        double b_val = 0.0;
        bool a_ok = mk_label_value(a, system->geometry_map[i].feature, &a_val);
        bool b_ok = mk_label_value(b, system->geometry_map[i].feature, &b_val);
        /* P-base's `n` reads as 0.0: compared against a pole when both rows
         * have a cell, but not a value of its own against a missing one. */
        bool a_set = a_ok && a_val != 0.0;
        bool b_set = b_ok && b_val != 0.0;
        double weight;
        double share;

        if (!a_set && !b_set) {
            continue;
        }
        t.either++;
        weight = system->dimension_weights != NULL ? system->dimension_weights[i] : 0.5;
        weight = mk_dimension_weight(preset, system->geometry_map[i].node, weight);
        if (a_ok && b_ok) {
            t.both++;
            t.compared++;
            t.weight += weight;
            t.diff += weight * fabs(a_val - b_val) / 2.0;
            continue;
        }
        /* A value against none. The system's own rule is not to compare it;
         * the cell policies tell a `0` (inapplicable) from a `?`, a `.` or
         * an unlisted feature (unknown). Here exactly one side is set and
         * the other has no comparable value. */
        {
            char absent = mki_view_valued_state(a_set ? b : a, system->geometry_map[i].feature);
            mk_missing_policy cell = absent == '0' ? params->inapplicable : params->unknown;

            if (!mk_one_sided_share(mk_cell_effective(params->missing, cell), 0.0, &share)) {
                continue;
            }
        }
        t.compared++;
        t.weight += weight;
        t.diff += weight * share;
    }

    mk_score_end(&t, system->geometry_map_count, out, detail);
    /* The share of the system's declared dimensions on which both segments
     * actually had a value. Without it, a score of 0.0 is ambiguous between
     * "identical" and "nothing in common to compare" -- and the second happens:
     * PHOIBLE writes `.` in many cells, and a pair whose overlap is entirely
     * `.` would score a confident zero. See docs/guide/c-api.md. */
    if (coverage != NULL) {
        *coverage = mk_coverage(t.compared, system->geometry_map_count);
    }
    return MK_OK;
}

mki_scorer mki_scorer_for(const mki_builtin_system *system)
{
    switch (mki_scorer_kind_of(system)) {
    case MKI_SCORER_LEAF:
        return mk_score_leaf;
    case MKI_SCORER_SCALAR:
        return mk_score_scalar;
    case MKI_SCORER_VALUED:
        return mk_score_valued;
    case MKI_SCORER_NONE:
    default:
        return NULL;
    }
}

const char *mki_scorer_name(mki_scorer scorer)
{
    if (scorer == mk_score_leaf) {
        return "leaf";
    }
    if (scorer == mk_score_scalar) {
        return "scalar";
    }
    if (scorer == mk_score_valued) {
        return "valued";
    }
    return "none";
}

mk_status mk_sound_distance(
    mk_feature_view a,
    mk_feature_view b,
    const mk_score_options *options,
    double *out
)
{
    mki_score_params params;
    size_t i;
    mk_status status;

    if (out == NULL ||
        (a.count > 0 && a.features == NULL) ||
        (b.count > 0 && b.features == NULL)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = 0.0;
    status = mki_score_params_from(options, &params);
    if (status != MK_OK) {
        return status;
    }
    for (i = 0; i < a.count; i++) {
        if (!mki_geometry_knows_feature(a.features[i])) {
            return MK_ERR_UNKNOWN_FEATURE;
        }
    }
    for (i = 0; i < b.count; i++) {
        if (!mki_geometry_knows_feature(b.features[i])) {
            return MK_ERR_UNKNOWN_FEATURE;
        }
    }
    /* No system means the leaf scorer (mki_scorer_kind_of(NULL)); calling it
     * directly keeps the call visibly non-NULL. */
    return mk_score_leaf(NULL, a, b, &params, out, NULL, NULL);
}

mk_status mki_resolve_weight_preset(const char *name, const mki_node_weight_preset **out)
{
    return mk_resolve_weight_preset(name, out);
}

double mki_dimension_weight(const mki_node_weight_preset *preset, const char *node, double base_weight)
{
    return mk_dimension_weight(preset, node, base_weight);
}

double mki_node_depth_value(const char *node)
{
    return mk_node_depth_value(node);
}

bool mki_node_within(const char *node, const char *ancestor)
{
    const char *current = node;

    if (node == NULL || ancestor == NULL) {
        return false;
    }
    while (current != NULL && current[0] != '\0') {
        if (mki_streq(current, ancestor)) {
            return true;
        }
        current = mk_geometry_node_parent(current);
    }
    return false;
}
