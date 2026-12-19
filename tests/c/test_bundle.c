/* Abstract segments through the public API only. The exhaustive checks --
 * bundles from graphemes score as the graphemes do in every system, and the
 * bounds equal brute-force enumeration -- run in the Python suite; this one
 * pins the contract a C consumer sees, and walks every inventory row for
 * compatibility under widening and for scores and bounds within [0, 1]. */
#include "merkmal.h"
#include "score_helpers.h"
#include "profile.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(int ok, const char *label)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", label);
        failures++;
    }
}

static void check_grapheme_parity(const mk_system *system, const char *a, const char *b)
{
    mk_bundle *ba = NULL;
    mk_bundle *bb = NULL;
    mk_bundle_comparison cmp;
    double expected = -1.0;
    double coverage = -1.0;
    char label[96];

    mk_bundle_comparison_init(&cmp);
    snprintf(label, sizeof(label), "parity %s/%s", a, b);
    check(mk_bundle_from_grapheme(system, a, &ba) == MK_OK, label);
    check(mk_bundle_from_grapheme(system, b, &bb) == MK_OK, label);
    check(mk_bundle_compare(ba, bb, NULL, &cmp) == MK_OK, label);
    check(test_distance_ex(system, a, b, NULL, &expected, &coverage, NULL) == MK_OK, label);
    check(fabs(cmp.distance - expected) < 1e-12, label);
    check(fabs(cmp.coverage - coverage) < 1e-12, label);
    check(cmp.minimum == cmp.distance && cmp.maximum == cmp.distance, label);
    mk_bundle_free(ba);
    mk_bundle_free(bb);
}

/* Every inventory row's bundle, widened to `*` in any one column, still
 * admits the row; and a new bundle (every cell `*`) admits every row. A cell
 * that may be unmarked on a scale with a default once lost its marked levels,
 * so `*` rejected every long segment. */
static void check_widening_keeps_rows(const mk_system *system, const char *name)
{
    mk_string_list *rows = NULL;
    mk_bundle *blank = NULL;
    size_t columns = 0;
    size_t r;
    size_t c;
    char label[160];

    check(mk_system_inventory(system, &rows) == MK_OK, name);
    check(mk_bundle_new(system, &blank) == MK_OK, name);
    check(mk_bundle_column_count(blank, &columns) == MK_OK, name);
    for (r = 0; r < mk_string_list_size(rows); r++) {
        const char *g = mk_string_list_get(rows, r);
        mk_bundle *row = NULL;
        bool ok = false;

        if (mk_bundle_from_grapheme(system, g, &row) != MK_OK) {
            continue; /* a tone or a synthesized cluster is not a bundle */
        }
        snprintf(label, sizeof(label), "%s: blank admits %s", name, g);
        check(mk_bundle_compatible(blank, g, &ok) == MK_OK && ok, label);
        snprintf(label, sizeof(label), "%s: %s admits itself", name, g);
        check(mk_bundle_compatible(row, g, &ok) == MK_OK && ok, label);
        for (c = 0; c < columns; c++) {
            const char *column = NULL;
            mk_bundle *wide = NULL;

            check(mk_bundle_column_name(row, c, &column) == MK_OK, name);
            check(mk_bundle_copy(row, &wide) == MK_OK, name);
            check(mk_bundle_set(wide, column, "*") == MK_OK, name);
            ok = false;
            snprintf(label, sizeof(label), "%s: %s with %s=* admits it", name, g, column);
            check(mk_bundle_compatible(wide, g, &ok) == MK_OK && ok, label);
            mk_bundle_free(wide);
        }
        mk_bundle_free(row);
    }
    mk_bundle_free(blank);
    mk_string_list_free(rows);
}

static unsigned long rng_state = 20261219UL;

static size_t rng_below(size_t n)
{
    rng_state = rng_state * 1103515245UL + 12345UL;
    return (size_t)((rng_state >> 8) % (unsigned long)n);
}

/* A random bundle: a random row's cells, each column kept, or set to `*`,
 * `?` or `0`. With `open_all`, every column is `*`. */
static mk_bundle *random_bundle(const mk_system *system, const mk_string_list *rows, int open_all)
{
    mk_bundle *b = NULL;
    size_t columns = 0;
    size_t c;
    static const char *const widen[] = {"*", "?", "0"};

    if (open_all) {
        return mk_bundle_new(system, &b) == MK_OK ? b : NULL;
    }
    while (b == NULL) {
        (void)mk_bundle_from_grapheme(system, mk_string_list_get(rows, rng_below(mk_string_list_size(rows))), &b);
    }
    (void)mk_bundle_column_count(b, &columns);
    for (c = 0; c < columns; c++) {
        const char *column = NULL;
        size_t draw = rng_below(6);

        if (draw < 3) {
            (void)mk_bundle_column_name(b, c, &column);
            check(mk_bundle_set(b, column, widen[draw]) == MK_OK, "widen");
        }
    }
    return b;
}

