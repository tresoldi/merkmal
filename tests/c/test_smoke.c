#include "merkmal.h"
#include "score_helpers.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int expect_status(mk_status actual, mk_status expected, const char *label)
{
    if (actual != expected) {
        fprintf(stderr, "%s: expected status %d, got %d\n", label, expected, actual);
        return 1;
    }
    return 0;
}

/* mk_registry_add_model_text for a C string, with an optional diagnostic. */
static mk_status test_add_model(mk_registry *registry, const char *text, char **diagnostic)
{
    return mk_registry_add_model_text(registry, text, strlen(text), NULL, diagnostic);
}

static int expect_string(const char *actual, const char *expected, const char *label)
{
    if (actual == NULL || strcmp(actual, expected) != 0) {
        fprintf(stderr, "%s: expected %s, got %s\n", label, expected, actual ? actual : "(null)");
        return 1;
    }
    return 0;
}

static int list_contains(const mk_string_list *list, const char *value)
{
    size_t i;

    for (i = 0; i < mk_string_list_size(list); i++) {
        const char *item = mk_string_list_get(list, i);
        if (item != NULL && strcmp(item, value) == 0) {
            return 1;
        }
    }
    return 0;
}

static int expect_segment(
    const mk_system *system,
    const char *grapheme,
    int expected,
    const char *label
)
{
    bool is_segment = false;
    int failed = 0;

    failed |= expect_status(mk_system_is_segment(system, grapheme, &is_segment), MK_OK, label);
    if (is_segment != expected) {
        fprintf(stderr, "%s: expected %d, got %d\n", label, expected, is_segment);
        failed = 1;
    }
    return failed;
}

static int expect_list_item(
    const mk_string_list *list,
    size_t index,
    const char *expected,
    const char *label
)
{
    if (mk_string_list_size(list) <= index) {
        fprintf(stderr, "%s: missing item %zu\n", label, index);
        return 1;
    }
    return expect_string(mk_string_list_get(list, index), expected, label);
}

/* Resolved segments score as their graphemes do, and the distance matrices
 * are the pairwise distances. `phoible` may be NULL (the cc-by profile). */
static int test_segments_and_matrices(const mk_system *descriptive, const mk_system *phoible)
{
    static const char *const graphemes[] = {"p", "b", "ai", "tʃʰ", "a³³", "ʧ", "aa", "ŋ̊"};
    enum { N = sizeof(graphemes) / sizeof(graphemes[0]) };
    mk_segment *segments[N];
    double matrix[N * N];
    double coverage[N * N];
    double rect[2 * N];
    mk_score_options options;
    mk_segment *bad = (mk_segment *)&options;
    size_t failed_index = 99;
    size_t i;
    size_t j;
    int failed = 0;

    mk_score_options_init(&options);
    options.missing = MK_MISSING_HALF;
    for (i = 0; i < N; i++) {
        segments[i] = NULL;
        failed |= expect_status(mk_segment_new(descriptive, graphemes[i], &segments[i]), MK_OK, "segment new");
    }
    if (failed) {
        return failed;
    }
    failed |= expect_status(mk_segment_new(descriptive, "@@@", &bad), MK_ERR_UNKNOWN_GRAPHEME, "segment unknown");
    failed |= bad != NULL;
    failed |= expect_status(mk_segment_new(descriptive, "<?>", &bad), MK_ERR_SOURCE_MARKER, "segment marker");
    failed |= expect_status(mk_segment_new(NULL, "p", &bad), MK_ERR_INVALID_ARGUMENT, "segment null system");
    failed |= expect_status(mk_segment_new(descriptive, NULL, &bad), MK_ERR_INVALID_ARGUMENT, "segment null grapheme");
    failed |= expect_string(mk_segment_grapheme(segments[5]), "ʧ", "segment grapheme as written");
    failed |= expect_string(mk_segment_normalized(segments[5]), "tʃ", "segment normalized");
    failed |= mk_segment_system(segments[0]) != descriptive;
    failed |= mk_segment_grapheme(NULL) != NULL || mk_segment_normalized(NULL) != NULL || mk_segment_system(NULL) != NULL;
    {
        mk_string_list *from_handle = NULL;
        mk_string_list *from_string = NULL;

        failed |= expect_status(mk_segment_features(segments[3], &from_handle), MK_OK, "segment features");
        failed |= expect_status(mk_system_grapheme_features(descriptive, "tʃʰ", &from_string), MK_OK, "grapheme features");
        failed |= mk_string_list_size(from_handle) != mk_string_list_size(from_string);
        for (i = 0; i < mk_string_list_size(from_string); i++) {
            failed |= !list_contains(from_handle, mk_string_list_get(from_string, i));
        }
        mk_string_list_free(from_handle);
        mk_string_list_free(from_string);
    }

    /* Handles and strings agree, exactly, under the default options and
     * under a policy. */
    for (i = 0; i < N; i++) {
        for (j = 0; j < N; j++) {
            mk_segment_comparison by_handle;
            mk_segment_comparison by_string;
            double d_handle = -1.0;
            double d_string = -2.0;

            mk_segment_comparison_init(&by_handle);
            mk_segment_comparison_init(&by_string);
            failed |= expect_status(mk_segment_distance(segments[i], segments[j], &options, &d_handle), MK_OK, "segment distance");
            failed |= expect_status(
                mk_system_segment_distance(descriptive, graphemes[i], graphemes[j], &options, &d_string), MK_OK, "string distance"
            );
            failed |= expect_status(mk_segment_compare(segments[i], segments[j], NULL, &by_handle), MK_OK, "segment compare");
            failed |= expect_status(
                mk_system_segment_compare(descriptive, graphemes[i], graphemes[j], NULL, &by_string), MK_OK, "string compare"
            );
            if (d_handle != d_string || memcmp(&by_handle, &by_string, sizeof(by_handle)) != 0) {
                fprintf(stderr, "handles and strings disagree on %s/%s\n", graphemes[i], graphemes[j]);
                failed = 1;
            }
        }
    }

    /* The square matrix is every pairwise distance and coverage; the
     * rectangular one the rows against the columns given. */
    failed |= expect_status(
        mk_system_distance_matrix(descriptive, graphemes, N, &options, matrix, coverage, &failed_index), MK_OK, "matrix"
    );
    failed |= expect_status(
        mk_segment_distance_matrix((const mk_segment *const *)segments, 2, (const mk_segment *const *)segments, N, &options, rect, NULL),
        MK_OK,
        "rectangular matrix"
    );
    for (i = 0; i < N; i++) {
        for (j = 0; j < N; j++) {
            mk_segment_comparison c;
            double d = -1.0;

            mk_segment_comparison_init(&c);
            mk_system_segment_distance(descriptive, graphemes[i], graphemes[j], &options, &d);
            mk_system_segment_compare(descriptive, graphemes[i], graphemes[j], &options, &c);
            if (matrix[i * N + j] != d || coverage[i * N + j] != c.coverage ||
                (i < 2 && rect[i * N + j] != d)) {
                fprintf(stderr, "matrix cell %s/%s disagrees with the pair\n", graphemes[i], graphemes[j]);
                failed = 1;
            }
        }
    }
    {
        const char *with_bad[3] = {"p", "@@@", "b"};

        failed |= expect_status(
            mk_system_distance_matrix(descriptive, with_bad, 3, NULL, matrix, NULL, &failed_index),
            MK_ERR_UNKNOWN_GRAPHEME,
            "matrix unknown grapheme"
        );
        failed |= failed_index != 1;
    }
    failed |= expect_status(mk_system_distance_matrix(descriptive, NULL, 0, NULL, NULL, NULL, NULL), MK_OK, "empty matrix");
    failed |= expect_status(mk_system_distance_matrix(descriptive, graphemes, N, NULL, NULL, NULL, NULL), MK_ERR_INVALID_ARGUMENT, "matrix null out");
    options.node_weights = "no-such-preset";
    failed |= expect_status(mk_system_distance_matrix(descriptive, graphemes, N, &options, matrix, NULL, NULL), MK_ERR_INVALID_ARGUMENT, "matrix bad preset");
    failed |= expect_status(mk_segment_distance(segments[0], segments[1], &options, &matrix[0]), MK_ERR_INVALID_ARGUMENT, "segment bad preset");

    if (phoible != NULL) {
        /* Segments of two systems are not compared; two tones of a valued
         * system are refused as a pair and NaN in a matrix. */
        const char *tones[3] = {"˥", "˩", "p"};
        mk_segment *other = NULL;
        double d = 0.0;
        mk_segment_comparison c;

        mk_segment_comparison_init(&c);
        failed |= expect_status(mk_segment_new(phoible, "p", &other), MK_OK, "phoible segment");
        failed |= expect_status(mk_segment_distance(segments[0], other, NULL, &d), MK_ERR_INVALID_ARGUMENT, "segments of two systems");
        failed |= expect_status(mk_segment_compare(segments[0], other, NULL, &c), MK_ERR_INVALID_ARGUMENT, "compare two systems");
        mk_segment_free(other);
        failed |= expect_status(mk_system_segment_distance(phoible, "˥", "˩", NULL, &d), MK_ERR_UNSUPPORTED_MODEL, "valued tones");
        failed |= expect_status(mk_system_distance_matrix(phoible, tones, 3, NULL, matrix, coverage, NULL), MK_OK, "tone matrix");
        failed |= !(isnan(matrix[1]) && isnan(matrix[3]) && isnan(coverage[1]) && matrix[0] == 0.0 && matrix[2] == 1.0);
    }
    for (i = 0; i < N; i++) {
        mk_segment_free(segments[i]);
    }
    mk_segment_free(NULL);
    if (failed) {
        fprintf(stderr, "segments and matrices: failed\n");
    }
    return failed;
}

