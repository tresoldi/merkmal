/* The WebAssembly adapter compiled natively: its output is parsed by
 * JSON.parse in the demonstration, so every number it writes must be valid
 * JSON. A valued system's unknown value is NaN in a feature vector, and
 * printf writes NaN as `nan`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Defined in web/merkmal_wasm.c. */
char *merkmal_grapheme_features(const char *system_name, const char *grapheme);
char *merkmal_segment_distance(const char *system_name, const char *a, const char *b);
char *merkmal_distance_matrix(const char *system_name, const char *segments_csv);
char *merkmal_register_model(const char *model_text);
char *merkmal_reading(const char *system_name, const char *grapheme);
char *merkmal_ascii_chao_digits(const char *input);
char *merkmal_weight_presets(void);
char *merkmal_system_fingerprint(const char *system_name);
char *merkmal_sha256(const char *input);
char *merkmal_system_inventory(const char *system_name);
char *merkmal_segment_compare(
    const char *system_name,
    const char *a,
    const char *b_seg,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
);
char *merkmal_distance_matrix_ex(
    const char *system_name,
    const char *segments_csv,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
);
char *merkmal_bundle_columns(const char *system_name);
char *merkmal_bundle_from_grapheme(const char *system_name, const char *grapheme);
char *merkmal_bundle_parse(const char *system_name, const char *text);
char *merkmal_bundle_compare(
    const char *system_name,
    const char *text_a,
    const char *text_b,
    const char *node_weights
);
char *merkmal_bundle_matching(
    const char *system_name,
    const char *text,
    const char *anchors_csv
);
char *merkmal_matching(const char *system_name, const char *query, int exact);
char *merkmal_bundle_covering(const char *system_name, const char *segments_csv);
char *merkmal_shared_features(const char *system_name, const char *segments_csv);
char *merkmal_minimal_matrix(const char *system_name, const char *segments_csv);
char *merkmal_candidates_compare(
    const char *system_name,
    const char *candidates_csv,
    const char *other_csv,
    int other_is_set,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
);
char *merkmal_natural_classes(const char *system_name, const char *segments_csv);
void merkmal_free(char *text);

/* A list longer than the matrix takes is refused, not cut short, so no
 * segment is dropped without a word. */
static int check_matrix_bound(void)
{
    char csv[512];
    char *json;
    int failed = 0;
    size_t used = 0;
    int i;

    for (i = 0; i < 101; i++) {
        used += (size_t)snprintf(csv + used, sizeof(csv) - used, "%sa", i ? "," : "");
    }
    json = merkmal_distance_matrix("descriptive", csv);
    if (json == NULL || strstr(json, "\"ok\":false") == NULL ||
        strstr(json, "at most 100 segments") == NULL) {
        fprintf(stderr, "101 segments were not refused: %.120s\n", json ? json : "(null)");
        failed = 1;
    }
    merkmal_free(json);
    /* The bound itself, 100, is accepted. */
    csv[used - 2] = '\0';
    json = merkmal_distance_matrix("descriptive", csv);
    if (json == NULL || strstr(json, "\"ok\":true") == NULL) {
        fprintf(stderr, "100 segments were refused\n");
        failed = 1;
    }
    merkmal_free(json);
    return failed;
}

/* Counts the `null` entries of the vector's values array, or returns -1 if an
 * entry is neither a JSON number nor null. */
static int count_nulls(const char *json)
{
    const char *p = strstr(json, "\"values\":[");
    int nulls = 0;

    if (p == NULL) {
        return -1;
    }
    p += strlen("\"values\":[");
    while (*p != ']') {
        char *end = NULL;

        if (strncmp(p, "null", 4) == 0) {
            nulls++;
            p += 4;
        } else if ((*p >= '0' && *p <= '9') || *p == '-') {
            (void)strtod(p, &end);
            p = end;
        } else {
            return -1;
        }
        if (*p == ',') {
            p++;
        } else if (*p != ']') {
            return -1;
        }
    }
    return nulls;
}