/* Every point score and bound lies in [0, 1], over random bundles of every
 * system, all-open bundles included. A privative column once took `-`, and
 * `+` against `-` scored 2 there. */
static void check_scores_in_unit_interval(const mk_system *system, const char *name)
{
    mk_string_list *rows = NULL;
    int k;
    char label[160];

    check(mk_system_inventory(system, &rows) == MK_OK, name);
    for (k = 0; k < 300; k++) {
        mk_bundle *a = random_bundle(system, rows, k % 50 == 0);
        mk_bundle *b = random_bundle(system, rows, k % 75 == 0);
        mk_bundle_comparison cmp;
        mk_bundle_comparison_init(&cmp);

        snprintf(label, sizeof(label), "%s: scores in [0, 1] (%d)", name, k);
        check(a != NULL && b != NULL && mk_bundle_compare(a, b, NULL, &cmp) == MK_OK, label);
        check(cmp.distance >= 0.0 && cmp.distance <= 1.0 + 1e-12, label);
        check(cmp.minimum >= 0.0 && cmp.minimum <= cmp.maximum + 1e-12, label);
        check(cmp.maximum <= 1.0 + 1e-12, label);
        mk_bundle_free(a);
        mk_bundle_free(b);
    }
    mk_string_list_free(rows);
}

