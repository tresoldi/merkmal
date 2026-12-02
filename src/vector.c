/* Fixed-width numeric feature vectors. See merkmal.h for the contract.
 *
 * Everything else in this library hands back feature *labels*, which is the
 * right shape for reasoning about a segment and the wrong one for any model
 * that wants numbers. Writing the label-to-number mapping by hand is easy to
 * get wrong in a way nothing catches: the valued systems mix a three-way value
 * with a missingness marker in the same cell, so `anterior=.` and `anterior=-`
 * both look like "not plus" to a naive reader and mean different things.
 *
 * The convention is the one the CLTS-adjacent `soundvectors` uses (Rubehn,
 * Nieder, Forkel & List 2024), because a vector nobody else can read is not
 * worth much:
 *
 *   +1  the feature is present
 *   -1  the feature applies to this kind of segment and is absent
 *    0  the feature does not apply, or the source does not say
 *
 * Ordered scales cannot use that, because 0 already means "not applicable" and
 * a scale's middle level is not that. A scale with n levels maps its k-th level,
 * counting from 1, to k/n, so its values live in (0, 1] and 0 stays free to
 * mean "no value on this scale". Mixing a bounded ordinal with a three-valued flag in one vector is a
 * little untidy; ambiguity about what 0 means would be worse.
 *
 * The basis differs by system because the systems genuinely differ: a valued
 * system's columns are its inventory's own feature columns, a system with
 * declared scalar_dimensions uses those, and the rest use the geometry it
 * scores through. mk_system_vector_labels reports whichever it is, so a caller
 * never has to guess the width or the order. */

#include "vector.h"

#include "basis.h"
#include "generated/builtin_data.h"
#include "geometry.h"
#include "inventory.h"
#include "resolver.h"
#include "string_list.h"
#include "strings.h"
#include "system.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <string.h>

/* A synthesized cluster is scored from its parts as well as from its own
 * features, so a categorical system's vector continues after the segment
 * columns with the number of parts and one block of segment columns per part,
 * up to the three a cluster can have. A single segment has 0 parts and zero
 * blocks; its segment columns are unchanged, and lead every vector. Valued
 * systems synthesize no clusters and have the segment columns only. */
#define MK_VECTOR_CLUSTER_PARTS 3

static bool mk_vector_has_cluster_columns(const mki_builtin_system *builtin)
{
    return mki_scorer_kind_of(builtin) != MKI_SCORER_VALUED;
}

size_t mki_vector_width_of(const mki_builtin_system *builtin)
{
    size_t segment = mki_basis_segment_vector_width(builtin);

    if (!mk_vector_has_cluster_columns(builtin)) {
        return segment;
    }
    return segment + 1 + MK_VECTOR_CLUSTER_PARTS * segment;
}

