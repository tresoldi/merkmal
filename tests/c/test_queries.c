/* Feature queries: matching, covering and shared features, minimal
 * distinguishing matrices, and the anchor ranking of compatible graphemes.
 * The exhaustive comparison against the recorded results is in the Python
 * and R suites (tests/golden/queries.tsv); this pins the contract a C caller
 * sees, its edge cases and errors, and, through the internal seam, the
 * fallbacks of the exact search. */
#include "merkmal.h"
#include "minimal_matrix.h"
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

static bool list_has(const mk_string_list *list, const char *item)
{
    size_t i;

    for (i = 0; i < mk_string_list_size(list); i++) {
        if (strcmp(mk_string_list_get(list, i), item) == 0) {
            return true;
        }
    }
    return false;
}

static size_t inventory_index(const mk_string_list *inventory, const char *grapheme)
{
    size_t i;

    for (i = 0; i < mk_string_list_size(inventory); i++) {
        if (strcmp(mk_string_list_get(inventory, i), grapheme) == 0) {
            return i;
        }
    }
    return (size_t)-1;
}

/* Every listed grapheme is compatible, and the order is ascending mean
 * distance to the anchors, then inventory order. */
static void check_ranked(
    const mk_system *system,
    const mk_bundle *bundle,
    const char *const *anchors,
    size_t anchor_count,
    const char *label
)
{
    mk_string_list *ranked = NULL;
    mk_string_list *inventory = NULL;
    double previous = -1.0;
    size_t previous_index = 0;
    size_t i;
    size_t k;

    check(mk_bundle_compatible_graphemes(bundle, anchors, anchor_count, &ranked) == MK_OK, label);
    check(mk_system_inventory(system, &inventory) == MK_OK, label);
    for (i = 0; i < mk_string_list_size(ranked); i++) {
        const char *g = mk_string_list_get(ranked, i);
        double mean = 0.0;
        size_t index = inventory_index(inventory, g);
        bool ok = false;

        check(mk_bundle_compatible(bundle, g, &ok) == MK_OK && ok, label);
        for (k = 0; k < anchor_count; k++) {
            double d = 0.0;
            check(mk_system_segment_distance(system, anchors[k], g, NULL, &d) == MK_OK, label);
            mean += d;
        }
        if (anchor_count > 0) {
            mean = floor(mean / (double)anchor_count * 1e12 + 0.5);
        }
        check(index != (size_t)-1, label);
        if (i > 0) {
            check(mean > previous || (mean == previous && index > previous_index), label);
        }
        previous = mean;
        previous_index = index;
    }
    mk_string_list_free(ranked);
    mk_string_list_free(inventory);
}

/* One failing query: its status and the diagnostic it leaves. */
static void check_diagnostic(const mk_system *descriptive, const char *query, mk_status expected, const char *message)
{
    mk_string_list *found = NULL;
    mk_bundle *bundle = NULL;
    char *diagnostic = NULL;

    check(mk_system_matching(descriptive, query, false, &found, &diagnostic) == expected && found == NULL, query);
    check(diagnostic != NULL && strcmp(diagnostic, message) == 0, message);
    mk_string_free(diagnostic);
    diagnostic = NULL;
    check(mk_bundle_from_text(descriptive, query, &bundle, &diagnostic) == expected && bundle == NULL, query);
    check(diagnostic != NULL && strcmp(diagnostic, message) == 0, message);
    mk_string_free(diagnostic);
}

/* Blanks around names, cells and separators are ignored; a column given
 * twice is refused rather than the last value winning; a failure names what
 * failed. */
