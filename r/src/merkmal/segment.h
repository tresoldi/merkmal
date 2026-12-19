#ifndef MK_SEGMENT_H
#define MK_SEGMENT_H

/* Scoring resolved segments, and the resolved-segment handle.
 *
 * Every comparison of two segments in the library -- of graphemes, of
 * handles, of candidate sets, in a distance matrix, in the anchored ranking of
 * a bundle's compatible graphemes -- resolves each side once and scores the two
 * resolutions here, so a segment scores the same whichever way it is reached. */

#include "geometry.h"
#include "resolver.h"

struct mk_segment {
    const mk_system *system;
    /* The grapheme as the caller wrote it, owned. */
    char *grapheme;
    /* Resolved in place and never copied: an inventory resolution's features
     * may point into its own inline array. */
    mki_resolution resolution;
};

#endif
