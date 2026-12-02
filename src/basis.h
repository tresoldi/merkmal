#ifndef MK_BASIS_H
#define MK_BASIS_H

/* The scoring basis of a system: which scorer it uses, which dimensions that
 * scorer reads in order, and how to read a feature view along each dimension.
 *
 * Shared by the scorers (geometry.c), feature vectors (vector.c), and abstract
 * segments (bundle.c) so none of them re-derives the scorer choice or the
 * column list on its own. */

#include "generated/builtin_data.h"
#include "merkmal.h"

#include <stdbool.h>
#include <stddef.h>

/* A bundle cell's mask is 64 bits, one per group label. */
#define MKI_BASIS_MAX_GROUP_LABELS 64

typedef enum mki_scorer_kind {
    MKI_SCORER_NONE = 0,
    MKI_SCORER_LEAF,
    MKI_SCORER_SCALAR,
    MKI_SCORER_VALUED
} mki_scorer_kind;

typedef enum mki_dimension_kind {
    MKI_DIM_BINARY,
    MKI_DIM_ORDINAL,
    MKI_DIM_GROUP
} mki_dimension_kind;

typedef struct mki_dimension {
    mki_dimension_kind kind;
    const char *name;
    const char *node;
    double base_weight;
    double divisor;
    const mki_scalar_dimension *scalar;
    const mki_geometry_leaf *leaf;
    size_t valued_index;
    const mki_ordinal_scale *scale;
    const char *labels[MKI_BASIS_MAX_GROUP_LABELS];
    size_t label_count;
} mki_dimension;

typedef struct mki_basis {
    mki_scorer_kind scorer;
    mki_dimension *dimensions;
    size_t count;
} mki_basis;

/* Which scorer a system uses. Selected here and nowhere else.
 * A NULL system is the compiled geometry alone (MKI_SCORER_LEAF). */
mki_scorer_kind mki_scorer_kind_of(const mki_builtin_system *system);

/* Builds the system's dimension basis. On MK_OK, release with mki_basis_clear.
 * Returns MK_ERR_UNSUPPORTED_MODEL for an unknown system kind, an ordinal
 * scale with more than 63 levels, a node group with more than 64 labels, or
 * duplicate dimension names. */
mk_status mki_basis_build(const mki_builtin_system *builtin, mki_basis *out);
void mki_basis_clear(mki_basis *basis);

/* Number of numeric vector columns for one segment in `builtin`, without
 * allocating a basis: one per binary or ordinal dimension, and one per label
 * in each node group. */
size_t mki_basis_segment_vector_width(const mki_builtin_system *builtin);

/* Feature-view predicates shared across geometry, cluster, bundle, vector,
 * and resolver. */
bool mki_view_has(mk_feature_view view, const char *label);
bool mki_view_has_any(mk_feature_view view, const char *const *labels, size_t count);
/* State character in a valued row ("name=state"), or '\0' if absent. */
char mki_view_valued_state(mk_feature_view view, const char *feature);

#endif