int main(void)
{
    mk_registry *registry = NULL;
    const mk_system *descriptive = NULL;
    const mk_system *distinctive = NULL;
    const mk_system *phoible = NULL;
    mk_bundle *h = NULL;
    mk_bundle *round_trip = NULL;
    mk_bundle *empty = NULL;
    mk_bundle_comparison cmp;
    mk_string_list *compatible = NULL;
    char *text = NULL;
    char *again = NULL;
    char *cell = NULL;
    bool ok = false;

    mk_bundle_comparison_init(&cmp);
    check(mk_registry_new_builtin(&registry) == MK_OK, "registry");
    check(mk_registry_get_system(registry, "descriptive", &descriptive) == MK_OK, "descriptive");
    check(mk_registry_get_system(registry, "distinctive", &distinctive) == MK_OK, "distinctive");
    /* PHOIBLE is CC-BY-SA, so the cc-by data profile does not carry it. */
    if (!profile_lacks_system(registry, "phoible")) {
        check(mk_registry_get_system(registry, "phoible", &phoible) == MK_OK, "phoible");
    }

    check_grapheme_parity(descriptive, "p", "b");
    check_grapheme_parity(descriptive, "l", "ɮ");
    check_grapheme_parity(distinctive, "a", "e");
    if (phoible != NULL) {
        check_grapheme_parity(phoible, "p", "t");
    }

    /* A laryngeal-like segment: a guttural fricative, voice and place open. */
    check(mk_bundle_from_grapheme(descriptive, "ħ", &h) == MK_OK, "ħ");
    check(mk_bundle_set(h, "voice", "?") == MK_OK, "set voice");
    check(mk_bundle_set(h, "guttural_place", "?") == MK_OK, "set place");
    check(mk_bundle_set(h, "Manner", "fricative|approximant") == MK_OK, "set manner");
    check(mk_bundle_get(h, "Manner", &cell) == MK_OK && strcmp(cell, "approximant|fricative") == 0, "canonical group alternatives");
    mk_string_free(cell);

    check(mk_bundle_compatible(h, "ʕ", &ok) == MK_OK && ok, "ʕ compatible");
    check(mk_bundle_compatible(h, "h", &ok) == MK_OK && ok, "h compatible");
    check(mk_bundle_compatible(h, "k", &ok) == MK_OK && !ok, "k not compatible");
    check(mk_bundle_compatible_graphemes(h, NULL, 0, &compatible) == MK_OK && mk_string_list_size(compatible) > 0, "compatible list");
    mk_string_list_free(compatible);

    {
        mk_bundle *ain = NULL;
        check(mk_bundle_from_grapheme(descriptive, "ʕ", &ain) == MK_OK, "ʕ");
        check(mk_bundle_compare(h, ain, NULL, &cmp) == MK_OK, "compare");
        /* Compatible: the dimensions both specify agree, and some completion
         * is ʕ itself. */
        check(cmp.distance == 0.0 && cmp.minimum == 0.0 && cmp.maximum > 0.0, "bounds around ʕ");
        check(cmp.coverage > 0.0 && cmp.coverage < 1.0, "partial coverage");
        mk_bundle_free(ain);
    }

    /* Text round trip is canonical. */
    check(mk_bundle_to_text(h, &text) == MK_OK, "to_text");
    check(mk_bundle_from_text(descriptive, text, &round_trip, NULL) == MK_OK, "from_text");
    check(mk_bundle_to_text(round_trip, &again) == MK_OK && strcmp(text, again) == 0, "round trip");
    mk_string_free(text);
    mk_string_free(again);

    /* Errors are statuses, never silent. */
    check(mk_bundle_set(h, "no_such_column", "+") == MK_ERR_UNKNOWN_FEATURE, "unknown column");
    check(mk_bundle_set(h, "voice", "maybe") == MK_ERR_PARSE, "bad cell");
    check(mk_bundle_set(h, "vowel_height", "open..close") == MK_ERR_PARSE, "reversed range");
    check(mk_bundle_from_grapheme(descriptive, "ai", &empty) == MK_ERR_UNSUPPORTED_MODEL, "cluster refused");
    check(mk_bundle_compare(h, round_trip, test_weights("no-such-preset"), &cmp) == MK_ERR_INVALID_ARGUMENT, "bad preset");

    /* A new bundle knows nothing: every cell is `*`. */
    check(mk_bundle_new(distinctive, &empty) == MK_OK, "new");
    check(mk_bundle_get(empty, "voice", &cell) == MK_OK && strcmp(cell, "*") == 0, "new is *");
    mk_string_free(cell);
    mk_bundle_free(empty);

    /* An open duration cell admits long segments (`*`, and `long|0`). */
    check(mk_bundle_new(descriptive, &empty) == MK_OK, "new");
    check(mk_bundle_compatible(empty, "sː", &ok) == MK_OK && ok, "* admits sː");
    check(mk_bundle_set(empty, "duration", "long|0") == MK_OK, "long|0");
    check(mk_bundle_compatible(empty, "tː", &ok) == MK_OK && ok, "long|0 admits tː");
    check(mk_bundle_compatible(empty, "t", &ok) == MK_OK && ok, "long|0 admits t");
    check(mk_bundle_set(empty, "duration", "long") == MK_OK, "long");
    check(mk_bundle_compatible(empty, "t", &ok) == MK_OK && !ok, "long refuses t");
    mk_bundle_free(empty);

    /* A privative column is present (+) or absent (0): `-` is refused, `?`
     * is `*`, and its domain lists only `+`. */
    check(mk_bundle_new(descriptive, &empty) == MK_OK, "new");
    check(mk_bundle_set(empty, "spread_glottis", "-") == MK_ERR_PARSE, "privative -");
    check(mk_bundle_set(empty, "spread_glottis", "+|-") == MK_ERR_PARSE, "privative +|-");
    check(mk_bundle_set(empty, "voice", "-") == MK_OK, "binary -");
    check(mk_bundle_set(empty, "spread_glottis", "?") == MK_OK, "privative ?");
    check(mk_bundle_get(empty, "spread_glottis", &cell) == MK_OK && strcmp(cell, "*") == 0, "privative ? is *");
    mk_string_free(cell);
    check(mk_bundle_set(empty, "spread_glottis", "+") == MK_OK, "privative +");
    check(mk_bundle_get(empty, "spread_glottis", &cell) == MK_OK && strcmp(cell, "+") == 0, "privative + prints +");
    mk_string_free(cell);
    check(mk_bundle_column_values(empty, "spread_glottis", &compatible) == MK_OK && mk_string_list_size(compatible) == 1 && strcmp(mk_string_list_get(compatible, 0), "+") == 0, "privative domain");
    mk_string_list_free(compatible);
    check(mk_bundle_column_values(empty, "voice", &compatible) == MK_OK && mk_string_list_size(compatible) == 2, "binary domain");
    mk_string_list_free(compatible);
    mk_bundle_free(empty);
    check(mk_bundle_from_text(distinctive, "nasal=-", &empty, NULL) == MK_ERR_PARSE && empty == NULL, "distinctive privative -");

    {
        const char *names[] = {"descriptive", "distinctive", "phoible", "pbase-jfh", "pbase-spe", "pbase-hc", "pbase-uftc"};
        size_t k;
        for (k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
            const mk_system *system = NULL;
            if (k >= 2 && profile_lacks_system(registry, names[k])) {
                continue;
            }
            check(mk_registry_get_system(registry, names[k], &system) == MK_OK, names[k]);
            if (system == NULL) {
                continue;
            }
            check_widening_keeps_rows(system, names[k]);
            check_scores_in_unit_interval(system, names[k]);
        }
    }

    mk_bundle_free(h);
    mk_bundle_free(round_trip);
    mk_registry_free(registry);
    if (failures == 0) {
        printf("bundle: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
