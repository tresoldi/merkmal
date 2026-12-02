#include "basis.h"

#include "geometry.h"
#include "strings.h"

#include <stdlib.h>
#include <string.h>

bool mki_view_has(mk_feature_view view, const char *label)
{
    return mki_features_contain(view.features, view.count, label);
}

bool mki_view_has_any(mk_feature_view view, const char *const *labels, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (mki_view_has(view, labels[i])) {
            return true;
        }
    }
    return false;
}

char mki_view_valued_state(mk_feature_view view, const char *feature)
{
    size_t len;
    size_t i;

    if (feature == NULL || feature[0] == '\0') {
        return '\0';
    }
    len = strlen(feature);
    for (i = 0; i < view.count; i++) {
        const char *item = view.features[i];

        if (strncmp(item, feature, len) == 0 && item[len] == '=') {
            return item[len + 1];
        }
    }
    return '\0';
}

mki_scorer_kind mki_scorer_kind_of(const mki_builtin_system *system)
{
    if (system == NULL) {
        return MKI_SCORER_LEAF;
    }
    if (system->kind == MKI_SYSTEM_VALUED) {
        return MKI_SCORER_VALUED;
    }
    if (system->kind != MKI_SYSTEM_CATEGORICAL) {
        return MKI_SCORER_NONE;
    }
    if (system->scalar_dimensions != NULL && system->scalar_dimension_count > 0) {
        return MKI_SCORER_SCALAR;
    }
    return MKI_SCORER_LEAF;
}

static size_t mk_basis_count(const mki_builtin_system *builtin, mki_scorer_kind scorer)
{
    size_t n = 0;
    size_t i;
    size_t j;

    if (scorer == MKI_SCORER_VALUED) {
        return builtin->geometry_map_count;
    }
    n = scorer == MKI_SCORER_SCALAR ? builtin->scalar_dimension_count : mki_clements_hume_leaf_count;
    n += mki_clements_hume_ordinal_scale_count;
    if (scorer == MKI_SCORER_LEAF) {
        for (i = 0; i < mki_clements_hume_feature_to_node_count; i++) {
            const mki_feature_node_map *map = &mki_clements_hume_feature_to_node[i];
            int first = 1;

            if (!mki_is_node_group_feature(map->feature)) {
                continue;
            }
            for (j = 0; j < i; j++) {
                if (mki_is_node_group_feature(mki_clements_hume_feature_to_node[j].feature) &&
                    mki_streq(mki_clements_hume_feature_to_node[j].node, map->node)) {
                    first = 0;
                    break;
                }
            }
            n += (size_t)first;
        }
    }
    return n;
}

static mki_dimension *mk_basis_find_group(mki_dimension *dims, size_t count, const char *node)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (dims[i].kind == MKI_DIM_GROUP && mki_streq(dims[i].node, node)) {
            return &dims[i];
        }
    }
    return NULL;
}