static void test_query_text(const mk_system *descriptive)
{
    mk_string_list *plain = NULL;
    mk_string_list *spaced = NULL;
    mk_bundle *a = NULL;
    mk_bundle *b = NULL;
    char *text_a = NULL;
    char *text_b = NULL;
    static char sentinel[] = "not reset";
    char *diagnostic = sentinel;
    size_t i;

    check(mk_system_matching(descriptive, "vocoid=-;voice=-", false, &plain, NULL) == MK_OK, "plain query");
    check(mk_system_matching(descriptive, " vocoid = - ;\tvoice=- ; ", false, &spaced, &diagnostic) == MK_OK, "spaced query");
    check(diagnostic == NULL, "diagnostic reset on success");
    check(mk_string_list_size(plain) == mk_string_list_size(spaced), "spaces change nothing");
    for (i = 0; i < mk_string_list_size(plain) && i < mk_string_list_size(spaced); i++) {
        check(strcmp(mk_string_list_get(plain, i), mk_string_list_get(spaced, i)) == 0, "same graphemes");
    }
    mk_string_list_free(plain);
    mk_string_list_free(spaced);
    check(mk_bundle_from_text(descriptive, "voice=+;;vocoid=-;", &a, NULL) == MK_OK, "empty items");
    check(mk_bundle_from_text(descriptive, " voice = + ; vocoid = - ", &b, NULL) == MK_OK, "spaced bundle");
    check(mk_bundle_to_text(a, &text_a) == MK_OK && mk_bundle_to_text(b, &text_b) == MK_OK, "texts");
    check(strcmp(text_a, text_b) == 0, "spaced bundle reads as the plain one");
    mk_string_free(text_a);
    mk_string_free(text_b);
    mk_bundle_free(a);
    mk_bundle_free(b);

    check_diagnostic(descriptive, "voice=+;voice=-", MK_ERR_PARSE, "column 'voice' given twice");
    check_diagnostic(descriptive, "voice=+; voice =+", MK_ERR_PARSE, "column 'voice' given twice");
    check_diagnostic(descriptive, "voice=+;no_such_column=+", MK_ERR_UNKNOWN_FEATURE, "unknown column 'no_such_column'");
    check_diagnostic(descriptive, "voice = maybe", MK_ERR_PARSE, "cell voice='maybe' does not parse");
    check_diagnostic(descriptive, "voice", MK_ERR_PARSE, "'voice' is not column=cell");
    check_diagnostic(descriptive, "=+", MK_ERR_PARSE, "'=+' is not column=cell");
    check_diagnostic(
        descriptive, "nasal=-|0", MK_ERR_PARSE,
        "cell nasal='-|0' does not parse; nasal is privative: its segments have it (+) or lack it (0), "
        "and '-' is not one of its values"
    );
}

