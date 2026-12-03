#ifndef MK_NORMALIZE_H
#define MK_NORMALIZE_H

/* Turning a written grapheme into the spelling the inventories are keyed by.
 *
 * Decomposition for lookup is driven by a table restricted to letters whose
 * marks the feature system understands. The final NFC or NFD pass is full
 * Unicode normalization from compiled tables (unicode_norm.h), the same in
 * every build. */

#include "merkmal.h"

#include <stdbool.h>
#include <stddef.h>

/* Lookup normalization: resolve a slash-delimited spelling, strip leading
 * stress marks, decompose, and apply the source conventions (a model written
 * "ʧ" means the segment written "tʃ"). On MK_OK *utf8_out is an owned string,
 * possibly empty; it is NULL on failure. Returns MK_ERR_INVALID_ARGUMENT for a
 * NULL argument and MK_ERR_OOM. The same holds for the two functions below. */
mk_status mki_normalize_input_grapheme(const char *utf8_in, char **utf8_out);

/* Lookup normalization with the source conventions withheld.
 *
 * The resolver tries this against the inventory first. A convention says "a
 * source writing X means the segment written Y", which is only ever true when
 * the system does not have X itself -- and the conventions are applied before
 * lookup, so without the earlier attempt a rule would silently replace a real
 * inventory row: mapping U+026B to "lˠ" would merge two segments PHOIBLE
 * distinguishes. */
mk_status mki_normalize_input_grapheme_literal(const char *utf8_in, char **utf8_out);

/* Tokenizer normalization: decompose only, then fold ASCII digits 0-5 to
 * superscript Chao digits. The source conventions are deliberately not
 * applied, because a token is reported as the caller wrote it. */
mk_status mki_segmentation_nfd(const char *utf8_in, char **utf8_out);

/* What lookup normalization did to one grapheme, for mk_system_reading.
 * `conventions` indexes the source-convention table; mki_source_convention
 * describes an entry. Applications past MKI_READ_TRACE_MAX are counted in
 * `convention_count` but not recorded. */
#define MKI_READ_TRACE_MAX 16

typedef struct mki_read_trace {
    bool slash;
    bool stress;
    bool canonical;
    bool leading_apostrophe;
    size_t conventions[MKI_READ_TRACE_MAX];
    size_t convention_count;
} mki_read_trace;

/* Lookup normalization, with (`source_conventions` true) or without the
 * source conventions, recording what it did in *trace. Statuses as
 * mki_normalize_input_grapheme. */
mk_status mki_normalize_traced(
    const char *utf8_in,
    bool source_conventions,
    char **utf8_out,
    mki_read_trace *trace
);

/* Entry `index` of the source-convention table: the written and the read
 * spelling, the kind of transformation (MK_READING_ENCODING or
 * MK_READING_ALIAS), and false when there is no such entry. */
bool mki_source_convention(
    size_t index,
    const char **written,
    const char **read,
    mk_reading_kind *kind
);

#endif