mk_status mki_basis_build(const mki_builtin_system *builtin, mki_basis *out)
{
    mki_scorer_kind scorer;
    size_t width;
    mki_dimension *dims;
    size_t n = 0;
    size_t i;

    if (builtin == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));

    scorer = mki_scorer_kind_of(builtin);
    if (scorer == MKI_SCORER_NONE) {
        return MK_ERR_UNSUPPORTED_MODEL;
    }

    width = mk_basis_count(builtin, scorer);
    dims = (mki_dimension *)calloc(width + 1, sizeof(*dims));
    if (dims == NULL) {
        return MK_ERR_OOM;
    }

    if (scorer == MKI_SCORER_VALUED) {
        for (i = 0; i < builtin->geometry_map_count; i++) {
            mki_dimension *d = &dims[n++];

            d->kind = MKI_DIM_BINARY;
            d->name = builtin->geometry_map[i].feature;
            d->node = builtin->geometry_map[i].node;
            d->base_weight = builtin->dimension_weights != NULL ? builtin->dimension_weights[i] : 0.5;
            d->divisor = 2.0;
            d->valued_index = i;
        }
    } else {
        if (scorer == MKI_SCORER_SCALAR) {
            for (i = 0; i < builtin->scalar_dimension_count; i++) {
                const mki_scalar_dimension *sd = &builtin->scalar_dimensions[i];
                mki_dimension *d = &dims[n++];

                d->kind = MKI_DIM_BINARY;
                d->name = sd->name;
                d->node = sd->geometry_node;
                d->base_weight = sd->weight;
                d->divisor = sd->negative_count == 0 ? 1.0 : 2.0;
                d->scalar = sd;
            }
        } else {
            for (i = 0; i < mki_clements_hume_leaf_count; i++) {
                const mki_geometry_leaf *leaf = &mki_clements_hume_leaves[i];
                mki_dimension *d = &dims[n++];

                d->kind = MKI_DIM_BINARY;
                d->name = leaf->name;
                d->node = leaf->parent;
                d->base_weight = leaf->weight;
                d->divisor = leaf->negative[0] == '\0' ? 1.0 : 2.0;
                d->leaf = leaf;
            }
        }
        for (i = 0; i < mki_clements_hume_ordinal_scale_count; i++) {
            const mki_ordinal_scale *scale = &mki_clements_hume_ordinal_scales[i];
            mki_dimension *d = &dims[n++];

            if (scale->level_count > 63) {
                free(dims);
                return MK_ERR_UNSUPPORTED_MODEL;
            }
            d->kind = MKI_DIM_ORDINAL;
            d->name = scale->name;
            d->node = scale->node;
            d->base_weight = scale->weight;
            d->scale = scale;
        }
        if (scorer == MKI_SCORER_LEAF) {
            for (i = 0; i < mki_clements_hume_feature_to_node_count; i++) {
                const mki_feature_node_map *map = &mki_clements_hume_feature_to_node[i];
                mki_dimension *d;

                if (!mki_is_node_group_feature(map->feature)) {
                    continue;
                }
                d = mk_basis_find_group(dims, n, map->node);
                if (d == NULL) {
                    d = &dims[n++];
                    d->kind = MKI_DIM_GROUP;
                    d->name = map->node;
                    d->node = map->node;
                    d->base_weight = 1.0 / mki_node_depth_value(map->node);
                }
                if (d->label_count == MKI_BASIS_MAX_GROUP_LABELS) {
                    free(dims);
                    return MK_ERR_UNSUPPORTED_MODEL;
                }
                d->labels[d->label_count++] = map->feature;
            }
        }
    }

    for (i = 0; i < n; i++) {
        size_t j;
        for (j = 0; j < i; j++) {
            if (mki_streq(dims[i].name, dims[j].name)) {
                free(dims);
                return MK_ERR_UNSUPPORTED_MODEL;
            }
        }
    }

    out->scorer = scorer;
    out->dimensions = dims;
    out->count = n;
    return MK_OK;
}

void mki_basis_clear(mki_basis *basis)
{
    if (basis == NULL) {
        return;
    }
    free(basis->dimensions);
    memset(basis, 0, sizeof(*basis));
}

size_t mki_basis_segment_vector_width(const mki_builtin_system *builtin)
{
    mki_scorer_kind scorer = mki_scorer_kind_of(builtin);
    size_t i;
    size_t group_labels = 0;

    if (scorer == MKI_SCORER_VALUED) {
        return builtin->geometry_map_count;
    }
    if (scorer == MKI_SCORER_SCALAR) {
        return builtin->scalar_dimension_count + mki_clements_hume_ordinal_scale_count;
    }
    if (scorer != MKI_SCORER_LEAF) {
        return 0;
    }
    for (i = 0; i < mki_clements_hume_feature_to_node_count; i++) {
        if (mki_is_node_group_feature(mki_clements_hume_feature_to_node[i].feature)) {
            group_labels++;
        }
    }
    return mki_clements_hume_leaf_count + mki_clements_hume_ordinal_scale_count + group_labels;
}