static void test_matching(const mk_system *descriptive)
{
    mk_string_list *found = NULL;
    mk_string_list *all = NULL;
    mk_string_list *inventory = NULL;
    mk_bundle *p = NULL;
    char query[1024] = "";
    size_t columns = 0;
    size_t i;

    check(mk_system_matching(descriptive, "vocoid=-;voice=-;continuant=+", false, &found, NULL) == MK_OK, "matching");
    check(list_has(found, "f") && list_has(found, "s") && list_has(found, "x"), "matching finds f, s, x");
    check(!list_has(found, "p") && !list_has(found, "v") && !list_has(found, "a"), "matching leaves out p, v, a");
    check(!list_has(found, "\xc3\x98"), "matching leaves out the placeholder");
    mk_string_list_free(found);

    /* No query: every row but placeholders, in inventory order. */
    check(mk_system_matching(descriptive, "", false, &all, NULL) == MK_OK, "matching nothing");
    check(mk_system_inventory(descriptive, &inventory) == MK_OK, "inventory");
    check(mk_string_list_size(all) > 0 && mk_string_list_size(all) < mk_string_list_size(inventory), "every row but placeholders");
    for (i = 1; i < mk_string_list_size(all); i++) {
        check(inventory_index(inventory, mk_string_list_get(all, i - 1)) < inventory_index(inventory, mk_string_list_get(all, i)), "inventory order");
    }
    mk_string_list_free(all);
    mk_string_list_free(inventory);

    /* Exact: p's applicable cells, every other column `0`, find p alone. */
    check(mk_bundle_from_grapheme(descriptive, "p", &p) == MK_OK, "p");
    check(mk_bundle_column_count(p, &columns) == MK_OK, "columns");
    for (i = 0; i < columns; i++) {
        const char *name = NULL;
        char *cell = NULL;

        check(mk_bundle_column_name(p, i, &name) == MK_OK && mk_bundle_get(p, name, &cell) == MK_OK, "p cell");
        if (strcmp(cell, "0") != 0) {
            if (query[0] != '\0') {
                strcat(query, ";");
            }
            strcat(query, name);
            strcat(query, "=");
            strcat(query, cell);
        }
        mk_string_free(cell);
    }
    mk_bundle_free(p);
    check(mk_system_matching(descriptive, query, true, &found, NULL) == MK_OK, "exact");
    check(mk_string_list_size(found) == 1 && strcmp(mk_string_list_get(found, 0), "p") == 0, "exact finds p alone");
    mk_string_list_free(found);
    check(mk_system_matching(descriptive, query, false, &found, NULL) == MK_OK && mk_string_list_size(found) >= 1, "not exact");
    mk_string_list_free(found);
    check(mk_system_matching(descriptive, "", true, &found, NULL) == MK_OK && mk_string_list_size(found) == 0, "exact nothing finds nothing");
    mk_string_list_free(found);

    found = (mk_string_list *)&found; /* set to NULL on failure */
    check(mk_system_matching(descriptive, "no_such_column=+", false, &found, NULL) == MK_ERR_UNKNOWN_FEATURE && found == NULL, "unknown column");
    check(mk_system_matching(descriptive, "voice=maybe", false, &found, NULL) == MK_ERR_PARSE && found == NULL, "bad cell");
    check(mk_system_matching(descriptive, "voice", false, &found, NULL) == MK_ERR_PARSE, "no =");
    check(mk_system_matching(descriptive, "nasal=-", false, &found, NULL) == MK_ERR_PARSE, "privative minus");
    check(mk_system_matching(NULL, "", false, &found, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL system");
    check(mk_system_matching(descriptive, NULL, false, &found, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL query");
    check(mk_system_matching(descriptive, "", false, NULL, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL out");
    test_query_text(descriptive);
}

static void test_ranking(const mk_system *descriptive)
{
    const char *p[] = {"p"};
    const char *pt[] = {"p", "t"};
    const char *bad[] = {"p", "not-a-segment"};
    const char *null_anchor[] = {NULL};
    mk_bundle *voiced = NULL;
    mk_bundle *from_p = NULL;
    mk_string_list *ranked = NULL;

    check(mk_bundle_from_text(descriptive, "voice=+;vocoid=-", &voiced, NULL) == MK_OK, "voiced consonants");
    check(mk_bundle_compatible_graphemes(voiced, p, 1, &ranked) == MK_OK, "anchor p");
    check(mk_string_list_size(ranked) > 2 && strcmp(mk_string_list_get(ranked, 0), "b") == 0, "anchor p: b first");
    mk_string_list_free(ranked);
    check_ranked(descriptive, voiced, p, 1, "ranked by p");
    check_ranked(descriptive, voiced, pt, 2, "ranked by the mean to p and t");
    check_ranked(descriptive, voiced, NULL, 0, "inventory order");

    /* /p/ edited to [+voice]: anchored on p, b comes first. */
    check(mk_bundle_from_grapheme(descriptive, "p", &from_p) == MK_OK && mk_bundle_set(from_p, "voice", "+") == MK_OK, "p + voice");
    check(mk_bundle_compatible_graphemes(from_p, p, 1, &ranked) == MK_OK && mk_string_list_size(ranked) >= 1 && strcmp(mk_string_list_get(ranked, 0), "b") == 0, "p + voice: b");
    mk_string_list_free(ranked);
    mk_bundle_free(from_p);

    ranked = (mk_string_list *)&ranked;
    check(mk_bundle_compatible_graphemes(voiced, bad, 2, &ranked) == MK_ERR_UNKNOWN_GRAPHEME && ranked == NULL, "unknown anchor");
    check(mk_bundle_compatible_graphemes(voiced, NULL, 1, &ranked) == MK_ERR_INVALID_ARGUMENT, "NULL anchors");
    check(mk_bundle_compatible_graphemes(voiced, null_anchor, 1, &ranked) == MK_ERR_INVALID_ARGUMENT, "NULL anchor");
    check(mk_bundle_compatible_graphemes(NULL, NULL, 0, &ranked) == MK_ERR_INVALID_ARGUMENT, "NULL bundle");
    check(mk_bundle_compatible_graphemes(voiced, NULL, 0, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL out");
    /* An unknown anchor fails even when nothing is compatible. */
    {
        mk_bundle *none = NULL;
        size_t columns = 0;
        size_t i;

        check(mk_bundle_new(descriptive, &none) == MK_OK && mk_bundle_column_count(none, &columns) == MK_OK, "new");
        for (i = 0; i < columns; i++) {
            const char *name = NULL;
            check(mk_bundle_column_name(none, i, &name) == MK_OK && mk_bundle_set(none, name, "0") == MK_OK, "set 0");
        }
        check(mk_bundle_compatible_graphemes(none, p, 1, &ranked) == MK_OK && mk_string_list_size(ranked) == 0, "nothing compatible");
        mk_string_list_free(ranked);
        check(mk_bundle_compatible_graphemes(none, bad, 2, &ranked) == MK_ERR_UNKNOWN_GRAPHEME, "unknown anchor, nothing compatible");
        mk_bundle_free(none);
    }
    mk_bundle_free(voiced);
}

static void test_covering(const mk_system *descriptive)
{
    const char *tds[] = {"t", "d", "s"};
    const char *p[] = {"p"};
    const char *p_twice[] = {"p", "p"};
    const char *with_unknown[] = {"t", "not-a-segment"};
    const char *with_null[] = {"t", NULL};
    const char *with_cluster[] = {"t", "ai"};
    mk_bundle *cover = NULL;
    mk_bundle *single = NULL;
    mk_string_list *shared = NULL;
    char *cell = NULL;
    char *a = NULL;
    char *b = NULL;
    size_t failed = 99;
    bool ok = false;
    size_t i;

    check(mk_bundle_covering(descriptive, tds, 3, &cover, &failed) == MK_OK, "covering t d s");
    check(mk_bundle_get(cover, "coronal_place", &cell) == MK_OK && strcmp(cell, "alveolar") == 0, "covering coronal_place");
    mk_string_free(cell);
    check(mk_bundle_get(cover, "voice", &cell) == MK_OK && strcmp(cell, "?") == 0, "covering voice");
    mk_string_free(cell);
    check(mk_bundle_get(cover, "Manner", &cell) == MK_OK && strcmp(cell, "fricative|stop") == 0, "covering Manner");
    mk_string_free(cell);
    for (i = 0; i < 3; i++) {
        check(mk_bundle_compatible(cover, tds[i], &ok) == MK_OK && ok, "covering admits its members");
    }
    check(mk_bundle_compatible(cover, "p", &ok) == MK_OK && !ok, "covering leaves out p");
    mk_bundle_free(cover);

    /* One segment, or one repeated, covers to its own bundle. */
    check(mk_bundle_covering(descriptive, p, 1, &cover, NULL) == MK_OK, "covering p");
    check(mk_bundle_from_grapheme(descriptive, "p", &single) == MK_OK, "p");
    check(mk_bundle_to_text(cover, &a) == MK_OK && mk_bundle_to_text(single, &b) == MK_OK && strcmp(a, b) == 0, "covering p is p");
    mk_string_free(a);
    mk_bundle_free(cover);
    check(mk_bundle_covering(descriptive, p_twice, 2, &cover, NULL) == MK_OK, "covering p p");
    check(mk_bundle_to_text(cover, &a) == MK_OK && strcmp(a, b) == 0, "covering p p is p");
    mk_string_free(a);
    mk_string_free(b);
    mk_bundle_free(cover);
    mk_bundle_free(single);

    cover = (mk_bundle *)&cover;
    check(mk_bundle_covering(descriptive, tds, 0, &cover, NULL) == MK_ERR_INVALID_ARGUMENT && cover == NULL, "covering nothing");
    check(mk_bundle_covering(descriptive, with_unknown, 2, &cover, &failed) == MK_ERR_UNKNOWN_GRAPHEME && failed == 1, "covering unknown");
    failed = 99;
    check(mk_bundle_covering(descriptive, with_null, 2, &cover, &failed) == MK_ERR_INVALID_ARGUMENT && failed == 1, "covering NULL grapheme");
    check(mk_bundle_covering(descriptive, with_cluster, 2, &cover, &failed) == MK_ERR_UNSUPPORTED_MODEL, "covering cluster");
    check(mk_bundle_covering(NULL, tds, 3, &cover, NULL) == MK_ERR_INVALID_ARGUMENT, "covering NULL system");
    check(mk_bundle_covering(descriptive, NULL, 3, &cover, NULL) == MK_ERR_INVALID_ARGUMENT, "covering NULL list");
    check(mk_bundle_covering(descriptive, tds, 3, NULL, NULL) == MK_ERR_INVALID_ARGUMENT, "covering NULL out");

    check(mk_system_shared_features(descriptive, tds, 3, &shared, NULL) == MK_OK, "shared t d s");
    check(list_has(shared, "coronal_place=alveolar") && list_has(shared, "sonorant=-"), "shared values");
    for (i = 0; i < mk_string_list_size(shared); i++) {
        const char *item = mk_string_list_get(shared, i);
        check(strncmp(item, "voice=", 6) != 0 && strncmp(item, "Manner=", 7) != 0, "shared leaves out disagreement");
        check(strchr(item, '|') == NULL && strstr(item, "=0") == NULL && strstr(item, "=?") == NULL, "shared is single-valued");
    }
    mk_string_list_free(shared);
    check(mk_system_shared_features(descriptive, p, 1, &shared, NULL) == MK_OK, "shared p");
    check(list_has(shared, "voice=-") && list_has(shared, "Manner=stop") && !list_has(shared, "nasal=0"), "shared p");
    mk_string_list_free(shared);
    shared = (mk_string_list *)&shared;
    check(mk_system_shared_features(descriptive, with_unknown, 2, &shared, &failed) == MK_ERR_UNKNOWN_GRAPHEME && failed == 1 && shared == NULL, "shared unknown");
    check(mk_system_shared_features(descriptive, tds, 0, &shared, NULL) == MK_ERR_INVALID_ARGUMENT, "shared nothing");
    check(mk_system_shared_features(descriptive, tds, 3, NULL, NULL) == MK_ERR_INVALID_ARGUMENT, "shared NULL out");
}

/* Every pair of rows outside a common group differs in a column of the
 * matrix; every pair inside one has the same text or an unknown in each. */
static void check_separates(const mk_minimal_matrix *m, const char *label)
{
    size_t n = mk_minimal_matrix_segment_count(m);
    size_t cols = mk_minimal_matrix_column_count(m);
    size_t i;
    size_t j;
    size_t c;

    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n; j++) {
            bool differ = false;
            bool grouped = false;
            size_t g;

            for (c = 0; c < cols; c++) {
                const char *x = mk_minimal_matrix_cell(m, i, c);
                const char *y = mk_minimal_matrix_cell(m, j, c);
                bool unknown = !strcmp(x, "?") || !strcmp(x, "*") || !strcmp(y, "?") || !strcmp(y, "*");
                differ = differ || (!unknown && strcmp(x, y) != 0);
            }
            for (g = 0; g < mk_minimal_matrix_group_count(m); g++) {
                mk_string_list *members = NULL;
                check(mk_minimal_matrix_group(m, g, &members) == MK_OK, label);
                grouped = grouped || (list_has(members, mk_minimal_matrix_segment(m, i)) && list_has(members, mk_minimal_matrix_segment(m, j)));
                mk_string_list_free(members);
            }
            check(differ || grouped, label);
            check(!(differ && grouped), label);
        }
    }
}

static void test_minimal_matrix(const mk_registry *registry, const mk_system *descriptive, const mk_system *distinctive)
{
    const char *pbmf[] = {"p", "b", "m", "f"};
    const char *repeated[] = {"p", "p", "b"};
    const char *one[] = {"p"};
    const char *with_unknown[] = {"p", "b", "not-a-segment"};
    const char *with_null[] = {"p", NULL};
    const char *with_tone[] = {"p", "\xcb\xa5"};
    const mk_system *phoible = NULL;
    mk_string_list *inventory = NULL;
    const char *many[64];
    mk_minimal_matrix *m = NULL;
    size_t failed = 99;
    size_t n = 0;
    size_t i;

    check(mk_minimal_matrix_new(descriptive, pbmf, 4, &m, NULL) == MK_OK, "p b m f");
    check(strcmp(mk_minimal_matrix_method(m), "exact") == 0, "p b m f exact");
    check(mk_minimal_matrix_column_count(m) == 2, "p b m f: two columns");
    check(strcmp(mk_minimal_matrix_column(m, 0), "voice") == 0 && strcmp(mk_minimal_matrix_column(m, 1), "Manner") == 0, "p b m f: voice, Manner");
    check(strcmp(mk_minimal_matrix_cell(m, 2, 0), "+") == 0 && strcmp(mk_minimal_matrix_cell(m, 2, 1), "0") == 0, "m is + and 0");
    check(strcmp(mk_minimal_matrix_cell(m, 3, 1), "fricative") == 0, "f is a fricative");
    check(mk_minimal_matrix_segment_count(m) == 4 && strcmp(mk_minimal_matrix_segment(m, 3), "f") == 0, "segments in input order");
    check(mk_minimal_matrix_group_count(m) == 0, "no groups");
    check(mk_minimal_matrix_cell(m, 4, 0) == NULL && mk_minimal_matrix_cell(m, 0, 2) == NULL, "cell out of range");
    check(mk_minimal_matrix_segment(m, 4) == NULL && mk_minimal_matrix_column(m, 2) == NULL, "out of range");
    {
        mk_string_list *g = (mk_string_list *)&g;
        check(mk_minimal_matrix_group(m, 0, &g) == MK_ERR_INVALID_ARGUMENT && g == NULL, "group out of range");
    }
    mk_minimal_matrix_free(m);

    check(mk_minimal_matrix_new(distinctive, pbmf, 4, &m, NULL) == MK_OK, "distinctive p b m f");
    check(mk_minimal_matrix_column_count(m) == 3, "distinctive: three columns");
    mk_minimal_matrix_free(m);

    check(mk_minimal_matrix_new(descriptive, repeated, 3, &m, NULL) == MK_OK, "repeated");
    check(mk_minimal_matrix_segment_count(m) == 2 && strcmp(mk_minimal_matrix_segment(m, 1), "b") == 0, "repeats count once");
    check(mk_minimal_matrix_group_count(m) == 0, "p and b differ");
    mk_minimal_matrix_free(m);

    check(mk_minimal_matrix_new(descriptive, one, 1, &m, NULL) == MK_OK, "one");
    check(mk_minimal_matrix_column_count(m) == 0 && strcmp(mk_minimal_matrix_method(m), "exact") == 0, "one: no column, exact");
    mk_minimal_matrix_free(m);

    m = (mk_minimal_matrix *)&m;
    check(mk_minimal_matrix_new(descriptive, one, 0, &m, NULL) == MK_ERR_INVALID_ARGUMENT && m == NULL, "empty");
    check(mk_minimal_matrix_new(descriptive, with_unknown, 3, &m, &failed) == MK_ERR_UNKNOWN_GRAPHEME && failed == 2 && m == NULL, "unknown");
    check(mk_minimal_matrix_new(descriptive, with_null, 2, &m, &failed) == MK_ERR_INVALID_ARGUMENT && failed == 1, "NULL grapheme");
    check(mk_minimal_matrix_new(descriptive, with_tone, 2, &m, &failed) == MK_ERR_UNSUPPORTED_MODEL && failed == 1, "tone");
    check(mk_minimal_matrix_new(NULL, one, 1, &m, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL system");
    check(mk_minimal_matrix_new(descriptive, NULL, 1, &m, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL list");
    check(mk_minimal_matrix_new(descriptive, one, 1, NULL, NULL) == MK_ERR_INVALID_ARGUMENT, "NULL out");
    check(mk_minimal_matrix_method(NULL) == NULL && mk_minimal_matrix_segment_count(NULL) == 0, "NULL accessors");
    mk_minimal_matrix_free(NULL);

    /* More than the exact limit: greedy, and still separating every pair. */
    check(mk_system_inventory(descriptive, &inventory) == MK_OK, "inventory");
    for (i = 0; i < mk_string_list_size(inventory) && n < 50; i++) {
        const char *g = mk_string_list_get(inventory, i);
        if (strncmp(g, "\xc3\x98", 2) != 0) {
            many[n++] = g;
        }
    }
    check(n == 50, "fifty segments");
    check(mk_minimal_matrix_new(descriptive, many, n, &m, NULL) == MK_OK, "fifty");
    check(strcmp(mk_minimal_matrix_method(m), "greedy") == 0, "fifty: greedy");
    check(mk_minimal_matrix_segment_count(m) == 50, "fifty rows");
    check_separates(m, "fifty separated");
    mk_minimal_matrix_free(m);

    /* The fallbacks of the exact search, through the internal seam. */
    check(mki_minimal_matrix_new_limited(descriptive, many, 12, 40, 1, &m, NULL) == MK_OK, "budget 1");
    check(strcmp(mk_minimal_matrix_method(m), "greedy") == 0, "budget 1: greedy");
    check_separates(m, "budget 1 separated");
    mk_minimal_matrix_free(m);
    check(mki_minimal_matrix_new_limited(descriptive, many, 12, 3, 500000, &m, NULL) == MK_OK, "limit 3");
    check(strcmp(mk_minimal_matrix_method(m), "greedy") == 0, "limit 3: greedy");
    mk_minimal_matrix_free(m);
    check(mki_minimal_matrix_new_limited(descriptive, many, 12, 40, 500000, &m, NULL) == MK_OK, "twelve");
    check(strcmp(mk_minimal_matrix_method(m), "exact") == 0, "twelve: exact");
    check_separates(m, "twelve separated");
    mk_minimal_matrix_free(m);
    mk_string_list_free(inventory);

    /* With an unknown cell, "differs in no column" is not transitive: N and
     * R differ in anterior (0, +), and each is indistinguishable from the
     * rhotic with `?` there. Two groups, not one. */
    if (!profile_lacks_system(registry, "phoible")) {
        const char *nr[] = {"N", "\xc9\xb9\xcc\xaa\xcc\xb9\xcc\xa9", "R"};
        mk_string_list *group = NULL;

        check(mk_registry_get_system(registry, "phoible", &phoible) == MK_OK, "phoible");
        check(mk_minimal_matrix_new(phoible, nr, 3, &m, NULL) == MK_OK, "N ? R");
        check(mk_minimal_matrix_column_count(m) == 1 && strcmp(mk_minimal_matrix_column(m, 0), "anterior") == 0, "anterior");
        check(strcmp(mk_minimal_matrix_cell(m, 1, 0), "?") == 0, "unknown anterior");
        check(mk_minimal_matrix_group_count(m) == 2, "two groups");
        check(mk_minimal_matrix_group(m, 0, &group) == MK_OK && mk_string_list_size(group) == 2 && strcmp(mk_string_list_get(group, 0), "N") == 0, "group N");
        mk_string_list_free(group);
        check(mk_minimal_matrix_group(m, 1, &group) == MK_OK && mk_string_list_size(group) == 2 && strcmp(mk_string_list_get(group, 1), "R") == 0, "group R");
        mk_string_list_free(group);
        check_separates(m, "N ? R separated");
        mk_minimal_matrix_free(m);
    }
}

int main(void)
{
    mk_registry *registry = NULL;
    const mk_system *descriptive = NULL;
    const mk_system *distinctive = NULL;

    check(mk_registry_new_builtin(&registry) == MK_OK, "registry");
    check(mk_registry_get_system(registry, "descriptive", &descriptive) == MK_OK, "descriptive");
    check(mk_registry_get_system(registry, "distinctive", &distinctive) == MK_OK, "distinctive");

    test_matching(descriptive);
    test_ranking(descriptive);
    test_covering(descriptive);
    test_minimal_matrix(registry, descriptive, distinctive);

    mk_registry_free(registry);
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("queries: ok\n");
    return 0;
}