mk_status mk_system_vector_width(const mk_system *system, size_t *out)
{
    if (system == NULL || system->builtin == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = mki_vector_width_of(system->builtin);
    return MK_OK;
}

mk_status mk_system_vector_labels(const mk_system *system, mk_string_list **out)
{
    mki_basis basis;
    char **names = NULL;
    mk_status status;
    size_t width;
    size_t i;
    size_t j;
    size_t n = 0;

    if (system == NULL || system->builtin == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    status = mki_basis_build(system->builtin, &basis);
    if (status != MK_OK) {
        return status;
    }
    width = mki_vector_width_of(system->builtin);
    /* +1 so a zero-width system still gets a non-NULL allocation. Every name is
     * an owned copy, so node-group labels can be composed here. */
    names = (char **)calloc(width + 1, sizeof(*names));
    if (names == NULL) {
        mki_basis_clear(&basis);
        return MK_ERR_OOM;
    }

    for (i = 0; i < basis.count && status == MK_OK; i++) {
        const mki_dimension *dim = &basis.dimensions[i];

        if (dim->kind == MKI_DIM_GROUP) {
            for (j = 0; j < dim->label_count && status == MK_OK; j++) {
                /* "Manner=fricative": the node the scorer groups by, and the label. */
                size_t len = strlen(dim->node) + 1 + strlen(dim->labels[j]) + 1;

                names[n] = (char *)malloc(len);
                if (names[n] == NULL) {
                    status = MK_ERR_OOM;
                    break;
                }
                snprintf(names[n++], len, "%s=%s", dim->node, dim->labels[j]);
            }
        } else {
            names[n] = mki_strdup_internal(dim->name);
            status = names[n++] == NULL ? MK_ERR_OOM : MK_OK;
        }
    }

    if (status == MK_OK && mk_vector_has_cluster_columns(system->builtin)) {
        size_t segment = n;
        size_t part;

        names[n] = mki_strdup_internal("components");
        status = names[n++] == NULL ? MK_ERR_OOM : MK_OK;
        for (part = 1; part <= MK_VECTOR_CLUSTER_PARTS && status == MK_OK; part++) {
            for (i = 0; i < segment && status == MK_OK; i++) {
                /* "c2:vocoid": the column of the second part. */
                size_t len = strlen(names[i]) + 4;

                names[n] = (char *)malloc(len);
                if (names[n] == NULL) {
                    status = MK_ERR_OOM;
                    break;
                }
                snprintf(names[n++], len, "c%zu:%s", part, names[i]);
            }
        }
    }
    if (status == MK_OK) {
        status = mk_string_list_new((const char *const *)names, n, out);
    }
    for (i = 0; i < n; i++) {
        free(names[i]);
    }
    free(names);
    mki_basis_clear(&basis);
    return status;
}

/* An ordered scale's column: the k-th of n levels, counting from 1, as k/n, so
 * 0 keeps meaning "no value on this scale". Read exactly as the scorers read
 * it, unmarked default included; ignoring the default would make a vowel with
 * no explicit level look like a segment the scale does not apply to. */
static double mk_vector_scale_value(mk_feature_view view, const mki_ordinal_scale *scale)
{
    int level = mki_ordinal_level(view, scale);

    if (level == MKI_ORDINAL_UNDEFINED) {
        return 0.0;
    }
    return (double)(level + 1) / (double)scale->level_count;
}

/* Writes exactly mki_basis_segment_vector_width(builtin) values; the caller has
 * checked that `values` has room. */
static void mk_vector_fill(
    const mki_basis *basis,
    mk_feature_view view,
    double *values
)
{
    size_t i;
    size_t j;
    size_t slot = 0;

    for (i = 0; i < basis->count; i++) {
        const mki_dimension *dim = &basis->dimensions[i];

        if (dim->kind == MKI_DIM_ORDINAL) {
            values[slot++] = mk_vector_scale_value(view, dim->scale);
        } else if (dim->kind == MKI_DIM_GROUP) {
            /* Node groups one-hot: +1 the label is present, -1 its node is set
             * by another label, 0 the node is unset. Equal columns are equal
             * label sets at the node, which is all the scorer asks of a group. */
            bool touched = mki_view_has_any(view, dim->labels, dim->label_count);

            for (j = 0; j < dim->label_count; j++) {
                if (mki_view_has(view, dim->labels[j])) {
                    values[slot++] = 1.0;
                } else {
                    values[slot++] = touched ? -1.0 : 0.0;
                }
            }
        } else if (basis->scorer == MKI_SCORER_VALUED) {
            char state = mki_view_valued_state(view, dim->name);

            /* '+' and '-' assert a value. '?' says the value is unknown, which
             * is not "does not apply", so it is NaN rather than 0. '0' (does not
             * apply), the P-base 'n', 'o' and 'x', and '.' (a table that does
             * not say which) are 0. */
            if (state == '+') {
                values[slot++] = 1.0;
            } else if (state == '-') {
                values[slot++] = -1.0;
            } else if (state == '?') {
                values[slot++] = (double)NAN;
            } else {
                values[slot++] = 0.0;
            }
        } else if (basis->scorer == MKI_SCORER_SCALAR) {
            const mki_scalar_dimension *sd = dim->scalar;

            if (mki_view_has_any(view, sd->positive, sd->positive_count)) {
                values[slot++] = 1.0;
            } else if (mki_view_has_any(view, sd->negative, sd->negative_count)) {
                values[slot++] = -1.0;
            } else {
                values[slot++] = 0.0;
            }
        } else {
            const mki_geometry_leaf *leaf = dim->leaf;

            if (mki_view_has(view, leaf->positive)) {
                values[slot++] = 1.0;
            } else if (mki_view_has(view, leaf->negative)) {
                values[slot++] = -1.0;
            } else {
                values[slot++] = 0.0;
            }
        }
    }
}

/* A placeholder consonant's unspecified columns are unknown, not absent: NaN,
 * as a valued system's '?' is, in the same column order as mk_vector_fill. */
static void mk_vector_open_unspecified(
    const mki_basis *basis,
    mk_feature_view view,
    double *values
)
{
    size_t i;
    size_t j;
    size_t slot = 0;

    if (basis->scorer == MKI_SCORER_VALUED || !mki_view_is_underspecified(view)) {
        return;
    }
    for (i = 0; i < basis->count; i++) {
        const mki_dimension *dim = &basis->dimensions[i];

        if (dim->kind == MKI_DIM_GROUP) {
            for (j = 0; j < dim->label_count; j++, slot++) {
                if (mki_view_leaves_open(view, dim->node, dim->labels[j])) {
                    values[slot] = (double)NAN;
                }
            }
        } else {
            if (mki_view_leaves_open(view, dim->node, dim->name)) {
                values[slot] = (double)NAN;
            }
            slot++;
        }
    }
}

mk_status mk_system_feature_vector(
    const mk_system *system,
    const char *utf8_grapheme,
    double *values,
    size_t capacity,
    size_t *written
)
{
    mki_basis basis;
    mki_resolution entry;
    mk_feature_view view;
    mk_status status;
    size_t width;

    if (system == NULL || system->builtin == NULL || written == NULL ||
        (values == NULL && capacity != 0)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *written = 0;
    width = mki_vector_width_of(system->builtin);
    if (values == NULL || capacity < width) {
        /* Reporting the width even on failure means a caller can size a buffer
         * from one failed call rather than needing mk_system_vector_width. */
        *written = width;
        return MK_ERR_INVALID_ARGUMENT;
    }

    status = mki_resolve(system, utf8_grapheme, &entry);
    if (status != MK_OK) {
        return status;
    }
    status = mki_basis_build(system->builtin, &basis);
    if (status != MK_OK) {
        mki_resolution_clear(&entry);
        return status;
    }
    view = mki_view_of(&entry);
    mk_vector_fill(&basis, view, values);
    mk_vector_open_unspecified(&basis, view, values);
    if (mk_vector_has_cluster_columns(system->builtin)) {
        size_t segment = mki_basis_segment_vector_width(system->builtin);
        size_t component_count = mki_resolution_component_count(&entry);
        double *parts = values + segment + 1;
        size_t part;

        values[segment] = (double)component_count;
        for (part = 0; part < MK_VECTOR_CLUSTER_PARTS; part++) {
            double *block = parts + part * segment;

            if (part < component_count) {
                mk_feature_view component = mki_resolution_component_view(&entry, part);

                mk_vector_fill(&basis, component, block);
            } else {
                memset(block, 0, segment * sizeof(*block));
            }
        }
    }
    mki_basis_clear(&basis);
    mki_resolution_clear(&entry);
    *written = width;
    return MK_OK;
}

mk_status mk_system_inventory(const mk_system *system, mk_string_list **out)
{
    const char *scratch[MKI_MAX_ENTRY_FEATURES];
    const char **items;
    mki_entry_view row;
    size_t count;
    size_t i;
    mk_status status;

    if (system == NULL || system->builtin == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    count = system->builtin->entry_count;
    /* +1 so an empty inventory still gets a non-NULL allocation. */
    items = (const char **)malloc((count + 1) * sizeof(*items));
    if (items == NULL) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < count; i++) {
        mki_inventory_row(system->builtin, i, scratch, &row);
        items[i] = row.grapheme;
    }
    status = mki_string_list_from_borrowed(items, count, out);
    free(items);
    return status;
}