/* Every caller-allocated struct refuses a struct_size of zero and is left
 * untouched; prepared by its _init function it is accepted. */
static int test_struct_sizes(const mk_system *descriptive)
{
    const char *vowels[3] = {"i", "u", "a"};
    mk_diagnosis diagnosis;
    mk_reading reading;
    mk_bundle_comparison bundle_cmp;
    mk_candidate_comparison candidate_cmp;
    mk_natural_class_similarity similarity;
    mk_bundle *bundle = NULL;
    mk_candidates *candidates = NULL;
    mk_natural_classes *classes = NULL;
    int failed = 0;

    memset(&diagnosis, 0, sizeof(diagnosis));
    memset(&reading, 0, sizeof(reading));
    memset(&bundle_cmp, 0, sizeof(bundle_cmp));
    memset(&candidate_cmp, 0, sizeof(candidate_cmp));
    memset(&similarity, 0, sizeof(similarity));
    diagnosis.valid_prefix_bytes = 7;
    if (mk_bundle_from_grapheme(descriptive, "p", &bundle) != MK_OK ||
        mk_candidates_new(descriptive, vowels, 3, &candidates, NULL) != MK_OK ||
        mk_natural_classes_new(descriptive, vowels, 3, &classes, NULL) != MK_OK) {
        fprintf(stderr, "struct sizes: setup\n");
        failed = 1;
    } else {
        failed |= expect_status(mk_system_diagnose(descriptive, "p", &diagnosis), MK_ERR_INVALID_ARGUMENT, "diagnosis size 0");
        failed |= diagnosis.valid_prefix_bytes != 7;
        failed |= expect_status(mk_system_reading(descriptive, "p", &reading), MK_ERR_INVALID_ARGUMENT, "reading size 0");
        failed |= expect_status(mk_bundle_compare(bundle, bundle, NULL, &bundle_cmp), MK_ERR_INVALID_ARGUMENT, "bundle cmp size 0");
        failed |= expect_status(mk_candidates_compare(candidates, candidates, NULL, &candidate_cmp), MK_ERR_INVALID_ARGUMENT, "candidate cmp size 0");
        failed |= expect_status(mk_natural_classes_similarity(classes, "i", "u", &similarity), MK_ERR_INVALID_ARGUMENT, "similarity size 0");

        mk_diagnosis_init(&diagnosis);
        mk_reading_init(&reading);
        mk_bundle_comparison_init(&bundle_cmp);
        mk_candidate_comparison_init(&candidate_cmp);
        mk_natural_class_similarity_init(&similarity);
        failed |= expect_status(mk_system_diagnose(descriptive, "p", &diagnosis), MK_OK, "diagnosis");
        failed |= expect_status(mk_system_reading(descriptive, "ʧ", &reading), MK_OK, "reading");
        failed |= expect_string(reading.read_as, "tʃ", "reading read_as");
        mk_reading_clear(&reading);
        failed |= reading.struct_size != sizeof(reading) || reading.read_as != NULL;
        /* Cleared, it is ready for another reading. */
        failed |= expect_status(mk_system_reading(descriptive, "p", &reading), MK_OK, "reading reused");
        mk_reading_clear(&reading);
        failed |= expect_status(mk_bundle_compare(bundle, bundle, NULL, &bundle_cmp), MK_OK, "bundle cmp");
        failed |= expect_status(mk_candidates_compare(candidates, candidates, NULL, &candidate_cmp), MK_OK, "candidate cmp");
        failed |= candidate_cmp.pairs != 9 || candidate_cmp.minimum != 0.0;
        failed |= expect_status(mk_natural_classes_similarity(classes, "i", "u", &similarity), MK_OK, "similarity");
        {
            mk_score_options options;

            mk_score_options_init(&options);
            options.missing = MK_MISSING_JOINT;
            failed |= expect_status(mk_bundle_compare(bundle, bundle, &options, &bundle_cmp), MK_ERR_INVALID_ARGUMENT, "bundle policy");
            options.missing = MK_MISSING_DEFAULT;
            options.node_weights = "flat";
            failed |= expect_status(mk_bundle_compare(bundle, bundle, &options, &bundle_cmp), MK_OK, "bundle weights");
        }
    }
    mk_bundle_free(bundle);
    mk_candidates_free(candidates);
    mk_natural_classes_free(classes);
    if (failed) {
        fprintf(stderr, "struct sizes: failed\n");
    }
    return failed;
}

