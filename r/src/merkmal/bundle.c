/* Abstract segments: feature bundles with no grapheme as identity.
 *
 * A bundle has one cell per dimension the system's scorer reads -- the same
 * dimensions as the feature vector, except that a node group is one cell here
 * and one-hot columns there. A cell says which values the segment may have:
 * "does not apply" (NA) and any subset of the dimension's values. A cell with
 * exactly one possibility is specified.
 *
 * The point distance is the system's own scorer formula over the dimensions
 * specified on both sides, with the scorer's own skip rules, so a bundle made
 * from a grapheme scores as the grapheme does. The bounds are the extremes of
 * the same ratio over every completion of the unspecified cells. The ratio is
 * a weighted mean of independent per-dimension choices, so both extremes are
 * found exactly by Dinkelbach iteration rather than by enumeration.
 * See docs/method/abstract-segments.md. */

#include "merkmal.h"

#include "abi.h"
#include "basis.h"
#include "generated/builtin_data.h"
#include "geometry.h"
#include "inventory.h"
#include "resolver.h"
#include "segment.h"
#include "string_list.h"
#include "strings.h"
#include "system.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* MK_BUNDLE_MAX_ITERATIONS caps the Dinkelbach loop in mk_extreme. */
#define MK_BUNDLE_MAX_ITERATIONS 200

/* Binary values, as bits of a cell's mask. NEUTRAL is the third value the
 * P-base tables write as n, o or x, which the valued scorer reads as 0. */
#define MK_BIN_PLUS 1u
#define MK_BIN_MINUS 2u
#define MK_BIN_NEUTRAL 4u

typedef mki_dimension mk_column;

/* `na`: "does not apply" is possible. `mask`: the applicable values that are
 * possible (binary bits, ordinal levels, or for a group the labels of one
 * exact label set). `any`: a group may be any non-empty label set. `oneof`: a
 * group's mask lists alternative single labels rather than one set. */
typedef struct mk_cell {
    unsigned char na;
    unsigned char any;
    unsigned char oneof;
    uint64_t mask;
} mk_cell;

struct mk_bundle {
    const mk_system *system;
    mki_scorer_kind scorer;
    mk_column *columns;
    size_t column_count;
    mk_cell *cells;
};

/* Cells from features */

static mk_cell mk_cell_na(void)
{
    mk_cell c;
    memset(&c, 0, sizeof(c));
    c.na = 1;
    return c;
}

static mk_cell mk_cell_mask(uint64_t mask)
{
    mk_cell c;
    memset(&c, 0, sizeof(c));
    c.mask = mask;
    return c;
}

static mk_cell mk_cell_from_view(const mk_bundle *b, const mk_column *col, mk_feature_view view)
{
    size_t i;

    if (col->kind == MKI_DIM_ORDINAL) {
        /* A segment that names no level of a scale with a default (a vowel
         * not marked for length) has `0` there: unmarked, read as the
         * default against a marked value and not compared with another
         * unmarked one, as the scorer does (geometry.c,
         * mk_accumulate_ordinal_scales). */
        int level = mki_ordinal_level(view, col->scale);

        if (level == MKI_ORDINAL_UNDEFINED || !mki_ordinal_marked(view, col->scale)) {
            return mk_cell_na();
        }
        return mk_cell_mask((uint64_t)1 << level);
    }
    if (col->kind == MKI_DIM_GROUP) {
        uint64_t mask = 0;
        for (i = 0; i < col->label_count; i++) {
            if (mki_view_has(view, col->labels[i])) {
                mask |= (uint64_t)1 << i;
            }
        }
        return mask == 0 ? mk_cell_na() : mk_cell_mask(mask);
    }
    if (b->scorer == MKI_SCORER_VALUED) {
        char state = mki_view_valued_state(view, col->name);
        mk_cell c;
        if (state == '+') {
            return mk_cell_mask(MK_BIN_PLUS);
        }
        if (state == '-') {
            return mk_cell_mask(MK_BIN_MINUS);
        }
        if (state == 'n' || state == 'o' || state == 'x') {
            return mk_cell_mask(MK_BIN_NEUTRAL);
        }
        if (state == '?') {
            c = mk_cell_mask(MK_BIN_PLUS | MK_BIN_MINUS);
            return c;
        }
        return mk_cell_na();
    }
    if (b->scorer == MKI_SCORER_SCALAR) {
        const mki_scalar_dimension *d = col->scalar;
        if (mki_view_has_any(view, d->positive, d->positive_count)) {
            return mk_cell_mask(MK_BIN_PLUS);
        }
        if (mki_view_has_any(view, d->negative, d->negative_count)) {
            return mk_cell_mask(MK_BIN_MINUS);
        }
        return mk_cell_na();
    }
    if (mki_view_has(view, col->leaf->positive)) {
        return mk_cell_mask(MK_BIN_PLUS);
    }
    if (mki_view_has(view, col->leaf->negative)) {
        return mk_cell_mask(MK_BIN_MINUS);
    }
    return mk_cell_na();
}

/* Lifecycle */

