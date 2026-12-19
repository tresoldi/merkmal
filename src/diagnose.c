/* Why a grapheme was refused. See merkmal.h for the contract.
 *
 * A status alone is enough for "can I score this?" and not for checking
 * someone's transcriptions, where the diagnosis is the point. "Unknown
 * grapheme" does not tell an author whether they mistyped one combining mark,
 * used a convention this library does not read, or wrote a sound it genuinely
 * lacks.
 *
 * What is reported is what can be established cheaply and stated without
 * guessing:
 *
 *   - the status, which already distinguishes an unknown grapheme from a
 *     malformed one and from source markup;
 *   - the longest prefix that does resolve, which is the practical repair
 *     suggestion -- `pʰ` out of `pʰ<junk>` -- and localizes the problem;
 *   - the first character beyond it, which is the thing to look at.
 *
 * Deliberately not reported: a "nearest valid grapheme" by edit distance over
 * the inventory. It would be a guess dressed as an answer, and the prefix is
 * both cheaper and more often right. */

#include "diagnose.h"

#include "abi.h"
#include "basis.h"
#include "classes.h"
#include "normalize.h"
#include "resolver.h"
#include "string_list.h"
#include "strings.h"
#include "utf8.h"

#include <stdio.h>

#include <stdlib.h>
#include <string.h>

/* The longest prefix, in bytes, that diagnosis tries. A base with a hundred
 * combining marks fits; no segment comes close. */
#define MK_DIAGNOSE_MAX_PREFIX 256

