#ifndef MK_SYSTEM_H
#define MK_SYSTEM_H

/* A system as the registry holds it: either a borrowed compiled-in model or
 * one parsed from caller-supplied text and owned by this struct. */

#include "merkmal.h"

#include "generated/builtin_data.h"
#include "model_text.h"

#include <stdbool.h>
#include <stdint.h>

struct mk_system {
    /* Points at `owned` when `owns` is set, and at a compiled-in table
     * otherwise. Everything downstream reads only through this. */
    const mki_builtin_system *builtin;
    mki_builtin_system owned;
    /* Mutable allocations borrowed by `owned` when `owns` is set, kept here so
     * the destructor frees them without casting away const. */
    char *owned_name;
    mki_owned_valued owned_valued;
    bool owns;
};

/* Whether a resolved segment is a tone. In a categorical system the resolver
 * marks a tone token `tonal-autosegment`. PHOIBLE lists tones as rows of its
 * own, valued `tone=+` and with no value on any segmental dimension; no other
 * row has `tone=+`. A tone and a segment are on different tiers. */
bool mki_view_is_tone(mk_feature_view view);

/* Whether a resolved segment is one of CLTS's placeholder consonants, which
 * name an unspecified place, manner or voicing (src/bundle.c). */
bool mki_view_is_underspecified(mk_feature_view view);

/* Whether such a segment leaves the dimension `column` under `node` open: its
 * value is unknown, not "does not apply". Shared by the bundle, which opens the
 * cell, and the feature vector, which writes NaN. */
bool mki_view_leaves_open(mk_feature_view view, const char *node, const char *column);

/* Scores two resolved segments as abstract segments, a placeholder's
 * unspecified columns open: `out` is the point score over the dimensions both
 * specify, `coverage` and `why` as mk_bundle_compare reports them. Either
 * output pointer but `out` may be NULL. */
mk_status mki_bundle_score_views(
    const mk_system *system,
    mk_feature_view a,
    mk_feature_view b,
    const char *node_weights,
    double *out,
    double *coverage,
    mk_comparability *why
);

/* The atoms of one bundle column for natural classes (src/natural.c): the
 * values a specified cell holds, as bits of the column's mask. False when the
 * cell names none (does not apply, unknown, alternatives). */
bool mki_bundle_atoms(const mk_bundle *bundle, size_t column, uint64_t *mask_out);
/* The number of levels of an ordinal column, 0 for any other column. */
size_t mki_bundle_column_levels(const mk_bundle *bundle, size_t column);
/* "column=value" for the values in `mask` (a range for an ordinal column);
 * free with free(). */
mk_status mki_bundle_atom_text(const mk_bundle *bundle, size_t column, uint64_t mask, char **out);
/* The canonical text of cell `column`, as mk_bundle_get writes it, by index;
 * free with free(). */
mk_status mki_bundle_cell_text(const mk_bundle *bundle, size_t column, char **out);

#endif