static mk_status mk_bundle_alloc(const mk_system *system, mk_bundle **out)
{
    mk_bundle *b;
    mk_status status;

    if (system == NULL || system->builtin == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    b = (mk_bundle *)calloc(1, sizeof(*b));
    if (b == NULL) {
        return MK_ERR_OOM;
    }
    b->system = system;
    {
        mki_basis basis;

        status = mki_basis_build(system->builtin, &basis);
        if (status == MK_OK) {
            b->scorer = basis.scorer;
            b->columns = basis.dimensions;
            b->column_count = basis.count;
        }
    }
    if (status == MK_OK) {
        b->cells = (mk_cell *)calloc(b->column_count + 1, sizeof(*b->cells));
        if (b->cells == NULL) {
            status = MK_ERR_OOM;
        }
    }
    if (status != MK_OK) {
        mk_bundle_free(b);
        return status;
    }
    *out = b;
    return MK_OK;
}

/* A privative column of a categorical system: a label with no opposite pole
 * (`spread_glottis`, `nasal`), present (`+`) or absent (`0`). No segment has
 * `-` there, and the scorer, which divides such a difference by 1, would
 * score `+` against `-` as 2, so `-` is not a value of the column. */
static bool mk_column_privative(const mk_bundle *b, const mk_column *col)
{
    if (col->kind != MKI_DIM_BINARY) {
        return false;
    }
    if (b->scorer == MKI_SCORER_SCALAR) {
        return col->scalar->negative_count == 0;
    }
    if (b->scorer == MKI_SCORER_LEAF) {
        return col->leaf->negative[0] == '\0';
    }
    return false;
}

static uint64_t mk_full_mask(const mk_bundle *b, const mk_column *col)
{
    if (col->kind == MKI_DIM_ORDINAL) {
        return ((uint64_t)1 << col->scale->level_count) - 1;
    }
    if (col->kind == MKI_DIM_GROUP) {
        return 0;
    }
    if (mk_column_privative(b, col)) {
        return MK_BIN_PLUS;
    }
    return MK_BIN_PLUS | MK_BIN_MINUS;
}

/* `?` and `*`. On a privative column, absent is the only way not to be `+`,
 * so both are {+, 0}. */
static mk_cell mk_cell_unknown(const mk_bundle *b, const mk_column *col, int na_possible)
{
    mk_cell c = mk_cell_mask(mk_full_mask(b, col));
    if (col->kind == MKI_DIM_GROUP) {
        c.any = 1;
    }
    c.na = (unsigned char)(na_possible != 0 || mk_column_privative(b, col));
    return c;
}

mk_status mk_bundle_new(const mk_system *system, mk_bundle **out)
{
    mk_status status = mk_bundle_alloc(system, out);
    size_t i;

    if (status != MK_OK) {
        return status;
    }
    for (i = 0; i < (*out)->column_count; i++) {
        (*out)->cells[i] = mk_cell_unknown(*out, &(*out)->columns[i], 1);
    }
    return MK_OK;
}

static void mk_fill_from_view(mk_bundle *b, mk_feature_view view)
{
    size_t i;
    for (i = 0; i < b->column_count; i++) {
        b->cells[i] = mk_cell_from_view(b, &b->columns[i], view);
    }
}

/* CLTS's placeholder consonants (Ø, Ø̥, Ø̬, Øʷ, Øʲ, Øˠ) say what a source
 * does not give: the place, the manner or the voicing. Their feature sets hold
 * only what is known, so the columns those labels cover would read as "does
 * not apply", a claim no source makes. They are opened instead (`*`, any value
 * or none), so that a placeholder compares as an abstract segment, bounded
 * over every consonant it could be. A NULL `column` opens every column at or
 * below `node`. */
static const struct {
    const char *label;
    const char *node;
    const char *column;
} mk_unspecified[] = {
    {"unspecified-place", "Place", NULL},
    {"unspecified-manner", "Manner", NULL},
    {"unspecified-voice", "Laryngeal", "voice"},
};

bool mki_view_is_underspecified(mk_feature_view view)
{
    size_t k;

    for (k = 0; k < sizeof(mk_unspecified) / sizeof(mk_unspecified[0]); k++) {
        if (mki_view_has(view, mk_unspecified[k].label)) {
            return true;
        }
    }
    return false;
}

bool mki_view_leaves_open(mk_feature_view view, const char *node, const char *column)
{
    size_t k;

    for (k = 0; k < sizeof(mk_unspecified) / sizeof(mk_unspecified[0]); k++) {
        if (!mki_view_has(view, mk_unspecified[k].label) || !mki_node_within(node, mk_unspecified[k].node)) {
            continue;
        }
        if (mk_unspecified[k].column == NULL || mki_streq(column, mk_unspecified[k].column)) {
            return true;
        }
    }
    return false;
}

static void mk_open_unspecified(mk_bundle *b, mk_feature_view view)
{
    size_t i;

    if (!mki_view_is_underspecified(view)) {
        return;
    }
    for (i = 0; i < b->column_count; i++) {
        if (mki_view_leaves_open(view, b->columns[i].node, b->columns[i].name)) {
            b->cells[i] = mk_cell_unknown(b, &b->columns[i], 1);
        }
    }
}

/* A bundle for one resolved segment, with a placeholder's columns opened. */
static mk_status mk_bundle_from_view(const mk_system *system, mk_feature_view view, mk_bundle **out)
{
    mk_status status = mk_bundle_alloc(system, out);

    if (status != MK_OK) {
        return status;
    }
    mk_fill_from_view(*out, view);
    mk_open_unspecified(*out, view);
    return MK_OK;
}

static mk_status mk_bundle_compare_weights(
    const mk_bundle *a,
    const mk_bundle *b,
    const char *node_weights,
    mk_bundle_comparison *out
);

mk_status mki_bundle_score_views(
    const mk_system *system,
    mk_feature_view a,
    mk_feature_view b,
    const char *node_weights,
    double *out,
    double *coverage,
    mk_comparability *why
)
{
    mk_bundle *ba = NULL;
    mk_bundle *bb = NULL;
    mk_bundle_comparison cmp;
    mk_status status = mk_bundle_from_view(system, a, &ba);

    mk_bundle_comparison_init(&cmp);
    if (status == MK_OK) {
        status = mk_bundle_from_view(system, b, &bb);
    }
    if (status == MK_OK) {
        status = mk_bundle_compare_weights(ba, bb, node_weights, &cmp);
    }
    if (status == MK_OK) {
        *out = cmp.distance;
        if (coverage != NULL) {
            *coverage = cmp.coverage;
        }
        if (why != NULL) {
            *why = cmp.comparability;
        }
    }
    mk_bundle_free(ba);
    mk_bundle_free(bb);
    return status;
}

mk_status mk_bundle_from_grapheme(const mk_system *system, const char *utf8_grapheme, mk_bundle **out)
{
    mki_resolution resolved;
    mk_status status;

    if (utf8_grapheme == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    status = mk_bundle_alloc(system, out);
    if (status != MK_OK) {
        return status;
    }
    status = mki_resolve(system, utf8_grapheme, &resolved);
    if (status != MK_OK) {
        mk_bundle_free(*out);
        *out = NULL;
        return status;
    }
    /* A synthesized cluster has no single feature set, and a tone sits on a
     * tier with no segmental dimensions; neither is a bundle. */
    if (mki_resolution_component_count(&resolved) > 0 || mki_view_is_tone(mki_view_of(&resolved))) {
        mki_resolution_clear(&resolved);
        mk_bundle_free(*out);
        *out = NULL;
        return MK_ERR_UNSUPPORTED_MODEL;
    }
    mk_fill_from_view(*out, mki_view_of(&resolved));
    mk_open_unspecified(*out, mki_view_of(&resolved));
    mki_resolution_clear(&resolved);
    return MK_OK;
}

void mk_bundle_free(mk_bundle *bundle)
{
    if (bundle == NULL) {
        return;
    }
    free(bundle->columns);
    free(bundle->cells);
    free(bundle);
}

mk_status mk_bundle_copy(const mk_bundle *bundle, mk_bundle **out)
{
    mk_status status;

    if (bundle == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mk_bundle_alloc(bundle->system, out);
    if (status != MK_OK) {
        return status;
    }
    memcpy((*out)->cells, bundle->cells, bundle->column_count * sizeof(*bundle->cells));
    return MK_OK;
}

mk_status mk_bundle_column_count(const mk_bundle *bundle, size_t *out)
{
    if (bundle == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = bundle->column_count;
    return MK_OK;
}

mk_status mk_bundle_column_name(const mk_bundle *bundle, size_t index, const char **out)
{
    if (bundle == NULL || out == NULL || index >= bundle->column_count) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = bundle->columns[index].name;
    return MK_OK;
}

static const char *mk_binary_value_name(unsigned bit)
{
    return bit == MK_BIN_PLUS ? "+" : (bit == MK_BIN_MINUS ? "-" : "n");
}

mk_status mk_bundle_column_values(const mk_bundle *bundle, const char *column, mk_string_list **out)
{
    const char *names[MKI_BASIS_MAX_GROUP_LABELS + 4];
    const mk_column *col = NULL;
    size_t n = 0;
    size_t i;

    if (bundle == NULL || column == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    for (i = 0; i < bundle->column_count; i++) {
        if (mki_streq(bundle->columns[i].name, column)) {
            col = &bundle->columns[i];
        }
    }
    if (col == NULL) {
        return MK_ERR_UNKNOWN_FEATURE;
    }
    if (col->kind == MKI_DIM_ORDINAL) {
        for (i = 0; i < col->scale->level_count; i++) {
            names[n++] = col->scale->levels[i];
        }
    } else if (col->kind == MKI_DIM_GROUP) {
        for (i = 0; i < col->label_count; i++) {
            names[n++] = col->labels[i];
        }
    } else {
        names[n++] = "+";
        if (!mk_column_privative(bundle, col)) {
            names[n++] = "-";
        }
        if (bundle->scorer == MKI_SCORER_VALUED) {
            names[n++] = "n";
        }
    }
    return mk_string_list_new(names, n, out);
}

/* Text form */

static int mk_popcount(uint64_t x)
{
    int n = 0;
    while (x) {
        x &= x - 1;
        n++;
    }
    return n;
}

static bool mk_cell_specified(const mk_column *col, const mk_cell *c)
{
    if (c->na) {
        return !c->any && c->mask == 0;
    }
    if (col->kind == MKI_DIM_GROUP) {
        return !c->any && c->mask != 0 && (!c->oneof || mk_popcount(c->mask) == 1);
    }
    return mk_popcount(c->mask) == 1;
}

static int mk_label_index(const char *const *labels, size_t count, const char *text, size_t len)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (strlen(labels[i]) == len && strncmp(labels[i], text, len) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* Parses one cell. Grammar, by column kind:
 *   any column:  0 (does not apply)   ? (unknown, applies)   * (unknown, may not apply)
 *   binary:      + - n, alternatives joined by | (a privative column: + only,
 *                and ? and * are both +|0)
 *   ordinal:     a level, a range lo..hi, alternatives joined by |
 *   group:       a label, alternatives l1|l2 (one of them), or one exact set l1&l2
 * and "|0" adds "may not apply" to anything. */
static mk_status mk_parse_cell(const mk_bundle *b, const mk_column *col, const char *text, mk_cell *out)
{
    mk_cell c;
    const char *p = text;
    int saw_set = 0;
    int saw_alternative = 0;

    memset(&c, 0, sizeof(c));
    if (mki_streq(text, "*")) {
        *out = mk_cell_unknown(b, col, 1);
        return MK_OK;
    }
    if (mki_streq(text, "?")) {
        *out = mk_cell_unknown(b, col, 0);
        return MK_OK;
    }
    while (*p != '\0') {
        const char *end = p;
        size_t len;
        int alt_count = 0;

        while (*end != '\0' && *end != '|') {
            end++;
        }
        len = (size_t)(end - p);
        if (len == 0) {
            return MK_ERR_PARSE;
        }
        alt_count++;
        if (len == 1 && *p == '0') {
            c.na = 1;
        } else if (len == 1 && *p == '?') {
            mk_cell u = mk_cell_unknown(b, col, 0);
            c.mask |= u.mask;
            c.any |= u.any;
            c.na |= u.na;
        } else if (col->kind == MKI_DIM_BINARY) {
            if (len == 1 && *p == '+') {
                c.mask |= MK_BIN_PLUS;
            } else if (len == 1 && *p == '-' && !mk_column_privative(b, col)) {
                c.mask |= MK_BIN_MINUS;
            } else if (len == 1 && *p == 'n' && b->scorer == MKI_SCORER_VALUED) {
                c.mask |= MK_BIN_NEUTRAL;
            } else {
                return MK_ERR_PARSE;
            }
        } else if (col->kind == MKI_DIM_ORDINAL) {
            const char *dots = NULL;
            const char *q;
            for (q = p; q + 1 < end; q++) {
                if (q[0] == '.' && q[1] == '.') {
                    dots = q;
                    break;
                }
            }
            if (dots != NULL) {
                int lo = mk_label_index(col->scale->levels, col->scale->level_count, p, (size_t)(dots - p));
                int hi = mk_label_index(col->scale->levels, col->scale->level_count, dots + 2, (size_t)(end - dots - 2));
                int k;
                if (lo < 0 || hi < 0 || lo > hi) {
                    return MK_ERR_PARSE;
                }
                for (k = lo; k <= hi; k++) {
                    c.mask |= (uint64_t)1 << k;
                }
            } else {
                int k = mk_label_index(col->scale->levels, col->scale->level_count, p, len);
                if (k < 0) {
                    return MK_ERR_PARSE;
                }
                c.mask |= (uint64_t)1 << k;
            }
        } else {
            const char *amp = memchr(p, '&', len);
            if (amp != NULL) {
                /* One exact set: only on its own, besides an optional |0. */
                const char *q = p;
                uint64_t set = 0;
                if (saw_set || saw_alternative || c.any) {
                    return MK_ERR_PARSE;
                }
                while (q < end) {
                    const char *r = memchr(q, '&', (size_t)(end - q));
                    size_t l = (size_t)((r != NULL ? r : end) - q);
                    int k = mk_label_index(col->labels, col->label_count, q, l);
                    if (k < 0) {
                        return MK_ERR_PARSE;
                    }
                    set |= (uint64_t)1 << k;
                    q = r != NULL ? r + 1 : end;
                }
                c.mask = set;
                saw_set = 1;
            } else {
                int k = mk_label_index(col->labels, col->label_count, p, len);
                if (k < 0 || saw_set) {
                    return MK_ERR_PARSE;
                }
                c.mask |= (uint64_t)1 << k;
                saw_alternative++;
            }
        }
        (void)alt_count;
        p = *end == '|' ? end + 1 : end;
        if (*end == '|' && *p == '\0') {
            return MK_ERR_PARSE;
        }
    }
    if (col->kind == MKI_DIM_GROUP) {
        if (c.any) {
            c.mask = 0;
            c.oneof = 0;
        } else {
            c.oneof = (unsigned char)(saw_alternative > 1);
        }
    }
    if (!c.na && !c.any && c.mask == 0) {
        return MK_ERR_PARSE;
    }
    *out = c;
    return MK_OK;
}

static int mk_column_index(const mk_bundle *b, const char *name, size_t len)
{
    size_t i;
    for (i = 0; i < b->column_count; i++) {
        if (strlen(b->columns[i].name) == len && strncmp(b->columns[i].name, name, len) == 0) {
            return (int)i;
        }
    }
    return -1;
}

mk_status mk_bundle_set(mk_bundle *bundle, const char *column, const char *state)
{
    int index;
    mk_cell cell;
    mk_status status;

    if (bundle == NULL || column == NULL || state == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    index = mk_column_index(bundle, column, strlen(column));
    if (index < 0) {
        return MK_ERR_UNKNOWN_FEATURE;
    }
    status = mk_parse_cell(bundle, &bundle->columns[index], state, &cell);
    if (status != MK_OK) {
        return status;
    }
    bundle->cells[index] = cell;
    return MK_OK;
}

typedef struct mk_text {
    char *data;
    size_t length;
    size_t capacity;
} mk_text;

static bool mk_text_add(mk_text *t, const char *s)
{
    return mki_append_text(&t->data, &t->length, &t->capacity, s) == MK_OK;
}

static bool mk_cell_text(const mk_bundle *b, const mk_column *col, const mk_cell *c, mk_text *t)
{
    int first = 1;
    size_t i;

    if (c->na && (c->any || c->mask == mk_full_mask(b, col)) && (col->kind != MKI_DIM_GROUP || c->any)) {
        return mk_text_add(t, "*");
    }
    if (c->na && !c->any && c->mask == 0) {
        return mk_text_add(t, "0");
    }
    if (col->kind == MKI_DIM_GROUP && c->any) {
        if (!mk_text_add(t, "?")) {
            return false;
        }
    } else if (col->kind != MKI_DIM_GROUP && c->mask == mk_full_mask(b, col) && !mk_column_privative(b, col)) {
        if (!mk_text_add(t, "?")) {
            return false;
        }
    } else if (col->kind == MKI_DIM_BINARY) {
        unsigned bits[3] = {MK_BIN_PLUS, MK_BIN_MINUS, MK_BIN_NEUTRAL};
        for (i = 0; i < 3; i++) {
            if (c->mask & bits[i]) {
                if ((!first && !mk_text_add(t, "|")) || !mk_text_add(t, mk_binary_value_name(bits[i]))) {
                    return false;
                }
                first = 0;
            }
        }
    } else if (col->kind == MKI_DIM_ORDINAL) {
        size_t lo = 0;
        while (lo < col->scale->level_count) {
            size_t hi;
            if (!(c->mask & ((uint64_t)1 << lo))) {
                lo++;
                continue;
            }
            hi = lo;
            while (hi + 1 < col->scale->level_count && (c->mask & ((uint64_t)1 << (hi + 1)))) {
                hi++;
            }
            if (!first && !mk_text_add(t, "|")) {
                return false;
            }
            if (!mk_text_add(t, col->scale->levels[lo])) {
                return false;
            }
            if (hi > lo && (!mk_text_add(t, "..") || !mk_text_add(t, col->scale->levels[hi]))) {
                return false;
            }
            first = 0;
            lo = hi + 1;
        }
    } else {
        const char *sep = c->oneof ? "|" : "&";
        for (i = 0; i < col->label_count; i++) {
            if (c->mask & ((uint64_t)1 << i)) {
                if ((!first && !mk_text_add(t, sep)) || !mk_text_add(t, col->labels[i])) {
                    return false;
                }
                first = 0;
            }
        }
    }
    if (c->na && !mk_text_add(t, "|0")) {
        return false;
    }
    return true;
}

mk_status mk_bundle_get(const mk_bundle *bundle, const char *column, char **state_out)
{
    mk_text t = {NULL, 0, 0};
    int index;

    if (bundle == NULL || column == NULL || state_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *state_out = NULL;
    index = mk_column_index(bundle, column, strlen(column));
    if (index < 0) {
        return MK_ERR_UNKNOWN_FEATURE;
    }
    if (!mk_cell_text(bundle, &bundle->columns[index], &bundle->cells[index], &t)) {
        free(t.data);
        return MK_ERR_OOM;
    }
    *state_out = t.data;
    return MK_OK;
}

/* Natural-class atoms (src/natural.c). A cell names one atom per value it
 * holds when it is specified: one binary pole (the P-base third value is not
 * a class), one ordinal level, or each label of an exact group set. A cell
 * that does not apply, is unknown, or lists alternatives names none. */
bool mki_bundle_atoms(const mk_bundle *bundle, size_t column, uint64_t *mask_out)
{
    const mk_cell *c;
    uint64_t m;

    *mask_out = 0;
    if (bundle == NULL || column >= bundle->column_count) {
        return false;
    }
    c = &bundle->cells[column];
    if (c->na || c->any) {
        return false;
    }
    m = c->mask;
    if (bundle->columns[column].kind == MKI_DIM_BINARY) {
        m &= (uint64_t)(MK_BIN_PLUS | MK_BIN_MINUS);
        if (m == (uint64_t)(MK_BIN_PLUS | MK_BIN_MINUS)) {
            return false;
        }
    } else if (bundle->columns[column].kind == MKI_DIM_ORDINAL || c->oneof) {
        if ((m & (m - 1)) != 0) {
            return false;
        }
    }
    *mask_out = m;
    return m != 0;
}

size_t mki_bundle_column_levels(const mk_bundle *bundle, size_t column)
{
    if (bundle == NULL || column >= bundle->column_count ||
        bundle->columns[column].kind != MKI_DIM_ORDINAL) {
        return 0;
    }
    return bundle->columns[column].scale->level_count;
}

mk_status mki_bundle_atom_text(const mk_bundle *bundle, size_t column, uint64_t mask, char **out)
{
    mk_text t = {NULL, 0, 0};
    mk_cell c;

    *out = NULL;
    if (bundle == NULL || column >= bundle->column_count || mask == 0) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    c = mk_cell_mask(mask);
    if (!mk_text_add(&t, bundle->columns[column].name) || !mk_text_add(&t, "=") || !mk_cell_text(bundle, &bundle->columns[column], &c, &t)) {
        free(t.data);
        return MK_ERR_OOM;
    }
    *out = t.data;
    return MK_OK;
}

mk_status mk_bundle_to_text(const mk_bundle *bundle, char **out)
{
    mk_text t = {NULL, 0, 0};
    size_t i;

    if (bundle == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (!mk_text_add(&t, "")) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < bundle->column_count; i++) {
        if ((i > 0 && !mk_text_add(&t, ";")) ||
            !mk_text_add(&t, bundle->columns[i].name) ||
            !mk_text_add(&t, "=") ||
            !mk_cell_text(bundle, &bundle->columns[i], &bundle->cells[i], &t)) {
            free(t.data);
            return MK_ERR_OOM;
        }
    }
    *out = t.data;
    return MK_OK;
}

/* ASCII blanks around a column name or a cell, which bundle text tolerates
 * (`" vocoid = - "`). Not isspace: under a locale that would also take bytes
 * of UTF-8 sequences. */
static bool mk_is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Narrows [*start, *end) past blanks at both ends. */
static void mk_trim(const char **start, const char **end)
{
    while (*start < *end && mk_is_blank(**start)) {
        (*start)++;
    }
    while (*end > *start && mk_is_blank((*end)[-1])) {
        (*end)--;
    }
}

/* Keeps the first problem found, as a message for a person naming what in
 * the text failed. Names and cells are cut at 120 bytes; truncation only
 * shortens the message. */
#define MK_DIAGNOSTIC_TOKEN(len) ((int)((len) > 120 ? 120 : (len)))

static void mk_bundle_diagnostic(char **out, const char *message)
{
    if (out != NULL && *out == NULL) {
        *out = mki_strdup_internal(message);
    }
}

/* Parses `column=cell;...` into `b`, over whatever cells it already has: a
 * column the text leaves out keeps its cell. On failure `b` is partly
 * written; callers free it. Blanks around names, cells and separators are
 * ignored, and so is an empty item (`a=+;;b=-`, a trailing `;`). A column
 * given twice is an error rather than the last value winning, since the two
 * values cannot both hold. */
static mk_status mk_bundle_parse_into(mk_bundle *b, const char *text, char **diagnostic)
{
    const char *p = text;
    mk_status status = MK_OK;
    unsigned char *seen = (unsigned char *)calloc(b->column_count + 1, 1);

    if (seen == NULL) {
        return MK_ERR_OOM;
    }
    while (*p != '\0') {
        const char *end = strchr(p, ';');
        const char *name;
        const char *name_end;
        const char *cell;
        const char *cell_end;
        const char *eq;
        char message[512];
        int index;
        char *state;

        if (end == NULL) {
            end = p + strlen(p);
        }
        name = p;
        cell_end = end;
        p = *end == ';' ? end + 1 : end;
        mk_trim(&name, &cell_end);
        if (name == cell_end) {
            continue;
        }
        eq = memchr(name, '=', (size_t)(cell_end - name));
        name_end = eq != NULL ? eq : cell_end;
        cell = eq != NULL ? eq + 1 : cell_end;
        mk_trim(&name, &name_end);
        mk_trim(&cell, &cell_end);
        if (eq == NULL || name == name_end) {
            snprintf(
                message, sizeof(message), "'%.*s' is not column=cell",
                MK_DIAGNOSTIC_TOKEN(cell_end - name), name
            );
            mk_bundle_diagnostic(diagnostic, message);
            status = MK_ERR_PARSE;
            break;
        }
        index = mk_column_index(b, name, (size_t)(name_end - name));
        if (index < 0) {
            snprintf(
                message, sizeof(message), "unknown column '%.*s'", MK_DIAGNOSTIC_TOKEN(name_end - name), name
            );
            mk_bundle_diagnostic(diagnostic, message);
            status = MK_ERR_UNKNOWN_FEATURE;
            break;
        }
        if (seen[index]) {
            snprintf(
                message, sizeof(message), "column '%.*s' given twice", MK_DIAGNOSTIC_TOKEN(name_end - name), name
            );
            mk_bundle_diagnostic(diagnostic, message);
            status = MK_ERR_PARSE;
            break;
        }
        seen[index] = 1;
        state = (char *)malloc((size_t)(cell_end - cell) + 1);
        if (state == NULL) {
            status = MK_ERR_OOM;
            break;
        }
        memcpy(state, cell, (size_t)(cell_end - cell));
        state[cell_end - cell] = '\0';
        status = mk_parse_cell(b, &b->columns[index], state, &b->cells[index]);
        if (status == MK_ERR_PARSE) {
            const char *hint = NULL;
            const char *q;

            /* `-` among the alternatives of a privative column: the parse
             * error a reader is most likely to hit, and the least obvious. */
            if (mk_column_privative(b, &b->columns[index])) {
                for (q = state; *q != '\0'; q++) {
                    if (*q == '-' && (q == state || q[-1] == '|') && (q[1] == '\0' || q[1] == '|')) {
                        hint = " is privative: its segments have it (+) or lack it (0), "
                               "and '-' is not one of its values";
                        break;
                    }
                }
            }
            snprintf(
                message, sizeof(message), "cell %.*s='%.120s' does not parse%s%.*s%s",
                MK_DIAGNOSTIC_TOKEN(name_end - name), name, state, hint != NULL ? "; " : "",
                hint != NULL ? MK_DIAGNOSTIC_TOKEN(name_end - name) : 0, name, hint != NULL ? hint : ""
            );
            mk_bundle_diagnostic(diagnostic, message);
        }
        free(state);
        if (status != MK_OK) {
            break;
        }
    }
    free(seen);
    return status;
}

mk_status mk_bundle_from_text(
    const mk_system *system,
    const char *text,
    mk_bundle **out,
    char **diagnostic_out
)
{
    mk_status status;
    mk_bundle *b = NULL;

    if (diagnostic_out != NULL) {
        *diagnostic_out = NULL;
    }
    if (text == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    status = mk_bundle_new(system, &b);
    if (status == MK_OK) {
        status = mk_bundle_parse_into(b, text, diagnostic_out);
    }
    if (status != MK_OK) {
        mk_bundle_free(b);
        return status;
    }
    *out = b;
    return MK_OK;
}

/* Scoring */

/* One possible outcome of a dimension: its weight in the mean (0 when the
 * scorer skips it) and its difference. */
typedef struct mk_option {
    double weight;
    double diff;
    int counted;
} mk_option;

/* Per dimension. Options are deduplicated, so an ordinal scale has at most
 * one per step count plus one uncounted, and binary and group columns a
 * handful; mk_options stops adding at this bound rather than overrun it. */
#define MK_MAX_OPTIONS 128

static double mk_binary_number(unsigned bit)
{
    return bit == MK_BIN_PLUS ? 1.0 : (bit == MK_BIN_MINUS ? -1.0 : 0.0);
}

/* The scorer's contribution for one value on each side. `va`/`vb` are a binary
 * bit or an ordinal level, or -1 for "does not apply". */
static mk_option mk_contribution(
    const mk_bundle *b,
    const mk_column *col,
    const mki_node_weight_preset *preset,
    int va,
    int vb
)
{
    mk_option o = {0.0, 0.0, 0};
    double w = mki_dimension_weight(preset, col->node, col->base_weight);

    if (col->kind == MKI_DIM_ORDINAL) {
        int steps;
        int fallback = col->scale->default_level;

        /* `0` on a scale with a default is the default, unless both sides
         * are unmarked. */
        if (fallback != MKI_ORDINAL_UNDEFINED && (va < 0) != (vb < 0)) {
            va = va < 0 ? fallback : va;
            vb = vb < 0 ? fallback : vb;
        }
        if (va < 0 || vb < 0 || col->scale->level_count < 2) {
            return o;
        }
        steps = va > vb ? va - vb : vb - va;
        o.counted = 1;
        o.weight = w;
        o.diff = (double)steps / (double)(col->scale->level_count - 1);
        return o;
    }
    if (b->scorer == MKI_SCORER_VALUED) {
        double a;
        double v;
        if (va < 0 || vb < 0) {
            return o;
        }
        a = mk_binary_number((unsigned)va);
        v = mk_binary_number((unsigned)vb);
        if (a == 0.0 && v == 0.0) {
            return o;
        }
        o.counted = 1;
        o.weight = w;
        o.diff = fabs(a - v) / 2.0;
        return o;
    }
    {
        /* Categorical: "does not apply" is the absence of both labels, which
         * the scorer compares as 0 unless both sides are absent. */
        double a = va < 0 ? 0.0 : mk_binary_number((unsigned)va);
        double v = vb < 0 ? 0.0 : mk_binary_number((unsigned)vb);
        if (va < 0 && vb < 0) {
            return o;
        }
        o.counted = 1;
        o.weight = w;
        o.diff = fabs(a - v) / col->divisor;
        return o;
    }
}

static bool mk_group_equal_possible(const mk_cell *a, const mk_cell *b)
{
    if (a->any || b->any) {
        return true;
    }
    if (!a->oneof && !b->oneof) {
        return a->mask == b->mask;
    }
    if (a->oneof && b->oneof) {
        return (a->mask & b->mask) != 0;
    }
    if (a->oneof) {
        return mk_popcount(b->mask) == 1 && (a->mask & b->mask) != 0;
    }
    return mk_popcount(a->mask) == 1 && (a->mask & b->mask) != 0;
}

static bool mk_group_single(const mk_cell *c)
{
    return !c->any && (!c->oneof || mk_popcount(c->mask) == 1);
}

static bool mk_group_differ_possible(const mk_cell *a, const mk_cell *b)
{
    if (mk_group_single(a) && mk_group_single(b)) {
        return a->mask != b->mask;
    }
    return true;
}

static bool mk_group_applies(const mk_cell *c)
{
    return c->any || c->mask != 0;
}

/* Every outcome the dimension can have over the completions of both cells. */
static size_t mk_options(
    const mk_bundle *b,
    const mk_column *col,
    const mk_cell *ca,
    const mk_cell *cb,
    const mki_node_weight_preset *preset,
    mk_option *out
)
{
    size_t n = 0;

    if (col->kind == MKI_DIM_GROUP) {
        double w = mki_dimension_weight(preset, col->node, col->base_weight);
        int a_app = mk_group_applies(ca);
        int b_app = mk_group_applies(cb);
        if (ca->na && cb->na) {
            out[n].counted = 0;
            out[n].weight = 0.0;
            out[n++].diff = 0.0;
        }
        if ((ca->na && b_app) || (a_app && cb->na)) {
            out[n].counted = 1;
            out[n].weight = w;
            out[n++].diff = 1.0;
        }
        if (a_app && b_app) {
            if (mk_group_equal_possible(ca, cb)) {
                out[n].counted = 1;
                out[n].weight = w;
                out[n++].diff = 0.0;
            }
            if (mk_group_differ_possible(ca, cb)) {
                out[n].counted = 1;
                out[n].weight = w;
                out[n++].diff = 1.0;
            }
        }
        return n;
    }
    {
        /* "Does not apply" plus at most 63 ordinal levels or three binary
         * values. */
        int values_a[66];
        int values_b[66];
        size_t na = 0;
        size_t nb = 0;
        size_t i;
        size_t j;
        size_t limit = col->kind == MKI_DIM_ORDINAL ? col->scale->level_count : 3;


        if (ca->na) {
            values_a[na++] = -1;
        }
        if (cb->na) {
            values_b[nb++] = -1;
        }
        for (i = 0; i < limit; i++) {
            int v = col->kind == MKI_DIM_ORDINAL ? (int)i : (int)(1u << i);
            uint64_t bit = col->kind == MKI_DIM_ORDINAL ? ((uint64_t)1 << i) : (uint64_t)(1u << i);
            if (ca->mask & bit) {
                values_a[na++] = v;
            }
            if (cb->mask & bit) {
                values_b[nb++] = v;
            }
        }
        for (i = 0; i < na; i++) {
            for (j = 0; j < nb && n < MK_MAX_OPTIONS; j++) {
                mk_option o = mk_contribution(b, col, preset, values_a[i], values_b[j]);
                size_t k;
                int seen = 0;
                for (k = 0; k < n; k++) {
                    if (out[k].weight == o.weight && out[k].diff == o.diff && out[k].counted == o.counted) {
                        seen = 1;
                        break;
                    }
                }
                if (!seen) {
                    out[n++] = o;
                }
            }
        }
        return n;
    }
}

/* One step of the Dinkelbach iteration: per dimension, the option minimising
 * (or maximising) w*(d - lambda), with the constraint that at least one
 * chosen option has positive weight, so that the ratio is defined. When the
 * unconstrained choice weighs nothing, the constraint is met exactly by
 * moving the one dimension whose best positive-weight option costs least
 * against its unconstrained choice: every other dimension is already at its
 * optimum, and moving more of them could only cost more. Returns false when
 * no option of any dimension has positive weight (no completion compares
 * anything). */
static bool mk_select(
    const mk_option *options,
    const size_t *offsets,
    const size_t *counts,
    size_t dims,
    int maximise,
    double lambda,
    double *num_out,
    double *den_out
)
{
    double num = 0.0;
    double den = 0.0;
    double repair_cost = HUGE_VAL;
    const mk_option *repair_old = NULL;
    const mk_option *repair_new = NULL;
    size_t i;

    for (i = 0; i < dims; i++) {
        size_t k;
        const mk_option *best;
        double best_value;
        const mk_option *best_weighted = NULL;
        double best_weighted_value = 0.0;

        /* A dimension neither cell can reach has no option, and its slot
         * belongs to the next dimension; it contributes nothing. */
        if (counts[i] == 0) {
            continue;
        }
        best = &options[offsets[i]];
        best_value = best->weight * (best->diff - lambda);
        for (k = 0; k < counts[i]; k++) {
            const mk_option *o = &options[offsets[i] + k];
            double value = o->weight * (o->diff - lambda);
            if (maximise ? value > best_value : value < best_value) {
                best = o;
                best_value = value;
            }
            if (o->weight > 0.0 &&
                (best_weighted == NULL ||
                 (maximise ? value > best_weighted_value : value < best_weighted_value))) {
                best_weighted = o;
                best_weighted_value = value;
            }
        }
        num += best->weight * best->diff;
        den += best->weight;
        if (best_weighted != NULL) {
            double cost = maximise ? best_value - best_weighted_value : best_weighted_value - best_value;
            if (cost < repair_cost) {
                repair_cost = cost;
                repair_old = best;
                repair_new = best_weighted;
            }
        }
    }
    if (den <= 0.0) {
        if (repair_new == NULL) {
            return false;
        }
        num += repair_new->weight * repair_new->diff - repair_old->weight * repair_old->diff;
        den += repair_new->weight - repair_old->weight;
    }
    *num_out = num;
    *den_out = den;
    return true;
}

/* The extreme of sum(w*d)/sum(w) over one option per dimension, among the
 * completions that compare at least one dimension (sum(w) > 0). Dinkelbach:
 * for a trial ratio lambda, mk_select solves the constrained step exactly;
 * the ratio of its choice moves lambda monotonically over a finite set of
 * values and stops at the optimum, where min (or max) of sum(w*(d - lambda))
 * is 0. Returns false, leaving *out at 0, when no completion compares
 * anything. */
static bool mk_extreme(
    const mk_option *options,
    const size_t *offsets,
    const size_t *counts,
    size_t dims,
    int maximise,
    double *out
)
{
    double num = 0.0;
    double den = 0.0;
    double lambda;
    int iteration;

    *out = 0.0;
    /* Any feasible completion starts the iteration. */
    if (!mk_select(options, offsets, counts, dims, maximise, 0.0, &num, &den)) {
        return false;
    }
    lambda = num / den;
    for (iteration = 0; iteration < MK_BUNDLE_MAX_ITERATIONS; iteration++) {
        double next;

        if (!mk_select(options, offsets, counts, dims, maximise, lambda, &num, &den)) {
            return false;
        }
        next = num / den;
        if (fabs(next - lambda) <= 1e-15) {
            *out = next;
            return true;
        }
        if (maximise ? next < lambda : next > lambda) {
            *out = lambda;
            return true;
        }
        lambda = next;
    }
    *out = lambda;
    return true;
}

/* mk_bundle_compare under a weight preset, into an `out` whose struct_size the
 * caller has checked. */
static mk_status mk_bundle_compare_weights(
    const mk_bundle *a,
    const mk_bundle *b,
    const char *node_weights,
    mk_bundle_comparison *out
)
{
    const mki_node_weight_preset *preset = NULL;
    mk_option *options;
    size_t *offsets;
    size_t *counts;
    size_t total = 0;
    size_t compared = 0;
    double num = 0.0;
    double den = 0.0;
    double partial = 0.0;
    size_t i;
    mk_status status;

    MKI_STRUCT_CLEAR(out);
    status = mki_resolve_weight_preset(node_weights, &preset);
    if (status != MK_OK) {
        return status;
    }
    /* Zeroed, so that no path through mk_extreme can read an option, offset or
     * count that was not written. */
    options = (mk_option *)calloc(a->column_count * MK_MAX_OPTIONS + 1, sizeof(*options));
    offsets = (size_t *)calloc(a->column_count + 1, sizeof(*offsets));
    counts = (size_t *)calloc(a->column_count + 1, sizeof(*counts));
    if (options == NULL || offsets == NULL || counts == NULL) {
        free(options);
        free(offsets);
        free(counts);
        return MK_ERR_OOM;
    }

    for (i = 0; i < a->column_count; i++) {
        const mk_column *col = &a->columns[i];
        const mk_cell *ca = &a->cells[i];
        const mk_cell *cb = &b->cells[i];
        size_t n = mk_options(a, col, ca, cb, preset, options + total);

        offsets[i] = total;
        counts[i] = n;
        if (mk_cell_specified(col, ca) && mk_cell_specified(col, cb)) {
            /* Specified on both sides: exactly one outcome. */
            if (n > 0) {
                num += options[total].weight * options[total].diff;
                den += options[total].weight;
                compared += options[total].counted != 0;
            }
        } else {
            size_t k;
            double w = 0.0;
            for (k = 0; k < n; k++) {
                if (options[total + k].weight > w) {
                    w = options[total + k].weight;
                }
            }
            partial += w;
        }
        total += n;
    }

    out->distance = den > 0.0 ? num / den : 0.0;
    /* As for two segments, in every system: the share of the declared
     * dimensions compared, here those specified on both sides. */
    (void)partial;
    out->coverage = a->column_count > 0 ? (double)compared / (double)a->column_count : 0.0;
    out->comparability = out->coverage == 0.0 ? MK_CMP_NO_SHARED_DIMENSION : MK_CMP_OK;
    /* Bounds over the completions that compare something; when there is
     * none, both are 0 and the comparison is flagged. */
    if (!mk_extreme(options, offsets, counts, a->column_count, 0, &out->minimum) ||
        !mk_extreme(options, offsets, counts, a->column_count, 1, &out->maximum)) {
        out->minimum = 0.0;
        out->maximum = 0.0;
        out->comparability = MK_CMP_NO_SHARED_DIMENSION;
    }
    free(options);
    free(offsets);
    free(counts);
    return MK_OK;
}

mk_status mk_bundle_compare(
    const mk_bundle *a,
    const mk_bundle *b,
    const mk_score_options *options,
    mk_bundle_comparison *out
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
    /* A bundle has no missing-value policy of its own yet: its bounds range
     * over the completions of what is unspecified. */
    if (params.missing != MK_MISSING_DEFAULT || params.unknown != MK_MISSING_DEFAULT ||
        params.inapplicable != MK_MISSING_DEFAULT) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mk_bundle_compare_weights(a, b, params.node_weights, out);
}

/* Compatibility */

static bool mk_cells_intersect(const mk_column *col, const mk_cell *a, const mk_cell *b)
{
    if (a->na && b->na) {
        return true;
    }
    /* An unmarked value on a scale with a default is that default. A cell
     * that may be unmarked also keeps its marked levels: `long|0` holds the
     * long and the unmarked (default) segments. */
    if (col->kind == MKI_DIM_ORDINAL && col->scale->default_level != MKI_ORDINAL_UNDEFINED &&
        (a->na || b->na)) {
        uint64_t fallback = (uint64_t)1 << col->scale->default_level;
        uint64_t allowed_a = a->mask | (a->na ? fallback : 0);
        uint64_t allowed_b = b->mask | (b->na ? fallback : 0);

        return (allowed_a & allowed_b) != 0;
    }
    if (col->kind == MKI_DIM_GROUP) {
        return mk_group_applies(a) && mk_group_applies(b) && mk_group_equal_possible(a, b);
    }
    return (a->mask & b->mask) != 0;
}

static bool mk_bundles_intersect(const mk_bundle *a, const mk_bundle *b)
{
    size_t i;
    for (i = 0; i < a->column_count; i++) {
        if (!mk_cells_intersect(&a->columns[i], &a->cells[i], &b->cells[i])) {
            return false;
        }
    }
    return true;
}

mk_status mk_bundle_compatible(const mk_bundle *bundle, const char *utf8_grapheme, bool *out)
{
    mk_bundle *g = NULL;
    mk_status status;

    if (bundle == NULL || utf8_grapheme == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = false;
    status = mk_bundle_from_grapheme(bundle->system, utf8_grapheme, &g);
    if (status != MK_OK) {
        return status;
    }
    *out = mk_bundles_intersect(bundle, g) != 0;
    mk_bundle_free(g);
    return MK_OK;
}

/* Ranking compatible rows. `distance` is the mean dissimilarity to the
 * anchors, in units of 1e-12; `index` is the row's position in the inventory, which breaks ties
 * and is the whole order when there is no anchor. */
typedef struct mk_ranked {
    const char *grapheme;
    double distance;
    size_t index;
} mk_ranked;

/* Frees `count` segments (NULL entries allowed) and the array. Tolerates NULL. */
static void mk_free_segments(mk_segment **segments, size_t count)
{
    size_t i;

    if (segments == NULL) {
        return;
    }
    for (i = 0; i < count; i++) {
        mk_segment_free(segments[i]);
    }
    free(segments);
}

static int mk_ranked_cmp(const void *x, const void *y)
{
    const mk_ranked *a = (const mk_ranked *)x;
    const mk_ranked *b = (const mk_ranked *)y;
    if (a->distance < b->distance) {
        return -1;
    }
    if (a->distance > b->distance) {
        return 1;
    }
    return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

/* Every anchor resolved once, so that an unknown anchor fails even when no row
 * is compatible, and so that ranking scores each row against handles rather
 * than resolving the anchors again for every row. On MK_OK the caller frees
 * the `count` segments of *out and the array. */
static mk_status mk_resolve_anchors(
    const mk_system *system,
    const char *const *anchors,
    size_t count,
    mk_segment ***out
)
{
    mk_segment **segments;
    size_t i;
    mk_status status = MK_OK;

    *out = NULL;
    if (count == 0) {
        return MK_OK;
    }
    if (anchors == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    segments = (mk_segment **)calloc(count, sizeof(*segments));
    if (segments == NULL) {
        return MK_ERR_OOM;
    }
    for (i = 0; status == MK_OK && i < count; i++) {
        status = anchors[i] == NULL ? MK_ERR_INVALID_ARGUMENT
                                    : mk_segment_new(system, anchors[i], &segments[i]);
    }
    if (status != MK_OK) {
        mk_free_segments(segments, count);
        return status;
    }
    *out = segments;
    return MK_OK;
}

/* The inventory rows compatible with `bundle`, ranked by mean dissimilarity
 * to `anchors` (plain segment distance, default options) and then by
 * inventory order. */
static mk_status mk_compatible_rows(
    const mk_bundle *bundle,
    const char *const *anchors,
    size_t anchor_count,
    mk_string_list **out
)
{
    const mki_builtin_system *builtin = bundle->system->builtin;
    const char *scratch[MKI_MAX_ENTRY_FEATURES];
    mk_segment **anchor_segments = NULL;
    mk_ranked *ranked = NULL;
    const char **names = NULL;
    mk_bundle *row = NULL;
    size_t n = 0;
    size_t i;
    size_t k;
    mk_status status;

    status = mk_resolve_anchors(bundle->system, anchors, anchor_count, &anchor_segments);
    if (status != MK_OK) {
        return status;
    }
    ranked = (mk_ranked *)malloc((builtin->entry_count + 1) * sizeof(*ranked));
    names = (const char **)malloc((builtin->entry_count + 1) * sizeof(*names));
    status = mk_bundle_alloc(bundle->system, &row);
    if (status == MK_OK && (ranked == NULL || names == NULL)) {
        status = MK_ERR_OOM;
    }
    for (i = 0; status == MK_OK && i < builtin->entry_count; i++) {
        mki_entry_view entry;
        mk_feature_view view;
        mk_segment *candidate = NULL;
        double sum = 0.0;

        mki_inventory_row(builtin, i, scratch, &entry);
        view.features = entry.features;
        view.count = entry.feature_count;
        /* A tone is not a segment, and a placeholder is not one completion
         * but many. */
        if (mki_view_is_tone(view) || mki_view_is_underspecified(view)) {
            continue;
        }
        mk_fill_from_view(row, view);
        if (!mk_bundles_intersect(bundle, row)) {
            continue;
        }
        if (anchor_count > 0) {
            status = mk_segment_new(bundle->system, entry.grapheme, &candidate);
        }
        for (k = 0; status == MK_OK && k < anchor_count; k++) {
            double d = 0.0;

            status = mk_segment_distance(anchor_segments[k], candidate, NULL, &d);
            sum += d;
        }
        mk_segment_free(candidate);
        ranked[n].grapheme = entry.grapheme;
        /* Rounded to 12 decimals, so that means equal but for the order of
         * their sums' rounding tie, and inventory order decides. */
        ranked[n].distance = anchor_count > 0 ? floor(sum / (double)anchor_count * 1e12 + 0.5) : 0.0;
        ranked[n].index = i;
        n++;
    }
    if (status == MK_OK) {
        if (anchor_count > 0) {
            qsort(ranked, n, sizeof(*ranked), mk_ranked_cmp);
        }
        for (i = 0; i < n; i++) {
            names[i] = ranked[i].grapheme;
        }
        status = mki_string_list_from_borrowed(names, n, out);
    }
    mk_free_segments(anchor_segments, anchor_count);
    mk_bundle_free(row);
    free(ranked);
    free(names);
    return status;
}

mk_status mk_bundle_compatible_graphemes(
    const mk_bundle *bundle,
    const char *const *utf8_anchors,
    size_t anchor_count,
    mk_string_list **out
)
{
    if (out != NULL) {
        *out = NULL;
    }
    if (bundle == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mk_compatible_rows(bundle, utf8_anchors, anchor_count, out);
}

/* Feature queries */

mk_status mk_system_matching(
    const mk_system *system,
    const char *query,
    bool exact,
    mk_string_list **out,
    char **diagnostic_out
)
{
    mk_bundle *b = NULL;
    mk_status status;
    size_t i;

    if (out != NULL) {
        *out = NULL;
    }
    if (diagnostic_out != NULL) {
        *diagnostic_out = NULL;
    }
    if (system == NULL || query == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mk_bundle_new(system, &b);
    if (status != MK_OK) {
        return status;
    }
    /* Exact: a column the query leaves out does not apply. */
    if (exact) {
        for (i = 0; i < b->column_count; i++) {
            b->cells[i] = mk_cell_na();
        }
    }
    status = mk_bundle_parse_into(b, query, diagnostic_out);
    if (status == MK_OK) {
        status = mk_compatible_rows(b, NULL, 0, out);
    }
    mk_bundle_free(b);
    return status;
}

/* One member's cell, read as its text form would be: unknown (`?`, `*`),
 * one exact set of several group labels, or the values it lists. */
typedef struct mk_cover_column {
    bool na;
    bool unknown;
    bool multi;
    uint64_t applies;
} mk_cover_column;

static void mk_cover_add(const mk_bundle *b, const mk_column *col, const mk_cell *c, mk_cover_column *acc)
{
    bool open_all = c->na && (c->any || c->mask == mk_full_mask(b, col)) && (col->kind != MKI_DIM_GROUP || c->any);

    if (open_all) {
        acc->unknown = true;
        acc->na = true;
        return;
    }
    if (c->na) {
        acc->na = true;
    }
    if (c->na && !c->any && c->mask == 0) {
        return;
    }
    if ((col->kind == MKI_DIM_GROUP && c->any) ||
        (col->kind != MKI_DIM_GROUP && c->mask == mk_full_mask(b, col) && !mk_column_privative(b, col))) {
        acc->unknown = true;
    } else if (col->kind == MKI_DIM_GROUP && !c->oneof && mk_popcount(c->mask) > 1) {
        acc->multi = true;
    } else {
        acc->applies |= c->mask;
    }
}

/* The values a column can name: its binary poles (with P-base's third value
 * in a valued system), its levels, or its labels. A value outside them never
 * reaches the covering cell. */
static uint64_t mk_domain_mask(const mk_bundle *b, const mk_column *col)
{
    if (col->kind == MKI_DIM_ORDINAL) {
        return mk_full_mask(b, col);
    }
    if (col->kind == MKI_DIM_GROUP) {
        return col->label_count >= 64 ? ~(uint64_t)0 : (((uint64_t)1 << col->label_count) - 1);
    }
    if (mk_column_privative(b, col)) {
        return MK_BIN_PLUS;
    }
    return b->scorer == MKI_SCORER_VALUED ? (MK_BIN_PLUS | MK_BIN_MINUS | MK_BIN_NEUTRAL)
                                          : (MK_BIN_PLUS | MK_BIN_MINUS);
}

static mk_cell mk_cover_cell(const mk_bundle *b, const mk_column *col, const mk_cover_column *acc)
{
    mk_cell c;

    if (acc->unknown || acc->multi) {
        c = mk_cell_unknown(b, col, 0);
    } else {
        memset(&c, 0, sizeof(c));
        c.mask = acc->applies & mk_domain_mask(b, col);
        if (col->kind == MKI_DIM_GROUP) {
            c.oneof = (unsigned char)(mk_popcount(c.mask) > 1);
        }
    }
    if (acc->na) {
        c.na = 1;
    }
    return c;
}

mk_status mk_bundle_covering(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_bundle **out,
    size_t *failed_index
)
{
    mk_cover_column *acc = NULL;
    mk_bundle *cover = NULL;
    mk_bundle *member = NULL;
    mk_status status;
    size_t i;
    size_t j;

    if (out != NULL) {
        *out = NULL;
    }
    if (system == NULL || utf8_graphemes == NULL || out == NULL || count == 0) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mk_bundle_alloc(system, &cover);
    if (status != MK_OK) {
        return status;
    }
    acc = (mk_cover_column *)calloc(cover->column_count + 1, sizeof(*acc));
    if (acc == NULL) {
        status = MK_ERR_OOM;
    }
    for (i = 0; status == MK_OK && i < count; i++) {
        status = utf8_graphemes[i] == NULL ? MK_ERR_INVALID_ARGUMENT
                                           : mk_bundle_from_grapheme(system, utf8_graphemes[i], &member);
        if (status != MK_OK) {
            if (failed_index != NULL) {
                *failed_index = i;
            }
            break;
        }
        for (j = 0; j < cover->column_count; j++) {
            mk_cover_add(member, &member->columns[j], &member->cells[j], &acc[j]);
        }
        mk_bundle_free(member);
        member = NULL;
    }
    if (status == MK_OK) {
        for (j = 0; j < cover->column_count; j++) {
            cover->cells[j] = mk_cover_cell(cover, &cover->columns[j], &acc[j]);
        }
        *out = cover;
        cover = NULL;
    }
    free(acc);
    mk_bundle_free(cover);
    return status;
}

/* A cell that names one value: not "does not apply", not unknown, and no
 * alternatives, range or set. Read from the text form, which is what the
 * caller sees. */
static bool mk_single_value_text(const char *text)
{
    return text[0] != '\0' && strcmp(text, "0") != 0 && strcmp(text, "?") != 0 && strcmp(text, "*") != 0 &&
        strchr(text, '|') == NULL && strstr(text, "..") == NULL && strchr(text, '&') == NULL;
}

mk_status mk_system_shared_features(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_string_list **out,
    size_t *failed_index
)
{
    mk_bundle *cover = NULL;
    char **items = NULL;
    size_t n = 0;
    size_t i;
    mk_status status;

    if (out != NULL) {
        *out = NULL;
    }
    if (out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    status = mk_bundle_covering(system, utf8_graphemes, count, &cover, failed_index);
    if (status != MK_OK) {
        return status;
    }
    items = (char **)calloc(cover->column_count + 1, sizeof(*items));
    if (items == NULL) {
        status = MK_ERR_OOM;
    }
    for (i = 0; status == MK_OK && i < cover->column_count; i++) {
        mk_text cell = {NULL, 0, 0};
        mk_text item = {NULL, 0, 0};

        if (!mk_cell_text(cover, &cover->columns[i], &cover->cells[i], &cell)) {
            status = MK_ERR_OOM;
        } else if (mk_single_value_text(cell.data)) {
            if (!mk_text_add(&item, cover->columns[i].name) || !mk_text_add(&item, "=") ||
                !mk_text_add(&item, cell.data)) {
                free(item.data);
                status = MK_ERR_OOM;
            } else {
                items[n++] = item.data;
            }
        }
        free(cell.data);
    }
    if (status == MK_OK) {
        status = mki_string_list_adopt(items, n, out);
    }
    if (status != MK_OK) {
        for (i = 0; i < n; i++) {
            free(items[i]);
        }
        free(items);
    }
    mk_bundle_free(cover);
    return status;
}

mk_status mki_bundle_cell_text(const mk_bundle *bundle, size_t column, char **out)
{
    mk_text t = {NULL, 0, 0};

    *out = NULL;
    if (bundle == NULL || column >= bundle->column_count) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    if (!mk_text_add(&t, "") || !mk_cell_text(bundle, &bundle->columns[column], &bundle->cells[column], &t)) {
        free(t.data);
        return MK_ERR_OOM;
    }
    *out = t.data;
    return MK_OK;
}