mk_status mk_system_diagnose(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_diagnosis *out
)
{
    mki_resolution entry;
    mk_status status;
    size_t len;
    size_t cut;
    size_t best = 0;

    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (system == NULL || utf8_grapheme == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    out->status = MK_OK;

    status = mki_resolve(system, utf8_grapheme, &entry);
    if (status == MK_OK) {
        mki_resolution_clear(&entry);
        out->valid_prefix_bytes = strlen(utf8_grapheme);
        out->offending_offset = out->valid_prefix_bytes;
        return MK_OK;
    }
    out->status = status;

    len = strlen(utf8_grapheme);
    /* Try every character boundary and keep the longest prefix that
     * resolves. A failing prefix does not end the walk: a longer one may still
     * resolve. Each try resolves a NUL-terminated copy, since mki_resolve reads
     * up to the terminator. Each try costs time in the prefix's length, so the
     * walk stops at MK_DIAGNOSE_MAX_PREFIX bytes, far longer than a segment,
     * and a pathological input costs no more than that. */
    cut = 0;
    while (cut < len && cut < MK_DIAGNOSE_MAX_PREFIX) {
        size_t step = mki_utf8_step(utf8_grapheme + cut);
        size_t next = cut + step;
        char *prefix;

        if (step == 0 || next > len) {
            break;
        }
        prefix = (char *)malloc(next + 1);
        if (prefix == NULL) {
            return MK_ERR_OOM;
        }
        memcpy(prefix, utf8_grapheme, next);
        prefix[next] = '\0';
        if (mki_resolve(system, prefix, &entry) == MK_OK) {
            mki_resolution_clear(&entry);
            best = next;
        }
        free(prefix);
        cut = next;
    }

    out->valid_prefix_bytes = best;
    out->offending_offset = best;
    if (best < len) {
        size_t step = mki_utf8_step(utf8_grapheme + best);

        if (step > 0 && best + step <= len && step < sizeof(out->offending)) {
            memcpy(out->offending, utf8_grapheme + best, step);
            out->offending[step] = '\0';
        }
    }
    return MK_OK;
}

/* How a grapheme was read. The trace is taken from the same normalization
 * and resolution that scoring runs, not re-derived: mki_normalize_traced is
 * the lookup normalization with a log, and the resolution reports whether the
 * source conventions were needed and which path matched. */

const char *mk_reading_kind_string(mk_reading_kind kind)
{
    switch (kind) {
    case MK_READING_ENCODING:
        return "encoding";
    case MK_READING_ALIAS:
        return "alias";
    case MK_READING_POLICY:
        return "policy";
    case MK_READING_PROJECTION:
        return "projection";
    default:
        return "unknown";
    }
}

void mk_reading_clear(mk_reading *reading)
{
    if (reading == NULL) {
        return;
    }
    mk_string_free(reading->read_as);
    mk_string_list_free(reading->steps);
    reading->read_as = NULL;
    reading->steps = NULL;
    MKI_STRUCT_CLEAR(reading);
}

typedef struct mk_step_log {
    char **items;
    size_t count;
    size_t cap;
    unsigned kinds;
} mk_step_log;

static mk_status mk_log_step(mk_step_log *log, mk_reading_kind kind, const char *text)
{
    char *line;
    size_t n;

    if (log->count == log->cap) {
        size_t cap = log->cap == 0 ? 8 : log->cap * 2;
        char **items = realloc(log->items, cap * sizeof(*items));

        if (items == NULL) {
            return MK_ERR_OOM;
        }
        log->items = items;
        log->cap = cap;
    }
    n = strlen(mk_reading_kind_string(kind)) + 2 + strlen(text) + 1;
    line = malloc(n);
    if (line == NULL) {
        return MK_ERR_OOM;
    }
    snprintf(line, n, "%s: %s", mk_reading_kind_string(kind), text);
    log->items[log->count++] = line;
    log->kinds |= (unsigned)kind;
    return MK_OK;
}

static void mk_log_free(mk_step_log *log)
{
    size_t i;

    for (i = 0; i < log->count; i++) {
        free(log->items[i]);
    }
    free(log->items);
    memset(log, 0, sizeof(*log));
}

static mk_status mk_log_trace(mk_step_log *log, const mki_read_trace *trace)
{
    mk_status status = MK_OK;
    size_t i;

    if (trace->slash) {
        status = mk_log_step(log, MK_READING_PROJECTION, "the form after the last '/' is read");
    }
    if (status == MK_OK && trace->stress) {
        status = mk_log_step(log, MK_READING_PROJECTION, "a leading stress mark is dropped");
    }
    if (status == MK_OK && trace->leading_apostrophe) {
        status = mk_log_step(
            log, MK_READING_POLICY, "an apostrophe before the letter is read as glottalization (ˀ)"
        );
    }
    if (status == MK_OK && trace->canonical) {
        status = mk_log_step(
            log, MK_READING_ENCODING, "canonical decomposition and mark order (Unicode NFD)"
        );
    }
    for (i = 0; status == MK_OK && i < trace->convention_count && i < MKI_READ_TRACE_MAX; i++) {
        const char *written = NULL;
        const char *read = NULL;
        mk_reading_kind kind = MK_READING_ENCODING;
        char text[96];

        if (!mki_source_convention(trace->conventions[i], &written, &read, &kind)) {
            continue;
        }
        if (read[0] == '\0') {
            snprintf(text, sizeof(text), "'%s' is dropped", written);
        } else {
            snprintf(text, sizeof(text), "'%s' is read as '%s'", written, read);
        }
        status = mk_log_step(log, kind, text);
    }
    return status;
}

static bool mk_basis_reads(const mki_basis *basis, const char *label)
{
    size_t i;
    size_t j;

    for (i = 0; i < basis->count; i++) {
        const mki_dimension *d = &basis->dimensions[i];

        switch (d->kind) {
        case MKI_DIM_BINARY:
            if (d->leaf != NULL &&
                (mki_streq(d->leaf->positive, label) || mki_streq(d->leaf->negative, label))) {
                return true;
            }
            if (d->scalar != NULL) {
                for (j = 0; j < d->scalar->positive_count; j++) {
                    if (mki_streq(d->scalar->positive[j], label)) {
                        return true;
                    }
                }
                for (j = 0; j < d->scalar->negative_count; j++) {
                    if (mki_streq(d->scalar->negative[j], label)) {
                        return true;
                    }
                }
            }
            break;
        case MKI_DIM_ORDINAL:
            for (j = 0; d->scale != NULL && j < d->scale->level_count; j++) {
                if (mki_streq(d->scale->levels[j], label)) {
                    return true;
                }
            }
            break;
        case MKI_DIM_GROUP:
            for (j = 0; j < d->label_count; j++) {
                if (mki_streq(d->labels[j], label)) {
                    return true;
                }
            }
            break;
        default:
            break;
        }
    }
    return false;
}

/* Whether `label` is carried by a class label it implies that the system
 * reads: a source label such as `stop` or `consonant` is not compared itself,
 * but `non-continuant` or `consonantal`, derived from it (classes.h), is, and
 * the reading carries that. */
static bool mk_carried_by_class(const mki_basis *basis, const mki_resolution *r, const char *label)
{
    static const char *const majors[] = {"consonant", "vowel"};
    size_t m;

    for (m = 0; m < sizeof(majors) / sizeof(majors[0]); m++) {
        const char *with[2];
        const char *added[MKI_MAX_CLASS_FEATURES];
        size_t n;
        size_t k;
        size_t i;

        with[0] = majors[m];
        with[1] = label;
        n = mki_class_features(with, mki_streq(label, majors[m]) ? 1 : 2, added);
        for (k = 0; k < n; k++) {
            if (!mk_basis_reads(basis, added[k])) {
                continue;
            }
            for (i = 0; i < r->feature_count; i++) {
                if (mki_streq(r->features[i], added[k])) {
                    return true;
                }
            }
        }
    }
    return false;
}

/* Labels of a single categorical segment that no dimension of the system
 * reads, directly or through a class label it implies. A cluster's whole-segment labels (`diphthong`, positions) describe
 * its parts, and a tone is on its own tier; neither is reported. */
static mk_status mk_log_projection(mk_step_log *log, const mk_system *system, const mki_resolution *r)
{
    mki_basis basis;
    mk_status status;
    size_t i;
    mki_scorer_kind scorer = mki_scorer_kind_of(system->builtin);

    if ((scorer != MKI_SCORER_LEAF && scorer != MKI_SCORER_SCALAR) ||
        mki_resolution_component_count(r) > 0 || mki_resolution_path_of(r) == MKI_RESOLVED_TONE) {
        return MK_OK;
    }
    status = mki_basis_build(system->builtin, &basis);
    if (status != MK_OK) {
        return status;
    }
    for (i = 0; status == MK_OK && i < r->feature_count; i++) {
        if (!mk_basis_reads(&basis, r->features[i]) &&
            !mk_carried_by_class(&basis, r, r->features[i])) {
            char text[96];

            snprintf(text, sizeof(text), "'%s' is not compared by this system", r->features[i]);
            status = mk_log_step(log, MK_READING_PROJECTION, text);
        }
    }
    mki_basis_clear(&basis);
    return status;
}

/* Whether `cp` is a superscript digit, the spelling of a Chao tone level. */
static bool mk_is_superscript_digit(unsigned int cp)
{
    return cp == 0x00B9 || cp == 0x00B2 || cp == 0x00B3 || cp == 0x2070 ||
        (cp >= 0x2074 && cp <= 0x2079);
}

/* Whether `cp` is a Chao tone letter or a stress mark, which are not
 * diacritics of the base. */
static bool mk_is_tone_or_stress(unsigned int cp)
{
    return (cp >= 0x02E5 && cp <= 0x02E9) || cp == 0x02C8 || cp == 0x02CC;
}

/* The tokens of `utf8` (orthographic segmentation) in `*parts`, and in `*n`
 * how many of them are letters: a prefixed mark such as the `ˀ` of `ˀw` is a
 * token of its own, but not a letter. */
static mk_status mk_letters(const char *utf8, mk_string_list **parts, size_t *n)
{
    mk_status status = mk_tokenize_ipa(utf8, parts);
    size_t i;

    *n = 0;
    if (status != MK_OK) {
        return status;
    }
    for (i = 0; i < mk_string_list_size(*parts); i++) {
        const char *part = mk_string_list_get(*parts, i);

        if (!mki_is_combining_mark(part) && !mki_is_modifier_letter_or_symbol(part)) {
            (*n)++;
        }
    }
    return MK_OK;
}

/* Steps that follow from how a reading was spelled rather than from a
 * rewrite of the spelling: Chao digits read as tone levels (alias); several
 * marks read as a set, whatever their order (policy); two letters read as one
 * complex segment (policy); and a doubled letter read as a long segment
 * (policy). Letters are counted in the form looked up and, when a source
 * convention was needed, in the form as given, taking the fewer: `tˢ` is one
 * letter though read as `ts`, and `’w` one though written with two. */
static mk_status mk_log_spelling(
    mk_step_log *log,
    const mki_resolution *r,
    const char *read_as,
    const char *written
)
{
    mki_resolution_path path = mki_resolution_path_of(r);
    bool vowel = false;
    size_t i;
    mk_string_list *parts = NULL;
    mk_status status = MK_OK;
    size_t marks = 0;
    bool digits = false;
    const char *p;
    size_t n;

    for (p = read_as; *p != '\0';) {
        size_t step = mki_utf8_step(p);
        unsigned int cp = mki_utf8_codepoint(p);

        if (mk_is_superscript_digit(cp)) {
            digits = true;
        } else if (!mk_is_tone_or_stress(cp) &&
                   (mki_is_combining_mark(p) || mki_is_modifier_letter_or_symbol(p))) {
            marks++;
        }
        p += step > 0 ? step : 1;
    }
    if (digits) {
        status = mk_log_step(log, MK_READING_ALIAS, "Chao tone digits are read as tone levels");
    }
    if (status == MK_OK && path == MKI_RESOLVED_DIACRITICS && marks >= 2) {
        status = mk_log_step(log, MK_READING_POLICY, "diacritics are read as an unordered set");
    }
    if (status != MK_OK) {
        return status;
    }
    status = mk_letters(read_as, &parts, &n);
    if (status == MK_OK && strcmp(written, read_as) != 0) {
        mk_string_list *written_parts = NULL;
        size_t written_n = 0;

        status = mk_letters(written, &written_parts, &written_n);
        mk_string_list_free(written_parts);
        if (written_n < n) {
            n = written_n;
        }
    }
    if (status != MK_OK) {
        mk_string_list_free(parts);
        return status == MK_ERR_OOM ? status : MK_OK;
    }
    /* A diphthong listed as a row is not a complex segment in this sense:
     * the categorical systems read it as a vowel cluster, with no step. */
    for (i = 0; i < r->feature_count; i++) {
        if (mki_streq(r->features[i], "vowel") || mki_streq(r->features[i], "syllabic=+")) {
            vowel = true;
        }
    }
    if (n == 2 && mk_string_list_size(parts) == 2 &&
        strcmp(mk_string_list_get(parts, 0), mk_string_list_get(parts, 1)) == 0 &&
        (path == MKI_RESOLVED_VOWEL_CLUSTER || path == MKI_RESOLVED_CONSONANT_CLUSTER)) {
        status = mk_log_step(log, MK_READING_POLICY, "a doubled letter is read as a long segment");
    } else if (n >= 2 && !vowel &&
               (path == MKI_RESOLVED_INVENTORY || path == MKI_RESOLVED_COMPLEX ||
                path == MKI_RESOLVED_AFFRICATE_RETRACTED ||
                (path == MKI_RESOLVED_DIACRITICS &&
                 (r->base_path == MKI_RESOLVED_INVENTORY || r->base_path == MKI_RESOLVED_COMPLEX ||
                  r->base_path == MKI_RESOLVED_AFFRICATE_RETRACTED)))) {
        status = mk_log_step(log, MK_READING_POLICY, "two letters are read as one complex segment");
    }
    mk_string_list_free(parts);
    return status;
}

mk_status mk_system_reading(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_reading *out
)
{
    mki_resolution resolution;
    mki_read_trace trace;
    mk_step_log log;
    char *read_as = NULL;
    mk_status status;
    mk_status resolved;

    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (system == NULL || system->builtin == NULL || utf8_grapheme == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    out->path = mki_resolution_path_name(MKI_RESOLVED_NONE);
    memset(&log, 0, sizeof(log));

    resolved = mki_resolve(system, utf8_grapheme, &resolution);
    if (resolved == MK_ERR_OOM) {
        return MK_ERR_OOM;
    }
    out->status = resolved;

    /* The normalization the resolver used last: the written form, or the form
     * with the source conventions when the written one matched nothing. A
     * refusal is traced as the resolver last tried it. */
    status = mki_normalize_traced(
        utf8_grapheme,
        resolved != MK_OK || resolution.source_conventions,
        &read_as,
        &trace
    );
    if (status == MK_OK) {
        status = mk_log_trace(&log, &trace);
    } else if (status != MK_ERR_OOM && resolved != MK_OK) {
        status = MK_OK;
    }
    if (status == MK_OK && resolved == MK_OK) {
        mki_resolution_path path = mki_resolution_path_of(&resolution);

        out->path = mki_resolution_path_name(path);
        if (path == MKI_RESOLVED_TIE_STRIPPED) {
            status = mk_log_step(&log, MK_READING_POLICY, "a tie bar is removed to match a row");
        } else if (path == MKI_RESOLVED_AFFRICATE_RETRACTED) {
            status = mk_log_step(
                &log, MK_READING_ALIAS, "the affricate is matched to its retracted row (tʃ as t̠ʃ)"
            );
        }
        if (status == MK_OK && read_as != NULL) {
            status = mk_log_spelling(
                &log, &resolution, read_as, resolution.source_conventions ? utf8_grapheme : read_as
            );
        }
        if (status == MK_OK) {
            status = mk_log_projection(&log, system, &resolution);
        }
    }
    if (resolved == MK_OK) {
        mki_resolution_clear(&resolution);
    }
    if (status == MK_OK) {
        status = mki_string_list_adopt(log.items, log.count, &out->steps);
    }
    if (status != MK_OK) {
        mk_log_free(&log);
        mk_string_free(read_as);
        MKI_STRUCT_CLEAR(out);
        return status;
    }
    out->kinds = log.kinds;
    out->read_as = read_as;
    return MK_OK;
}