int main(void)
{
    mk_registry *registry = NULL;
    mk_string_list *systems = NULL;
    const mk_system *descriptive = NULL;
    const mk_system *phoible = NULL;
    const mk_system *toy = NULL;
    mk_string_list *features = NULL;
    char *fingerprint_payload = NULL;
    char *fingerprint_digest = NULL;
    char *normalized = NULL;
    double distance = 0.0;
    bool is_segment = false;
    int failed = 0;

    failed |= expect_string(mk_status_string(MK_OK), "ok", "status ok");
#ifdef MERKMAL_PROJECT_VERSION
    failed |= expect_string(MK_VERSION_STRING, MERKMAL_PROJECT_VERSION, "header version is the project's");
#endif
    failed |= expect_string(mk_version_string(), MK_VERSION_STRING, "linked version is the header's");
    {
        char spelled[32];
        snprintf(spelled, sizeof spelled, "%d.%d.%d", MK_VERSION_MAJOR, MK_VERSION_MINOR, MK_VERSION_PATCH);
        failed |= expect_string(spelled, MK_VERSION_STRING, "version macros agree");
    }
#ifdef MERKMAL_TEST_DATA_PROFILE_CC_BY
    failed |= expect_string(mk_data_profile(), "cc-by", "data profile");
#else
    failed |= expect_string(mk_data_profile(), "full", "data profile");
#endif
    failed |= mk_unicode_version()[0] == '\0';
    failed |= expect_string(mk_default_system(), "descriptive", "default system");
    failed |= expect_string(mk_comparability_string(MK_CMP_OK), "ok", "cmp ok");
    failed |= expect_string(mk_comparability_string(MK_CMP_CROSS_TIER), "cross-tier", "cmp cross-tier");
    failed |= expect_string(
        mk_comparability_string(MK_CMP_NO_SHARED_DIMENSION),
        "no-shared-dimension",
        "cmp no-shared-dimension"
    );
    failed |= expect_string(
        mk_comparability_string((mk_comparability)99),
        "unknown comparability",
        "cmp unknown"
    );
    {
        mk_string_list *presets = NULL;
        char *digest = NULL;

        failed |= expect_status(mk_weight_presets(NULL), MK_ERR_INVALID_ARGUMENT, "presets null");
        failed |= expect_status(mk_weight_presets(&presets), MK_OK, "presets");
        if (mk_string_list_size(presets) == 0 || !list_contains(presets, "segmental")) {
            fprintf(stderr, "presets: missing segmental\n");
            failed = 1;
        }
        mk_string_list_free(presets);
        if (!mk_weight_preset_valid(NULL) || !mk_weight_preset_valid("segmental") ||
            mk_weight_preset_valid("no-such-preset")) {
            fprintf(stderr, "weight_preset_valid: unexpected answer\n");
            failed = 1;
        }
        failed |= expect_status(mk_sha256_hex("abc", 3, &digest), MK_OK, "sha256 abc");
        failed |= expect_string(
            digest,
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            "sha256 abc digest"
        );
        mk_string_free(digest);
        failed |= expect_status(mk_sha256_hex(NULL, 1, &digest), MK_ERR_INVALID_ARGUMENT, "sha256 null");
    }
    failed |= expect_string(
        mk_status_string(MK_ERR_UNKNOWN_GRAPHEME),
        "unknown grapheme",
        "status unknown grapheme"
    );
    failed |= expect_status(
        mk_registry_new_builtin(NULL),
        MK_ERR_INVALID_ARGUMENT,
        "registry null output"
    );
    failed |= expect_status(
        mk_string_list_new(NULL, 1, &systems),
        MK_ERR_INVALID_ARGUMENT,
        "list null items"
    );
    failed |= expect_status(
        mk_string_list_new(NULL, 0, &systems),
        MK_OK,
        "empty list"
    );
    if (mk_string_list_size(systems) != 0 || mk_string_list_get(systems, 0) != NULL) {
        fprintf(stderr, "empty list: unexpected contents\n");
        failed = 1;
    }
    mk_string_list_free(systems);
    systems = NULL;

    failed |= expect_status(mk_registry_new_builtin(&registry), MK_OK, "registry");
    {
        mk_registry *named_reg = NULL;
        const char *added_name = NULL;
        const char *tiny_model =
            "@model named_check\n"
            "@type categorical\n"
            "grapheme p consonant voiceless bilabial stop\n";

        failed |= expect_status(mk_registry_new_builtin(&named_reg), MK_OK, "named reg");
        failed |= expect_status(
            mk_registry_add_model_text(
                named_reg, tiny_model, strlen(tiny_model), &added_name, NULL
            ),
            MK_OK,
            "add_model_text_named"
        );
        failed |= expect_string(added_name, "named_check", "added model name");
        mk_registry_free(named_reg);
    }
    failed |= expect_status(mk_registry_list_systems(registry, &systems), MK_OK, "list systems");
#ifdef MERKMAL_TEST_DATA_PROFILE_CC_BY
    /* The cc-by profile carries only the CC-BY-4.0 tables. */
    if (mk_string_list_size(systems) != 2 ||
        !list_contains(systems, "descriptive") ||
        !list_contains(systems, "distinctive")) {
        fprintf(stderr, "systems: expected descriptive and distinctive only, got %zu\n", mk_string_list_size(systems));
        failed = 1;
    }
#else
    if (mk_string_list_size(systems) != 7) {
        fprintf(stderr, "systems: expected 7, got %zu\n", mk_string_list_size(systems));
        failed = 1;
    }
    if (!list_contains(systems, "descriptive") ||
        !list_contains(systems, "distinctive") ||
        !list_contains(systems, "pbase-uftc")) {
        fprintf(stderr, "systems: missing expanded built-in names\n");
        failed = 1;
    }
#endif
    mk_string_list_free(systems);

    failed |= expect_status(
        mk_registry_get_system(registry, "descriptive", &descriptive),
        MK_OK,
        "get descriptive"
    );
#ifdef MERKMAL_TEST_DATA_PROFILE_CC_BY
    failed |= expect_status(
        mk_registry_get_system(registry, "phoible", &phoible),
        MK_ERR_UNKNOWN_SYSTEM,
        "phoible is absent from the cc-by profile"
    );
    phoible = NULL;
#else
    failed |= expect_status(
        mk_registry_get_system(registry, "phoible", &phoible),
        MK_OK,
        "get phoible"
    );
#endif

    failed |= expect_status(
        mk_system_semantic_fingerprint(descriptive, &fingerprint_payload, &fingerprint_digest),
        MK_OK,
        "fingerprint descriptive"
    );
    if (fingerprint_payload == NULL ||
        strstr(fingerprint_payload, "schema=merkmal-system-fingerprint-v2\n") == NULL ||
        strstr(fingerprint_payload, "system=descriptive\n") == NULL ||
        fingerprint_digest == NULL || strlen(fingerprint_digest) != 64 ||
        strspn(fingerprint_digest, "0123456789abcdef") != 64) {
        fprintf(stderr, "fingerprint descriptive: unexpected payload or digest\n");
        failed = 1;
    }
    mk_string_free(fingerprint_payload);
    fingerprint_payload = NULL;
    mk_string_free(fingerprint_digest);
    fingerprint_digest = NULL;
    failed |= expect_status(
        mk_system_semantic_fingerprint(descriptive, NULL, &fingerprint_digest),
        MK_OK,
        "fingerprint digest only"
    );
    if (fingerprint_digest == NULL || strlen(fingerprint_digest) != 64) {
        fprintf(stderr, "fingerprint digest only: missing digest\n");
        failed = 1;
    }
    mk_string_free(fingerprint_digest);
    fingerprint_digest = NULL;
    failed |= expect_status(
        mk_system_semantic_fingerprint(NULL, &fingerprint_payload, &fingerprint_digest),
        MK_ERR_INVALID_ARGUMENT,
        "fingerprint null system"
    );
    failed |= expect_status(
        mk_system_semantic_fingerprint(descriptive, NULL, NULL),
        MK_ERR_INVALID_ARGUMENT,
        "fingerprint null outputs"
    );

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "p", &features),
        MK_OK,
        "features p"
    );
    /* Four from the inventory name, plus consonantal, obstruent and
     * non-continuant, which the generator derives because no inventory NAME
     * ever states them. */
    if (mk_string_list_size(features) != 8) {
        fprintf(stderr, "features p: expected 8, got %zu\n", mk_string_list_size(features));
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "pʰ", &features),
        MK_OK,
        "features synthesized pʰ"
    );
    if (mk_string_list_size(features) != 9) {
        fprintf(stderr, "features pʰ: expected 9, got %zu\n", mk_string_list_size(features));
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "b̥", &features),
        MK_OK,
        "features synthesized b̥"
    );
    /* Devoicing a voiced base replaces `voiced` with `devoiced` so that `b̥`
     * sits strictly between `p` and `b` rather than further from `p` than `b`. */
    if (!list_contains(features, "devoiced") ||
        list_contains(features, "voiced") ||
        list_contains(features, "voiceless")) {
        fprintf(stderr, "features b̥: expected devoiced without conflicting voiced\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "t͡ʃ", &features),
        MK_OK,
        "features normalized t͡ʃ"
    );
    /* Five from the inventory name, plus the derived class features
     * (consonantal, obstruent, non-continuant, non-anterior, distributed,
     * coronal). */
    if (mk_string_list_size(features) != 11) {
        fprintf(stderr, "features t͡ʃ: expected 11, got %zu\n", mk_string_list_size(features));
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    if (phoible != NULL) {
        failed |= expect_status(
            mk_system_grapheme_features(phoible, "b", &features),
            MK_OK,
            "features phoible b"
        );
        if (mk_string_list_size(features) != 38) {
            fprintf(stderr, "features phoible b: expected 38, got %zu\n", mk_string_list_size(features));
            failed = 1;
        }
        mk_string_list_free(features);
        features = NULL;

        failed |= expect_status(
            mk_system_grapheme_features(phoible, "bʰ", &features),
            MK_OK,
            "features synthesized phoible bʰ"
        );
        if (!list_contains(features, "periodicGlottalSource=+") ||
            !list_contains(features, "spreadGlottis=+")) {
            fprintf(stderr, "features phoible bʰ: expected preserved voice and applied aspiration\n");
            failed = 1;
        }
        mk_string_list_free(features);
        features = NULL;

        /* Valued systems refuse tone and unsupported marks with
         * MK_ERR_UNSUPPORTED_MODEL; is_segment must stay a total predicate
         * and report false rather than propagating that error. */
        failed |= expect_status(
            mk_system_is_segment(phoible, "a⁵⁵", &is_segment),
            MK_OK,
            "is segment phoible tone"
        );
        if (is_segment != 0) {
            fprintf(stderr, "is segment phoible tone: expected 0, got %d\n", is_segment);
            failed = 1;
        }
    }

    failed |= expect_status(
        mk_system_is_segment(descriptive, "not-ipa", &is_segment),
        MK_OK,
        "is segment unknown"
    );
    if (is_segment != 0) {
        fprintf(stderr, "is segment unknown: expected 0, got %d\n", is_segment);
        failed = 1;
    }

    failed |= expect_status(
        mk_system_is_segment(descriptive, "a³¹", &is_segment),
        MK_OK,
        "is segment tone vowel 31"
    );
    if (is_segment != 1) {
        fprintf(stderr, "is segment tone vowel 31: expected 1, got %d\n", is_segment);
        failed = 1;
    }

    failed |= expect_status(
        mk_system_is_segment(descriptive, "a⁵¹", &is_segment),
        MK_OK,
        "is segment tone vowel 51"
    );
    if (is_segment != 1) {
        fprintf(stderr, "is segment tone vowel 51: expected 1, got %d\n", is_segment);
        failed = 1;
    }

    failed |= expect_status(
        mk_system_is_segment(descriptive, "a³³", &is_segment),
        MK_OK,
        "is segment level tone vowel a33"
    );
    if (is_segment != 1) {
        fprintf(stderr, "is segment level tone vowel a33: expected 1, got %d\n", is_segment);
        failed = 1;
    }

    failed |= expect_status(
        mk_system_is_segment(descriptive, "ə³³", &is_segment),
        MK_OK,
        "is segment level tone vowel schwa33"
    );
    if (is_segment != 1) {
        fprintf(stderr, "is segment level tone vowel schwa33: expected 1, got %d\n", is_segment);
        failed = 1;
    }

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "a³¹", &features),
        MK_OK,
        "features tone vowel 31"
    );
    if (!list_contains(features, "vowel") ||
        !list_contains(features, "tone-onset-3") ||
        !list_contains(features, "tone-offset-1")) {
        fprintf(stderr, "features tone vowel 31: expected base vowel and ordered tone levels\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "a⁵¹", &features),
        MK_OK,
        "features tone vowel 51"
    );
    if (!list_contains(features, "vowel") ||
        !list_contains(features, "tone-onset-5") ||
        !list_contains(features, "tone-mid-3") ||
        !list_contains(features, "tone-offset-1")) {
        fprintf(stderr, "features tone vowel 51: expected base vowel and a 5-3-1 contour\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "a³³", &features),
        MK_OK,
        "features level tone vowel a33"
    );
    if (!list_contains(features, "vowel")) {
        fprintf(stderr, "features level tone vowel a33: expected base vowel features\n");
        failed = 1;
    }
    if (list_contains(features, "tone-onset-upper") ||
        list_contains(features, "tone-offset-lower")) {
        fprintf(stderr, "features level tone vowel a33: expected neutral level tone to add no tone features\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ai", &features),
        MK_OK,
        "features diphthong ai"
    );
    if (!list_contains(features, "vowel") ||
        !list_contains(features, "diphthong") ||
        !list_contains(features, "n1-open") ||
        !list_contains(features, "n2-close") ||
        !list_contains(features, "move-height-open-close")) {
        fprintf(stderr, "features diphthong ai: expected synthetic cluster features\n");
        failed = 1;
    }
    if (list_contains(features, "open") || list_contains(features, "close")) {
        fprintf(stderr, "features diphthong ai: expected no unqualified component qualities\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "aːi³³", &features),
        MK_OK,
        "features long level tone diphthong"
    );
    /* A mid level tone is a positive specification, not the absence of one. */
    if (!list_contains(features, "diphthong") ||
        !list_contains(features, "n1-long") ||
        !list_contains(features, "tone-present") ||
        !list_contains(features, "tone-onset-3") ||
        !list_contains(features, "tone-offset-3")) {
        fprintf(stderr, "features long level tone diphthong: expected n1-long and a mid level tone\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "əi³¹", &features),
        MK_OK,
        "features tone diphthong"
    );
    if (!list_contains(features, "diphthong") ||
        !list_contains(features, "n1-mid") ||
        !list_contains(features, "tone-onset-3") ||
        !list_contains(features, "tone-offset-1")) {
        fprintf(stderr, "features tone diphthong: expected cluster and ordered tone levels\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ɛï³³", &features),
        MK_OK,
        "features precomposed tone diphthong"
    );
    if (!list_contains(features, "vowel") ||
        !list_contains(features, "diphthong") ||
        !list_contains(features, "n1-open-mid") ||
        !list_contains(features, "n2-close") ||
        !list_contains(features, "n2-centralized")) {
        fprintf(stderr, "features precomposed tone diphthong: expected cluster and normalized diaeresis features\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "kɣ", &features),
        MK_OK,
        "features mixed velar affricate"
    );
    if (!list_contains(features, "consonant") ||
        !list_contains(features, "affricate") ||
        !list_contains(features, "velar") ||
        list_contains(features, "voiceless") ||
        list_contains(features, "voiced") ||
        list_contains(features, "sibilant")) {
        fprintf(stderr, "features mixed velar affricate: expected velar affricate without phonation or sibilant\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "kk", &features),
        MK_OK,
        "features geminate cluster kk"
    );
    if (!list_contains(features, "consonant-cluster") ||
        !list_contains(features, "geminate")) {
        fprintf(stderr, "features geminate cluster kk: expected geminate cluster features\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ḭ", &features),
        MK_OK,
        "features precomposed i creaky"
    );
    if (!list_contains(features, "vowel") || !list_contains(features, "creaky")) {
        fprintf(stderr, "features precomposed i creaky: expected vowel and creaky\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ṳ", &features),
        MK_OK,
        "features precomposed u breathy"
    );
    if (!list_contains(features, "vowel") || !list_contains(features, "breathy")) {
        fprintf(stderr, "features precomposed u breathy: expected vowel and breathy\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ṵː", &features),
        MK_OK,
        "features precomposed u creaky long"
    );
    if (!list_contains(features, "vowel") ||
        !list_contains(features, "creaky") ||
        !list_contains(features, "long")) {
        fprintf(stderr, "features precomposed u creaky long: expected vowel, creaky, and long\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ṽ", &features),
        MK_OK,
        "features precomposed nasalized v"
    );
    if (!list_contains(features, "consonant") ||
        !list_contains(features, "nasalized") ||
        list_contains(features, "vowel")) {
        fprintf(stderr, "features precomposed nasalized v: expected nasalized consonant, not vowel\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "ŋ̀", &features),
        MK_OK,
        "features tone syllabic sonorant"
    );
    if (!list_contains(features, "syllabic") ||
        !list_contains(features, "tone-onset-2") ||
        !list_contains(features, "tone-offset-2")) {
        fprintf(stderr, "features tone syllabic sonorant: expected syllabic and ordered tone levels\n");
        failed = 1;
    }
    mk_string_list_free(features);
    features = NULL;

    /* `<?>` is CLTS markup for a grapheme the source could not convert, not a
     * sound this library is missing. It reports as such, so a caller checking
     * transcriptions can skip the source's own gaps without also skipping
     * segments merkmal genuinely lacks. */
    failed |= expect_status(
        mk_system_grapheme_features(descriptive, "<?>", &features),
        MK_ERR_SOURCE_MARKER,
        "features source markup reports its own status"
    );
    failed |= expect_status(
        mk_system_is_segment(descriptive, "p³¹", &is_segment),
        MK_OK,
        "is segment tone consonant"
    );
    if (is_segment != 0) {
        fprintf(stderr, "is segment tone consonant: expected 0, got %d\n", is_segment);
        failed = 1;
    }
    failed |= expect_status(
        mk_system_is_segment(descriptive, "p³³", &is_segment),
        MK_OK,
        "is segment level tone consonant"
    );
    if (is_segment != 0) {
        fprintf(stderr, "is segment level tone consonant: expected 0, got %d\n", is_segment);
        failed = 1;
    }
    failed |= expect_segment(descriptive, "ai", 1, "is segment ai");
    failed |= expect_segment(descriptive, "au", 1, "is segment au");
    failed |= expect_segment(descriptive, "ei", 1, "is segment ei");
    failed |= expect_segment(descriptive, "aːi", 1, "is segment aːi");
    failed |= expect_segment(descriptive, "iau", 1, "is segment iau");
    failed |= expect_segment(descriptive, "ai³³", 1, "is segment ai³³");
    failed |= expect_segment(descriptive, "aːi³³", 1, "is segment aːi³³");
    failed |= expect_segment(descriptive, "ɐu³³", 1, "is segment ɐu³³");
    failed |= expect_segment(descriptive, "əi³¹", 1, "is segment əi³¹");
    failed |= expect_segment(descriptive, "ɛï", 1, "is segment ɛï");
    failed |= expect_segment(descriptive, "ɛï³³", 1, "is segment ɛï³³");
    failed |= expect_segment(descriptive, "ɛï³¹", 1, "is segment ɛï³¹");
    failed |= expect_segment(descriptive, "ɛï³⁵", 1, "is segment ɛï³⁵");
    failed |= expect_segment(descriptive, "ɛï⁴⁵", 1, "is segment ɛï⁴⁵");
    failed |= expect_segment(descriptive, "ɛï⁴⁵³", 1, "is segment ɛï⁴⁵³");
    failed |= expect_segment(descriptive, "ᵐb", 1, "is segment ᵐb");
    failed |= expect_segment(descriptive, "ⁿd", 1, "is segment ⁿd");
    failed |= expect_segment(descriptive, "ⁿdʳ", 1, "is segment ⁿdʳ");
    failed |= expect_segment(descriptive, "ɡb", 1, "is segment ɡb");
    failed |= expect_segment(descriptive, "gb", 1, "is segment gb");
    failed |= expect_segment(descriptive, "kp", 1, "is segment kp");
    failed |= expect_segment(descriptive, "kpʷ", 1, "is segment kpʷ");
    failed |= expect_segment(descriptive, "kx", 1, "is segment kx");
    failed |= expect_segment(descriptive, "gɣ", 1, "is segment gɣ");
    failed |= expect_segment(descriptive, "kɣ", 1, "is segment kɣ");
    failed |= expect_segment(descriptive, "tʂ", 1, "is segment tʂ");
    failed |= expect_segment(descriptive, "tʂʰ", 1, "is segment tʂʰ");
    failed |= expect_segment(descriptive, "ŋ̀", 1, "is segment ŋ̀");
    failed |= expect_segment(descriptive, "m̀", 1, "is segment m̀");
    failed |= expect_segment(descriptive, "ä", 1, "is segment ä");
    failed |= expect_segment(descriptive, "ă", 1, "is segment ă");
    failed |= expect_segment(descriptive, "ç", 1, "is segment ç");
    failed |= expect_segment(descriptive, "ḭ", 1, "is segment ḭ");
    failed |= expect_segment(descriptive, "ṳ", 1, "is segment ṳ");
    failed |= expect_segment(descriptive, "ṵ", 1, "is segment ṵ");
    failed |= expect_segment(descriptive, "ṵː", 1, "is segment ṵː");
    failed |= expect_segment(descriptive, "ṽ", 1, "is segment ṽ");
    failed |= expect_segment(descriptive, "ñ", 1, "is segment ñ");
    failed |= expect_segment(descriptive, "ń", 1, "is segment ń");
    failed |= expect_segment(descriptive, "ỹ", 1, "is segment ỹ");
    failed |= expect_segment(descriptive, "kw", 1, "is segment kw");
    failed |= expect_segment(descriptive, "gw", 1, "is segment gw");
    failed |= expect_segment(descriptive, "ŋg", 1, "is segment ŋg");
    failed |= expect_segment(descriptive, "kk", 1, "is segment kk");
    failed |= expect_segment(descriptive, "ll", 1, "is segment ll");
    failed |= expect_segment(descriptive, "tt", 1, "is segment tt");
    failed |= expect_segment(descriptive, "nn", 1, "is segment nn");
    failed |= expect_segment(descriptive, "pp", 1, "is segment pp");
    failed |= expect_segment(descriptive, "<?>", 0, "is segment markup question");
    failed |= expect_segment(descriptive, "<<->>", 0, "is segment markup deletion");
    failed |= expect_segment(descriptive, "<<[>>", 0, "is segment markup left bracket");
    failed |= expect_segment(descriptive, "→", 0, "is segment arrow");
    failed |= expect_segment(descriptive, "+", 0, "is segment plus markup");
    failed |= expect_segment(descriptive, "∼", 0, "is segment tilde markup");
    failed |= expect_segment(descriptive, "<<]>>", 0, "is segment markup right bracket");
    failed |= expect_segment(descriptive, "<<~>>", 0, "is segment markup tilde");
    failed |= expect_segment(descriptive, "<</>>", 0, "is segment markup slash");
    failed |= expect_segment(descriptive, "<<.>>", 0, "is segment markup dot");
    failed |= expect_segment(descriptive, "_", 0, "is segment underscore control");
    failed |= expect_segment(descriptive, "S", 0, "is segment S annotation");
    failed |= expect_segment(descriptive, "T", 0, "is segment T annotation");
    /* Bare tone tokens are segments. CLTS writes tone as its own segment
     * -- "t o ³³" -- which is the form the field's CLDF wordlists use, so
     * rejecting it would leave Lexibank datasets unreadable. The slash forms
     * resolve because normalization takes the BIPA side of "source/BIPA". */
    failed |= expect_segment(descriptive, "¹/¹", 1, "is segment slash tone 11");
    failed |= expect_segment(descriptive, "³/¹", 1, "is segment slash tone 31");
    failed |= expect_segment(descriptive, "³¹", 1, "is segment bare tone 31");
    failed |= expect_segment(descriptive, "³⁵", 1, "is segment bare tone 35");
    failed |= expect_segment(descriptive, "⁵⁵", 1, "is segment bare tone 55");
    failed |= expect_segment(descriptive, "⁰", 1, "is segment neutral tone");
    failed |= expect_segment(descriptive, "˥˩", 1, "is segment tone letters");
    /* Rejected: a run too long to be a contour, and neutral tone mixed
     * with a pitch level, which is not a spelling this grammar reads. */
    failed |= expect_segment(descriptive, "¹²³⁴", 0, "is segment overlong tone run");
    failed |= expect_segment(descriptive, "⁰³", 0, "is segment neutral plus level");
    /* Guards against rejecting "mb" and "nd" while accepting "mp" and "nt",
     * and against rejecting the precomposed tone vowels while accepting their
     * canonically equivalent NFD spellings. */
    failed |= expect_segment(descriptive, "mb", 1, "is segment bare mb");
    failed |= expect_segment(descriptive, "nd", 1, "is segment bare nd");
    failed |= expect_segment(descriptive, "ě", 1, "is segment precomposed e caron");
    failed |= expect_segment(descriptive, "ǎ", 1, "is segment precomposed a caron");
    failed |= expect_segment(descriptive, "ý", 1, "is segment precomposed y acute");

    failed |= expect_status(
        mk_system_segment_distance(descriptive, "p", "b", NULL, &distance),
        MK_OK,
        "distance p b"
    );
    if (!(distance > 0.0 && distance < 1.0)) {
        fprintf(stderr, "distance p b: expected intermediate value, got %.10f\n", distance);
        failed = 1;
    }

    failed |= expect_status(
        mk_system_segment_distance(descriptive, "p", "not-ipa", NULL, &distance),
        MK_ERR_UNKNOWN_GRAPHEME,
        "distance unknown"
    );

    failed |= expect_status(
        mk_system_segment_distance(descriptive, "ai", "ai", NULL, &distance),
        MK_OK,
        "distance ai ai"
    );
    if (distance != 0.0) {
        fprintf(stderr, "distance ai ai: expected 0.0, got %.10f\n", distance);
        failed = 1;
    }
    {
        double ai_a = 0.0;
        double ai_i = 0.0;
        failed |= expect_status(
            mk_system_segment_distance(descriptive, "ai", "a", NULL, &ai_a),
            MK_OK,
            "distance ai a"
        );
        failed |= expect_status(
            mk_system_segment_distance(descriptive, "ai", "i", NULL, &ai_i),
            MK_OK,
            "distance ai i"
        );
        if (!(ai_a < ai_i)) {
            fprintf(stderr, "distance ai endpoint weighting: expected ai~a < ai~i, got %.10f %.10f\n", ai_a, ai_i);
            failed = 1;
        }
    }
    failed |= expect_status(
        mk_system_segment_distance(descriptive, "ai", "au", NULL, &distance),
        MK_OK,
        "distance ai au"
    );
    if (!(distance > 0.0 && distance < 1.0)) {
        fprintf(stderr, "distance ai au: expected finite nonzero normalized value, got %.10f\n", distance);
        failed = 1;
    }
    failed |= expect_status(
        mk_system_segment_distance(descriptive, "ai³³", "aːi³³", NULL, &distance),
        MK_OK,
        "distance tone clusters"
    );

    /* Node-weight presets, reached through the scoring seam, so every preset
     * is verified from C and not only from Python. */
    {
        static const char *const presets[] = {
            "flat", "segmental", "ignore-tone", "ignore-length",
            "ignore-secondary", "ignore-prosodic", "tone-heavy", "tone-only", "balanced"
        };
        size_t i;
        double toned = 0.0;
        double untoned = 0.0;

        for (i = 0; i < sizeof(presets) / sizeof(presets[0]); i++) {
            double value = -1.0;
            failed |= expect_status(
                test_distance_weights(
                    descriptive, "p", "b", presets[i], &value
                ),
                MK_OK,
                presets[i]
            );
            if (!(value >= 0.0 && value <= 1.0)) {
                fprintf(stderr, "preset %s: expected a normalized value, got %.10f\n", presets[i], value);
                failed = 1;
            }
        }

        /* ignore-tone zeroes the Tonal node, so two tones of one vowel collapse. */
        failed |= expect_status(
            test_distance_weights(
                descriptive, "a¹¹", "a⁵⁵", NULL, &toned
            ),
            MK_OK,
            "distance a11 a55"
        );
        failed |= expect_status(
            test_distance_weights(
                descriptive, "a¹¹", "a⁵⁵", "ignore-tone", &untoned
            ),
            MK_OK,
            "distance a11 a55 ignore-tone"
        );
        if (!(toned > 0.0) || untoned != 0.0) {
            fprintf(stderr, "ignore-tone: expected %.10f > 0 and 0.0, got %.10f and %.10f\n", toned, toned, untoned);
            failed = 1;
        }

        /* An unknown preset is MK_ERR_INVALID_ARGUMENT on every scoring path.
         * Guards against the cluster path composing its components' fallback
         * values into a plausible number and reporting MK_OK. */
        distance = -1.0;
        failed |= expect_status(
            test_distance_weights(
                descriptive, "p", "b", "no-such-preset", &distance
            ),
            MK_ERR_INVALID_ARGUMENT,
            "unknown preset categorical"
        );
        distance = -1.0;
        failed |= expect_status(
            test_distance_weights(
                descriptive, "ai", "au", "no-such-preset", &distance
            ),
            MK_ERR_INVALID_ARGUMENT,
            "unknown preset cluster"
        );
        distance = -1.0;
        if (phoible != NULL) {
            failed |= expect_status(
                test_distance_weights(
                    phoible, "p", "b", "no-such-preset", &distance
                ),
                MK_ERR_INVALID_ARGUMENT,
                "unknown preset valued"
            );
        }
    }

    /* A valued system reaches the same seam. */
    if (phoible != NULL) {
        failed |= expect_status(
            test_distance_weights(phoible, "p", "b", "flat", &distance),
            MK_OK,
            "distance phoible p b flat"
        );
        if (!(distance > 0.0 && distance < 1.0)) {
            fprintf(stderr, "distance phoible p b flat: expected intermediate value, got %.10f\n", distance);
            failed = 1;
        }
    }

    failed |= expect_status(mk_normalize_grapheme("g", &normalized), MK_OK, "normalize g");
    failed |= expect_string(normalized, "ɡ", "normalize g");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("sh/ʃ", &normalized), MK_OK, "normalize slash");
    failed |= expect_string(normalized, "ʃ", "normalize slash");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ã", &normalized), MK_OK, "normalize nfd nasal");
    failed |= expect_string(normalized, "ã", "normalize nfd nasal");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ü", &normalized), MK_OK, "normalize u diaeresis");
    failed |= expect_string(normalized, "ü", "normalize u diaeresis");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ï", &normalized), MK_OK, "normalize i diaeresis");
    failed |= expect_string(normalized, "ï", "normalize i diaeresis");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ḭ", &normalized), MK_OK, "normalize i creaky");
    failed |= expect_string(normalized, "ḭ", "normalize i creaky");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ṳ", &normalized), MK_OK, "normalize u breathy");
    failed |= expect_string(normalized, "ṳ", "normalize u breathy");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ṵ", &normalized), MK_OK, "normalize u creaky");
    failed |= expect_string(normalized, "ṵ", "normalize u creaky");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ṽ", &normalized), MK_OK, "normalize v nasalized");
    failed |= expect_string(normalized, "ṽ", "normalize v nasalized");
    mk_string_free(normalized);
    normalized = NULL;

    failed |= expect_status(mk_normalize_grapheme("ˈ", &normalized), MK_OK, "normalize bare stress");
    failed |= expect_string(normalized, "", "normalize bare stress");
    mk_string_free(normalized);
    normalized = NULL;

    {
        mk_string_list *segments = NULL;
        failed |= expect_status(mk_tokenize_ipa("tʰoŋ⁵⁵", &segments), MK_OK, "segment ipa");
        if (mk_string_list_size(segments) != 4) {
            fprintf(stderr, "segment ipa: expected 4, got %zu\n", mk_string_list_size(segments));
            failed = 1;
        }
        failed |= expect_string(mk_string_list_get(segments, 0), "tʰ", "segment 0");
        failed |= expect_string(mk_string_list_get(segments, 3), "⁵⁵", "segment 3");
        mk_string_list_free(segments);
    }

    {
        mk_string_list *segments = NULL;
        failed |= expect_status(mk_tokenize_ipa("ⁿda", &segments), MK_OK, "segment prenasalized");
        if (mk_string_list_size(segments) != 2) {
            fprintf(stderr, "segment prenasalized: expected 2, got %zu\n", mk_string_list_size(segments));
            failed = 1;
        }
        failed |= expect_list_item(segments, 0, "ⁿd", "segment prenasalized 0");
        failed |= expect_list_item(segments, 1, "a", "segment prenasalized 1");
        mk_string_list_free(segments);
    }

    {
        mk_string_list *segments = NULL;
        failed |= expect_status(mk_tokenize_ipa("n̥a", &segments), MK_OK, "segment combining");
        if (mk_string_list_size(segments) != 2) {
            fprintf(stderr, "segment combining: expected 2, got %zu\n", mk_string_list_size(segments));
            failed = 1;
        }
        failed |= expect_list_item(segments, 0, "n̥", "segment combining 0");
        failed |= expect_list_item(segments, 1, "a", "segment combining 1");
        mk_string_list_free(segments);
    }

    {
        mk_string_list *segments = NULL;
        failed |= expect_status(mk_tokenize_ipa_merged("tʰo³¹pan¹³", &segments), MK_OK, "segment merged tones");
        if (mk_string_list_size(segments) != 5) {
            fprintf(stderr, "segment merged tones: expected 5, got %zu\n", mk_string_list_size(segments));
            failed = 1;
        }
        failed |= expect_list_item(segments, 1, "o³¹", "segment merged tones 1");
        failed |= expect_list_item(segments, 3, "a¹³", "segment merged tones 3");
        mk_string_list_free(segments);
    }

    {
        mk_string_list *segments = NULL;
        failed |= expect_status(mk_tokenize_ipa_merged("k+a⁰", &segments), MK_OK, "segment zero tone");
        /* The neutral tone is kept as a token of its own, not attached. */
        if (mk_string_list_size(segments) != 4) {
            fprintf(stderr, "segment zero tone: expected 4, got %zu\n", mk_string_list_size(segments));
            failed = 1;
        }
        failed |= expect_list_item(segments, 1, "+", "segment zero tone boundary");
        failed |= expect_list_item(segments, 2, "a", "segment zero tone nucleus");
        failed |= expect_list_item(segments, 3, "⁰", "segment zero tone kept");
        mk_string_list_free(segments);
    }

    {
        /* IPA tone letters are Chao digits written differently and must survive
         * merging. Guards against the merge step failing to decode a run of
         * them, judging it all-zero and dropping it, so that "a˥" comes back as
         * a toneless "a". */
        mk_string_list *segments = NULL;
        double letters = 0.0;
        double digits = 0.0;

        failed |= expect_status(mk_tokenize_ipa_merged("ka˥ba˧", &segments), MK_OK, "segment tone letters");
        if (mk_string_list_size(segments) != 4) {
            fprintf(stderr, "segment tone letters: expected 4, got %zu\n", mk_string_list_size(segments));
            failed = 1;
        }
        failed |= expect_list_item(segments, 1, "a˥", "segment tone letter kept");
        failed |= expect_list_item(segments, 3, "a˧", "segment tone letter kept 3");
        mk_string_list_free(segments);

        /* And the two notations must score the same, since they say the same
         * thing: level 1 against level 5. */
        failed |= expect_status(
            mk_system_segment_distance(descriptive, "a˩", "a˥", NULL, &letters),
            MK_OK,
            "distance tone letters"
        );
        failed |= expect_status(
            mk_system_segment_distance(descriptive, "a¹¹", "a⁵⁵", NULL, &digits),
            MK_OK,
            "distance tone digits"
        );
        if (letters != digits || !(letters > 0.0)) {
            fprintf(stderr, "tone notations disagree: letters %.10f, digits %.10f\n", letters, digits);
            failed = 1;
        }
    }

    {
        /* mk_split_tone undoes the merge, so a consumer that models tone as a
         * separate dimension does not have to reparse Chao digits itself. */
        char *base = NULL;
        char *tone = NULL;

        failed |= expect_status(mk_split_tone("a¹³", &base, &tone), MK_OK, "split tone");
        if (base == NULL || strcmp(base, "a") != 0) {
            fprintf(stderr, "split tone: expected base \"a\", got \"%s\"\n", base ? base : "(null)");
            failed = 1;
        }
        if (tone == NULL || strcmp(tone, "¹³") != 0) {
            fprintf(stderr, "split tone: expected tone \"¹³\", got \"%s\"\n", tone ? tone : "(null)");
            failed = 1;
        }
        mk_string_free(base);
        mk_string_free(tone);
        base = NULL;
        tone = NULL;

        /* An untoned segment is returned whole, with no tone. Not an error. */
        failed |= expect_status(mk_split_tone("kʰ", &base, &tone), MK_OK, "split untoned");
        if (base == NULL || strcmp(base, "kʰ") != 0) {
            fprintf(stderr, "split untoned: expected base \"kʰ\", got \"%s\"\n", base ? base : "(null)");
            failed = 1;
        }
        if (tone != NULL) {
            fprintf(stderr, "split untoned: expected no tone, got \"%s\"\n", tone);
            failed = 1;
        }
        mk_string_free(base);
        base = NULL;

        /* Splitting every merged segment round-trips the whole word. */
        /* The split is orthographic and does not read the run. Four digits are
         * not a contour this library accepts -- the recognizer rejects the
         * whole token -- but splitting it is a question about spelling, the
         * same separation mk_tokenize_ipa keeps when it splits "tʃa" into three
         * tokens that the descriptive system would have read as two. Asserted
         * so the documented split of responsibilities cannot drift into a
         * silent validation nobody asked this function for. */
        failed |= expect_status(
            mk_split_tone("a¹²³⁴", &base, &tone), MK_OK, "split does not validate the run"
        );
        if (base == NULL || strcmp(base, "a") != 0 ||
            tone == NULL || strcmp(tone, "¹²³⁴") != 0) {
            fprintf(stderr, "split tone 4-digit: got base \"%s\" tone \"%s\"\n", base ? base : "(null)", tone ? tone : "(null)");
            failed = 1;
        }
        mk_string_free(base);
        mk_string_free(tone);
        base = NULL;
        tone = NULL;
        /* And the recognizer is where that token is refused. */
        failed |= expect_segment(descriptive, "a¹²³⁴", 0, "the recognizer rejects the run");

        failed |= expect_status(mk_split_tone("o³¹", &base, &tone), MK_OK, "split tone 2");
        if (base == NULL || strcmp(base, "o") != 0 || tone == NULL || strcmp(tone, "³¹") != 0) {
            fprintf(stderr, "split tone 2: got base \"%s\" tone \"%s\"\n", base ? base : "(null)", tone ? tone : "(null)");
            failed = 1;
        }
        mk_string_free(base);
        mk_string_free(tone);
        base = NULL;
        tone = NULL;

        /* A standalone tone cluster is not a segment, and splitting one is an
         * error rather than an empty base. */
        failed |= expect_status(
            mk_split_tone("³¹", &base, &tone),
            MK_ERR_UNKNOWN_GRAPHEME,
            "split standalone tone"
        );
        if (base != NULL || tone != NULL) {
            fprintf(stderr, "split standalone tone: expected no outputs on error\n");
            failed = 1;
        }

        /* A leading run is the tone too: the resolver reads `˥˩a` as `a˥˩`. */
        failed |= expect_status(mk_split_tone("˥˩a", &base, &tone), MK_OK, "split leading tone");
        if (base == NULL || strcmp(base, "a") != 0 || tone == NULL || strcmp(tone, "˥˩") != 0) {
            fprintf(stderr, "split leading tone: got base \"%s\" tone \"%s\"\n", base ? base : "(null)", tone ? tone : "(null)");
            failed = 1;
        }
        mk_string_free(base);
        mk_string_free(tone);
        base = NULL;
        tone = NULL;

        /* Digits that are not one run at an edge are not the segment's tone,
         * and the empty string is not a segment. Nothing is returned. */
        {
            static const char *const not_one_tone[] = {"a˥b", "a˥a", "˥a˩", "a¹b²"};
            size_t k;

            for (k = 0; k < sizeof(not_one_tone) / sizeof(not_one_tone[0]); k++) {
                failed |= expect_status(
                    mk_split_tone(not_one_tone[k], &base, &tone), MK_ERR_PARSE, not_one_tone[k]
                );
                if (base != NULL || tone != NULL) {
                    fprintf(stderr, "split %s: expected no outputs on error\n", not_one_tone[k]);
                    failed = 1;
                }
            }
        }
        failed |= expect_status(mk_split_tone("", &base, &tone), MK_ERR_UNKNOWN_GRAPHEME, "split empty");

        failed |= expect_status(mk_split_tone(NULL, &base, &tone), MK_ERR_INVALID_ARGUMENT, "split null");
    }

    failed |= expect_status(
        test_add_model(
            registry,
            "@model toy\n"
            "@type categorical\n"
            "@geometry merkmal-default\n"
            "feature consonant major\n"
            "grapheme X consonant voiceless bilabial stop\n"
            "grapheme Y vowel open front unrounded\n",
            NULL
        ),
        MK_OK,
        "add runtime model"
    );
    failed |= expect_status(mk_registry_get_system(registry, "toy", &toy), MK_OK, "get runtime model");

    /* System identity. The kind matters to a caller because coverage means different things by it:
     * a valued system's is a real fraction, a categorical one's is 1.0 for any
     * pair that reaches a scored dimension.
     *
     * The two returns have different lifetimes behind identical signatures. The
     * name is registry-owned storage, so it stays valid as long as the registry
     * and, for a runtime model, is the text the caller supplied. The kind is a
     * static string. Nothing in the type says which; this is where it is
     * checked. */
    {
        const mk_system *valued = NULL;
        const char *name = NULL;
        const char *kind = NULL;

        failed |= expect_status(mk_system_name(toy, &name), MK_OK, "runtime system name");
        if (name == NULL || strcmp(name, "toy") != 0) {
            printf("FAIL: runtime system name is \"%s\"\n", name ? name : "(null)");
            failed = 1;
        }
        failed |= expect_status(mk_system_kind(toy, &kind), MK_OK, "runtime system kind");
        if (kind == NULL || strcmp(kind, "categorical") != 0) {
            printf("FAIL: runtime model is a %s system\n", kind ? kind : "(null)");
            failed = 1;
        }

        failed |= expect_status(mk_system_name(descriptive, &name), MK_OK, "builtin system name");
        if (name == NULL || strcmp(name, "descriptive") != 0) {
            printf("FAIL: builtin system name is \"%s\"\n", name ? name : "(null)");
            failed = 1;
        }

        /* The one pair where the kinds differ, which is the distinction the
         * function exists to report. */
        if (phoible != NULL) {
            failed |= expect_status(
                mk_registry_get_system(registry, "phoible", &valued), MK_OK, "get phoible"
            );
            failed |= expect_status(mk_system_kind(valued, &kind), MK_OK, "valued system kind");
            if (kind == NULL || strcmp(kind, "valued") != 0) {
                printf("FAIL: phoible is a %s system\n", kind ? kind : "(null)");
                failed = 1;
            }
        }

        failed |= expect_status(
            mk_system_name(NULL, &name), MK_ERR_INVALID_ARGUMENT, "name of no system"
        );
        failed |= expect_status(
            mk_system_kind(toy, NULL), MK_ERR_INVALID_ARGUMENT, "kind into no out-param"
        );
    }

    /* A name already in the registry is refused rather than appended.
     * mk_registry_get_system returns the first match, so a second `toy`
     * installed with MK_OK would be unreachable for the rest of the registry's
     * life -- the caller told it worked, every query answered from the first
     * one. The compiled-in names are held to the same rule. */
    {
        char *why = NULL;

        failed |= expect_status(
            test_add_model(
                registry,
                "@model toy\n"
                "@type categorical\n"
                "@geometry merkmal-default\n"
                "grapheme Z consonant voiced velar stop\n",
                NULL
            ),
            MK_ERR_DUPLICATE_SYSTEM,
            "duplicate runtime model name"
        );
        failed |= expect_status(
            test_add_model(
                registry,
                "@model descriptive\n"
                "@type categorical\n"
                "@geometry merkmal-default\n"
                "grapheme Z consonant voiced velar stop\n",
                &why
            ),
            MK_ERR_DUPLICATE_SYSTEM,
            "runtime model may not shadow a compiled-in name"
        );
        if (why == NULL || strstr(why, "descriptive") == NULL) {
            printf("FAIL: duplicate diagnostic did not name the system\n");
            failed = 1;
        }
        mk_string_free(why);
        /* Refused before anything was installed, so the grapheme the rejected
         * models declared is nowhere and the first `toy` is untouched. */
        failed |= expect_segment(toy, "Z", 0, "rejected duplicate installed nothing");
        failed |= expect_segment(toy, "X", 1, "the first model is untouched");
    }
    /* A system pointer remains valid when the registry grows. */
    failed |= expect_segment(descriptive, "p", 1, "system pointer after registry growth");
    failed |= expect_status(mk_system_grapheme_features(toy, "X", &features), MK_OK, "features runtime X");
    /* The four labels the row writes, and the four class and articulator
     * labels a compiled row with them carries. */
    if (mk_string_list_size(features) != 8) {
        fprintf(stderr, "features runtime X: expected 8, got %zu\n", mk_string_list_size(features));
        failed = 1;
    } else {
        static const char *const derived[] = {"consonantal", "obstruent", "non-continuant", "labial"};
        size_t d;

        for (d = 0; d < sizeof(derived) / sizeof(derived[0]); d++) {
            size_t k;
            int found = 0;

            for (k = 0; k < mk_string_list_size(features); k++) {
                found |= strcmp(mk_string_list_get(features, k), derived[d]) == 0;
            }
            if (!found) {
                fprintf(stderr, "features runtime X: no derived label %s\n", derived[d]);
                failed = 1;
            }
        }
    }
    mk_string_list_free(features);
    features = NULL;
    failed |= expect_status(mk_system_segment_distance(toy, "X", "Y", NULL, &distance), MK_OK, "distance runtime");
    if (!(distance > 0.0 && distance <= 1.0)) {
        fprintf(stderr, "distance runtime: expected positive finite value, got %.10f\n", distance);
        failed = 1;
    }
    failed |= expect_status(
        mk_system_semantic_fingerprint(toy, &fingerprint_payload, &fingerprint_digest),
        MK_OK,
        "fingerprint runtime"
    );
    if (fingerprint_payload == NULL ||
        strstr(fingerprint_payload, "model_version=runtime-model-v1\n") == NULL ||
        fingerprint_digest == NULL || strlen(fingerprint_digest) != 64) {
        fprintf(stderr, "fingerprint runtime: unexpected payload or digest\n");
        failed = 1;
    }
    mk_string_free(fingerprint_payload);
    fingerprint_payload = NULL;
    mk_string_free(fingerprint_digest);
    fingerprint_digest = NULL;

    {
        /* A runtime model's graphemes are lookup keys, so they go through the
         * same normalization a query does. Guards against a row written with
         * a precomposed "ã" being unreachable: a key left composed while every
         * query is decomposed matches neither spelling. Both must resolve, and
         * so must the ligature the source conventions fold. */
        const mk_system *composed = NULL;

        failed |= expect_status(
            test_add_model(
                registry,
                "@model precomposed\n"
                "@type categorical\n"
                "@validation permissive\n"
                "grapheme ã vowel open front unrounded nasalized\n"
                "grapheme ʧ consonant voiceless post-alveolar affricate\n",
                NULL
            ),
            MK_OK,
            "add precomposed model"
        );
        failed |= expect_status(
            mk_registry_get_system(registry, "precomposed", &composed),
            MK_OK,
            "get precomposed model"
        );
        failed |= expect_segment(composed, "ã", 1, "precomposed key, precomposed query");
        failed |= expect_segment(composed, "ã", 1, "precomposed key, decomposed query");
        failed |= expect_segment(composed, "ʧ", 1, "ligature key, ligature query");
        failed |= expect_segment(composed, "tʃ", 1, "ligature key, expanded query");
    }

    /* Runtime `@type valued` models: declared `@feature` columns, coverage,
     * vectors, bundles and fingerprints. (Learned mark effects on runtime rows
     * are covered by the Python tests.) */
    {
        const mk_system *vsys = NULL;
        const char *vkind = NULL;
        mk_bundle *bp = NULL;
        mk_bundle *bb = NULL;
        mk_bundle_comparison bcmp;
        double vscore = 0.0;
        double vcov = 0.0;
        mk_comparability vwhy = MK_CMP_OK;
        double vec[8];
        size_t written = 0;
        char *vfp_a = NULL;
        char *vfp_b = NULL;

        mk_bundle_comparison_init(&bcmp);
        failed |= expect_status(
            test_add_model(
                registry,
                "@format_version 1\n"
                "@model mini-valued\n"
                "@type valued\n"
                "@geometry merkmal-default\n"
                "@feature syllabic Root\n"
                "@feature voice Laryngeal\n"
                "@feature spreadGlottis Laryngeal\n"
                "@feature labial Labial\n"
                "grapheme p syllabic=- voice=- spreadGlottis=- labial=+\n"
                "grapheme b syllabic=- voice=+ spreadGlottis=- labial=+\n"
                "grapheme t syllabic=- voice=- spreadGlottis=- labial=-\n"
                "grapheme k syllabic=- voice=- spreadGlottis=- labial=0\n"
                "grapheme pʰ syllabic=- voice=- spreadGlottis=+ labial=+\n"
                "grapheme tʰ syllabic=- voice=- spreadGlottis=+ labial=-\n"
                "grapheme kʰ syllabic=- voice=- spreadGlottis=+ labial=0\n"
                "grapheme bʰ syllabic=- voice=+ spreadGlottis=+ labial=+\n",
                NULL
            ),
            MK_OK,
            "add runtime valued model"
        );
        failed |= expect_status(
            mk_registry_get_system(registry, "mini-valued", &vsys),
            MK_OK,
            "get runtime valued model"
        );
        failed |= expect_status(mk_system_kind(vsys, &vkind), MK_OK, "runtime valued kind");
        failed |= expect_string(vkind, "valued", "runtime valued kind name");

        failed |= expect_status(
            test_distance_ex(vsys, "p", "b", NULL, &vscore, &vcov, &vwhy),
            MK_OK,
            "runtime valued p vs b"
        );
        if (!(vscore > 0.0 && fabs(vcov - 1.0) < 1e-12 && vwhy == MK_CMP_OK)) {
            fprintf(stderr, "runtime valued p vs b unexpected score=%g cov=%g\n", vscore, vcov);
            failed = 1;
        }

        failed |= expect_status(
            mk_system_feature_vector(vsys, "p", vec, 8, &written),
            MK_OK,
            "runtime valued vector"
        );
        if (written != 4) {
            fprintf(stderr, "runtime valued vector width expected 4, got %zu\n", written);
            failed = 1;
        }

        failed |= expect_status(mk_bundle_from_grapheme(vsys, "p", &bp), MK_OK, "valued bundle p");
        failed |= expect_status(mk_bundle_from_grapheme(vsys, "b", &bb), MK_OK, "valued bundle b");
        failed |= expect_status(mk_bundle_compare(bp, bb, NULL, &bcmp), MK_OK, "valued bundle compare");
        if (fabs(bcmp.distance - vscore) > 1e-12) {
            fprintf(stderr, "valued bundle compare disagreed with distance\n");
            failed = 1;
        }
        mk_bundle_free(bp);
        mk_bundle_free(bb);

        /* Changing a feature's geometry node changes the fingerprint. */
        failed |= expect_status(
            test_add_model(
                registry,
                "@model mini-valued-renoded\n"
                "@type valued\n"
                "@feature syllabic Root\n"
                "@feature voice Root\n"
                "@feature spreadGlottis Laryngeal\n"
                "@feature labial Labial\n"
                "grapheme p syllabic=- voice=- spreadGlottis=- labial=+\n"
                "grapheme b syllabic=- voice=+ spreadGlottis=- labial=+\n"
                "grapheme t syllabic=- voice=- spreadGlottis=- labial=-\n"
                "grapheme k syllabic=- voice=- spreadGlottis=- labial=0\n"
                "grapheme pʰ syllabic=- voice=- spreadGlottis=+ labial=+\n"
                "grapheme tʰ syllabic=- voice=- spreadGlottis=+ labial=-\n"
                "grapheme kʰ syllabic=- voice=- spreadGlottis=+ labial=0\n"
                "grapheme bʰ syllabic=- voice=+ spreadGlottis=+ labial=+\n",
                NULL
            ),
            MK_OK,
            "add renoded valued model"
        );
        {
            const mk_system *vsys2 = NULL;
            failed |= expect_status(
                mk_registry_get_system(registry, "mini-valued-renoded", &vsys2),
                MK_OK,
                "get renoded valued model"
            );
            failed |= expect_status(
                mk_system_semantic_fingerprint(vsys, NULL, &vfp_a), MK_OK, "vfp a"
            );
            failed |= expect_status(
                mk_system_semantic_fingerprint(vsys2, NULL, &vfp_b), MK_OK, "vfp b"
            );
            if (vfp_a == NULL || vfp_b == NULL || strcmp(vfp_a, vfp_b) == 0) {
                fprintf(stderr, "valued model node change did not move fingerprint\n");
                failed = 1;
            }
            mk_string_free(vfp_a);
            mk_string_free(vfp_b);
        }
    }

    /* System-aware tokenization must agree with the system's own recognizer:
     * mk_tokenize_ipa splits untied "tʃ" and "kp" that descriptive accepts. */
    {
        static const struct {
            const char *input;
            size_t expected_count;
            const char *first;
        } cases[] = {
            {"tʃa", 2, "tʃ"},
            {"kpa", 2, "kp"},
            {"t͡ʃa", 2, "t͡ʃ"},
            {"papa", 4, "p"},
        };
        size_t c;

        for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
            mk_string_list *tokens = NULL;
            size_t t;

            failed |= expect_status(
                mk_system_tokenize_ipa(descriptive, cases[c].input, &tokens),
                MK_OK,
                "system segment ipa"
            );
            if (mk_string_list_size(tokens) != cases[c].expected_count) {
                fprintf(
                    stderr,
                    "system segment ipa %s: expected %zu tokens, got %zu\n",
                    cases[c].input,
                    cases[c].expected_count,
                    mk_string_list_size(tokens)
                );
                failed = 1;
            }
            failed |= expect_string(
                mk_string_list_get(tokens, 0),
                cases[c].first,
                "system segment ipa first token"
            );
            for (t = 0; t < mk_string_list_size(tokens); t++) {
                failed |= expect_segment(
                    descriptive,
                    mk_string_list_get(tokens, t),
                    1,
                    "system segment ipa token is a segment"
                );
            }
            mk_string_list_free(tokens);
        }
    }

    {
        /* A NULL item is a bad argument, not a failed allocation; a vector
         * asked for with no buffer reports the width. */
        const char *items[] = {"a", NULL};
        mk_string_list *list = NULL;
        size_t width = 0;

        failed |= expect_status(mk_string_list_new(items, 2, &list), MK_ERR_INVALID_ARGUMENT, "string list with NULL item");
        failed |= expect_status(
            mk_system_feature_vector(descriptive, "a", NULL, 0, &width),
            MK_ERR_INVALID_ARGUMENT,
            "feature vector width query"
        );
        if (width == 0) {
            fprintf(stderr, "feature vector width query: width not reported\n");
            failed = 1;
        }
    }

    {
        char *converted = NULL;

        failed |= expect_status(mk_ascii_chao_digits("ma55 ji6", &converted), MK_OK, "ascii chao digits");
        failed |= expect_string(converted, "ma⁵⁵ ji6", "ascii chao digits converts 0-5 only");
        mk_string_free(converted);
        failed |= expect_status(mk_ascii_chao_digits(NULL, &converted), MK_ERR_INVALID_ARGUMENT, "ascii chao digits null");
    }

    {
        /* On failure both outputs are 0.0, coverage included. */
        double score = 42.0;
        double coverage = 42.0;
        mk_comparability why = MK_CMP_OK;

        failed |= expect_status(
            test_distance_ex(descriptive, "a", "@@@", NULL, &score, &coverage, &why),
            MK_ERR_UNKNOWN_GRAPHEME,
            "distance_ex unknown grapheme"
        );
        if (score != 0.0 || coverage != 0.0) {
            fprintf(stderr, "distance_ex failure: outputs %g and %g, not 0.0\n", score, coverage);
            failed = 1;
        }
    }

    failed |= test_segments_and_matrices(descriptive, phoible);
    failed |= test_struct_sizes(descriptive);

    mk_registry_free(registry);
    return failed ? 1 : 0;
}
