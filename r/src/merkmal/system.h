#ifndef MK_SYSTEM_H
#define MK_SYSTEM_H

/* A system as the registry holds it: either a borrowed compiled-in model or
 * one parsed from caller-supplied text and owned by this struct. */

#include "merkmal.h"

#include "generated/builtin_data.h"
#include "model_text.h"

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

#endif