int main(void)
{
    int failed = check_matrix_bound();
    /* Verify all workbench WASM exports natively. */
    {
        char *j;

        j = merkmal_reading("descriptive", "\xca\xa7"); /* ʧ */
        if (!j || !strstr(j, "\"ok\":true") || !strstr(j, "\"encoding\"")) {
            fprintf(stderr, "merkmal_reading failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_ascii_chao_digits("ma55");
        if (!j || !strstr(j, "\"ok\":true") || !strstr(j, "ma\xe2\x81\xb5\xe2\x81\xb5")) {
            fprintf(stderr, "merkmal_ascii_chao_digits failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_weight_presets();
        if (!j || !strstr(j, "\"ignore-tone\"")) {
            fprintf(stderr, "merkmal_weight_presets failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_system_fingerprint("descriptive");
        if (!j || !strstr(j, "\"digest\":\"")) {
            fprintf(stderr, "merkmal_system_fingerprint failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_sha256("abc");
        if (!j || !strstr(j, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")) {
            fprintf(stderr, "merkmal_sha256 failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_system_inventory("descriptive");
        if (!j || !strstr(j, "\"graphemes\":[")) {
            fprintf(stderr, "merkmal_system_inventory failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_segment_compare("descriptive", "p", "b", "flat", "joint", "", "");
        if (!j || !strstr(j, "\"dimensions_compared\":")) {
            fprintf(stderr, "merkmal_segment_compare failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_distance_matrix_ex("descriptive", "p, b, t", "", "system", "", "");
        if (!j || !strstr(j, "\"coverage\":[[")) {
            fprintf(stderr, "merkmal_distance_matrix_ex failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_columns("descriptive");
        if (!j || !strstr(j, "\"name\":\"voice\"")) {
            fprintf(stderr, "merkmal_bundle_columns failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_from_grapheme("descriptive", "p");
        if (!j || !strstr(j, "\"cells\":{")) {
            fprintf(stderr, "merkmal_bundle_from_grapheme failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_parse("descriptive", "vocoid=-;voice=-;continuant=+");
        if (!j || !strstr(j, "\"ok\":true")) {
            fprintf(stderr, "merkmal_bundle_parse failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_compare("descriptive", "vocoid=-;voice=?", "vocoid=-;voice=+", "");
        if (!j || !strstr(j, "\"minimum\":") || !strstr(j, "\"maximum\":")) {
            fprintf(stderr, "merkmal_bundle_compare failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_matching("descriptive", "vocoid=-;voice=-;continuant=+", "");
        if (!j || !strstr(j, "\"s\"")) {
            fprintf(stderr, "merkmal_bundle_matching failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        /* /p/ with voice=+ lists /b/ first: the anchor is p. */
        j = merkmal_bundle_matching("descriptive", "voice=+;labial_place=bilabial;Manner=stop", "p");
        if (!j || !strstr(j, "\"graphemes\":[\"b\"")) {
            fprintf(stderr, "merkmal_bundle_matching with an anchor failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_matching("descriptive", "", "not-a-segment");
        if (!j || !strstr(j, "\"ok\":false")) {
            fprintf(stderr, "merkmal_bundle_matching accepted an unknown anchor: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_matching("descriptive", "vocoid=-;voice=-;continuant=+", 0);
        if (!j || !strstr(j, "\"s\"") || strstr(j, "\"p\"")) {
            fprintf(stderr, "merkmal_matching failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_bundle_covering("descriptive", "t, d, s");
        if (!j || !strstr(j, "\"coronal_place\":\"alveolar\"")) {
            fprintf(stderr, "merkmal_bundle_covering failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_shared_features("descriptive", "t, d, s");
        if (!j || !strstr(j, "[\"coronal_place\",\"alveolar\"]") || strstr(j, "\"voice\"")) {
            fprintf(stderr, "merkmal_shared_features failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_minimal_matrix("descriptive", "p, b, m, f");
        if (!j || !strstr(j, "\"columns\":[\"voice\",\"Manner\"]") || !strstr(j, "\"method\":\"exact\"")) {
            fprintf(stderr, "merkmal_minimal_matrix failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_candidates_compare("descriptive", "m, n, \xc5\x8b", "p", 0, "", "", "", "");
        if (!j || !strstr(j, "\"pairs\":3")) {
            fprintf(stderr, "merkmal_candidates_compare failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);

        j = merkmal_natural_classes("descriptive", "i, u, a, e");
        if (!j || !strstr(j, "\"class_count\":") || !strstr(j, "\"similarity\":[[")) {
            fprintf(stderr, "merkmal_natural_classes failed: %s\n", j ? j : "(null)");
            failed = 1;
        }
        merkmal_free(j);
    }
    {
        char *reg_json = merkmal_register_model(
            "@validation permissive\n"
            "@modelx ignored\n"
            "@model wasm-valued\n"
            "@type valued\n"
            "@feature voice Laryngeal\n"
            "@feature coronal Coronal\n"
            "@feature labial Labial\n"
            "grapheme p voice=- coronal=- labial=+\n"
            "grapheme d voice=+ coronal=+ labial=-\n"
        );
        char *dist_json = merkmal_segment_distance("wasm-valued", "p", "d");

        if (reg_json == NULL || strstr(reg_json, "\"name\":\"wasm-valued\"") == NULL) {
            fprintf(stderr, "merkmal_register_model wrong name: %s\n", reg_json ? reg_json : "(null)");
            failed = 1;
        }
        if (dist_json == NULL || strstr(dist_json, "\"ok\":true") == NULL) {
            fprintf(stderr, "wasm valued distance failed: %s\n", dist_json ? dist_json : "(null)");
            failed = 1;
        }
        merkmal_free(reg_json);
        merkmal_free(dist_json);
    }
#ifdef MERKMAL_TEST_DATA_PROFILE_CC_BY
    /* No system in the cc-by profile has an unknown value. */
    return failed ? 1 : 77;
#else
    /* PHOIBLE leaves some dimensions of `a` unknown. */
    char *json = merkmal_grapheme_features("phoible", "a");

    if (json == NULL || strstr(json, "\"ok\":true") == NULL) {
        fprintf(stderr, "features of a in phoible: %s\n", json ? json : "(null)");
        failed = 1;
    } else if (count_nulls(json) <= 0) {
        fprintf(stderr, "vector values are not numbers and nulls: %s\n", json);
        failed = 1;
    }
    merkmal_free(json);
    return failed;
#endif
}
