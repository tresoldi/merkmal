/* Allocation failure, at every allocation, in the entry points whose cleanup
 * paths are otherwise unreachable.
 *
 * malloc, calloc and realloc are wrapped at link time (-Wl,--wrap, so Linux
 * only; see CMakeLists.txt). For each operation the test fails allocation 0,
 * then 1, then 2, ... until a run completes without reaching the failure
 * point. Every run must return MK_OK or MK_ERR_OOM. Under the address
 * sanitizer a crash, double free or leak on any of those paths fails the test.
 *
 * Guards against mk_system_tokenize_ipa freeing its orthographic tokens twice
 * when the final list allocation fails, and against the cluster synthesizer
 * leaking a parsed component ("kpa", "pʰa", "mbu", "tsʰo") when recording it
 * fails. A run that returns MK_OK must also give the right answer: a failed
 * allocation must not be mistaken for "this feature is absent" ("aːː" losing
 * ultra-long) or "this grapheme is unknown". */
#include "merkmal.h"
#include "score_helpers.h"
#include "profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *ptr, size_t size);
void *__wrap_malloc(size_t size);
void *__wrap_calloc(size_t count, size_t size);
void *__wrap_realloc(void *ptr, size_t size);

/* -1: never fail. Otherwise the zero-based allocation to fail. */
static long fail_at = -1;
static long seen = 0;

static int should_fail(void)
{
    return fail_at >= 0 && seen++ == fail_at;
}

void *__wrap_malloc(size_t size)
{
    return should_fail() ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    return should_fail() ? NULL : __real_calloc(count, size);
}

void *__wrap_realloc(void *ptr, size_t size)
{
    return should_fail() ? NULL : __real_realloc(ptr, size);
}

static const mk_system *descriptive = NULL;
static const mk_system *phoible = NULL;

static const char toy_model[] =
    "@model toy\n"
    "@type categorical\n"
    "@geometry merkmal-default\n"
    "# a comment\n"
    "feature readability row\n"
    "grapheme X consonant voiceless bilabial stop\n"
    "grapheme Y consonant voiced bilabial stop\n"
    "grapheme Z consonant voiced alveolar nasal\n";

static const char toy_valued_model[] =
    "@model toy-valued\n"
    "@type valued\n"
    "@geometry merkmal-default\n"
    "@feature voice Laryngeal\n"
    "@feature spreadGlottis Laryngeal\n"
    "@feature labial Labial\n"
    "grapheme p voice=- spreadGlottis=- labial=+\n"
    "grapheme b voice=+ spreadGlottis=- labial=+\n"
    "grapheme t voice=- spreadGlottis=- labial=-\n"
    "grapheme k voice=- spreadGlottis=- labial=0\n"
    "grapheme pʰ voice=- spreadGlottis=+ labial=+\n"
    "grapheme tʰ voice=- spreadGlottis=+ labial=-\n"
    "grapheme kʰ voice=- spreadGlottis=+ labial=0\n";

enum { OP_COUNT = 18 };

static const char *const op_names[OP_COUNT] = {
    "mk_tokenize_ipa",
    "mk_system_tokenize_ipa (descriptive)",
    "mk_system_tokenize_ipa (phoible)",
    "mk_system_segment_compare (diphthong)",
    "mk_system_segment_compare (phoible)",
    "mk_system_segment_compare (cross-tier)",
    "mk_registry_add_model_text (categorical)",
    "mk_system_grapheme_features (overlong)",
    "mk_system_segment_compare (marked clusters)",
    "mk_system_feature_vector (cluster)",
    "mk_system_diagnose and mk_ascii_chao_digits",
    "mk_registry_add_model_text (valued)",
    "mk_minimal_matrix_new and its groups",
    "mk_bundle_covering and mk_system_shared_features",
    "mk_system_matching and anchored mk_bundle_compatible_graphemes",
    "mk_segment_new and mk_segment_compare",
    "mk_system_distance_matrix",
    "mk_candidates_compare (a set against itself)"
};

static mk_status run(int op)
{
    mk_string_list *list = NULL;
    mk_status status = MK_OK;
    double distance = 0.0;
    double coverage = 0.0;
    mk_comparability why = MK_CMP_OK;

    switch (op) {
    case 0:
        status = mk_tokenize_ipa("t͡ʃa pʰa¹² kʷe + ŋ̊ɔ̃ː", &list);
        break;
    case 1:
        status = mk_system_tokenize_ipa(descriptive, "tʃa kpa mbu aiu³³ pʰa tsʰo t͡sɛ", &list);
        break;
    case 2:
        status = mk_system_tokenize_ipa(phoible, "tʃa pʰa ŋ", &list);
        break;
    case 3:
        status = test_distance_ex(
            descriptive, "ai³³", "au", NULL, &distance, &coverage, &why
        );
        break;
    case 4:
        status = test_distance_ex(
            phoible, "p", "b", NULL, &distance, &coverage, &why
        );
        break;
    case 5:
        status = test_distance_ex(
            descriptive, "a", "³³", NULL, &distance, &coverage, &why
        );
        break;
    case 7: {
        size_t i;
        int ultra = 0;

        status = mk_system_grapheme_features(descriptive, "aːː", &list);
        for (i = 0; status == MK_OK && i < mk_string_list_size(list); i++) {
            ultra |= strcmp(mk_string_list_get(list, i), "ultra-long") == 0;
        }
        if (status == MK_OK && !ultra) {
            /* MK_OK without the promoted length: a swallowed failure. */
            status = MK_ERR_PARSE;
        }
        break;
    }
    case 8:
        status = test_distance_ex(
            descriptive, "ntʰ", "ái", NULL, &distance, &coverage, &why
        );
        break;
    case 9: {
        double values[512];
        size_t written = 0;

        status = mk_system_feature_vector(descriptive, "ai", values, 512, &written);
        if (status == MK_OK && values[70] != 2.0) {
            /* The part count of a diphthong, after descriptive's 70 columns. */
            status = MK_ERR_PARSE;
        }
        break;
    }
    case 10: {
        mk_diagnosis diagnosis;
        char *converted = NULL;

        mk_diagnosis_init(&diagnosis);
        status = mk_system_diagnose(descriptive, "pʰa@", &diagnosis);
        if (status == MK_OK) {
            status = mk_ascii_chao_digits("ma55", &converted);
            mk_string_free(converted);
        }
        break;
    }
    case 12: {
        /* The placeholder is indistinguishable from p and from b, which
         * differ: two groups, and an exact search. */
        const char *segments[] = {"\xc3\x98", "p", "b", "p"};
        mk_minimal_matrix *m = NULL;
        size_t g;

        status = mk_minimal_matrix_new(descriptive, segments, 4, &m, NULL);
        for (g = 0; status == MK_OK && g < mk_minimal_matrix_group_count(m); g++) {
            status = mk_minimal_matrix_group(m, g, &list);
            mk_string_list_free(list);
            list = NULL;
        }
        if (status == MK_OK && (mk_minimal_matrix_group_count(m) != 2 || strcmp(mk_minimal_matrix_method(m), "exact") != 0)) {
            status = MK_ERR_PARSE;
        }
        mk_minimal_matrix_free(m);
        break;
    }
    case 13: {
        const char *segments[] = {"t", "d", "s"};
        mk_bundle *cover = NULL;

        status = mk_bundle_covering(descriptive, segments, 3, &cover, NULL);
        mk_bundle_free(cover);
        if (status == MK_OK) {
            status = mk_system_shared_features(descriptive, segments, 3, &list, NULL);
        }
        break;
    }
    case 14: {
        const char *anchors[] = {"p", "t"};
        mk_bundle *query = NULL;

        status = mk_system_matching(descriptive, "voice=+;labial_place=bilabial;Manner=stop", true, &list, NULL);
        mk_string_list_free(list);
        list = NULL;
        if (status == MK_OK) {
            status = mk_bundle_from_text(descriptive, "voice=+;labial_place=bilabial;Manner=stop", &query, NULL);
        }
        if (status == MK_OK) {
            status = mk_bundle_compatible_graphemes(query, anchors, 2, &list);
        }
        mk_bundle_free(query);
        break;
    }
    case 11: {
        mk_registry *registry = NULL;
        char *diagnostic = NULL;
        long saved = fail_at;

        fail_at = -1;
        if (mk_registry_new_builtin(&registry) != MK_OK) {
            return MK_ERR_INVALID_ARGUMENT;
        }
        fail_at = saved;
        status = mk_registry_add_model_text(
            registry, toy_valued_model, sizeof(toy_valued_model) - 1, NULL, &diagnostic
        );
        fail_at = -1;
        mk_string_free(diagnostic);
        mk_registry_free(registry);
        fail_at = saved;
        break;
    }
    case 15: {
        mk_segment *a = NULL;
        mk_segment *b = NULL;
        mk_segment_comparison c;

        mk_segment_comparison_init(&c);
        status = mk_segment_new(descriptive, "ai³³", &a);
        if (status == MK_OK) {
            status = mk_segment_new(descriptive, "ntʰ", &b);
        }
        if (status == MK_OK) {
            status = mk_segment_compare(a, b, NULL, &c);
        }
        if (status == MK_OK) {
            status = mk_segment_features(a, &list);
        }
        mk_segment_free(a);
        mk_segment_free(b);
        break;
    }
    case 16: {
        const char *graphemes[4] = {"p", "ai", "tʃʰ", "a³³"};
        double distances[16];
        double shares[16];

        status = mk_system_distance_matrix(descriptive, graphemes, 4, NULL, distances, shares, NULL);
        break;
    }
    case 17: {
        const char *graphemes[3] = {"p", "ai", "m"};
        mk_candidates *set = NULL;
        mk_candidate_comparison c;

        mk_candidate_comparison_init(&c);
        status = mk_candidates_new(descriptive, graphemes, 3, &set, NULL);
        if (status == MK_OK) {
            status = mk_candidates_compare(set, set, NULL, &c);
        }
        mk_candidates_free(set);
        break;
    }
    default: {
        /* The registry is built with allocation failure off: what is under
         * test is the parse and the registration, not the built-in setup. */
        mk_registry *registry = NULL;
        char *diagnostic = NULL;
        long saved = fail_at;

        fail_at = -1;
        if (mk_registry_new_builtin(&registry) != MK_OK) {
            return MK_ERR_INVALID_ARGUMENT;
        }
        fail_at = saved;
        status = mk_registry_add_model_text(
            registry, toy_model, sizeof(toy_model) - 1, NULL, &diagnostic
        );
        fail_at = -1;
        mk_string_free(diagnostic);
        mk_registry_free(registry);
        fail_at = saved;
        break;
    }
    }
    mk_string_list_free(list);
    return status;
}

int main(void)
{
    mk_registry *registry = NULL;
    int failures = 0;
    int op;

    if (mk_registry_new_builtin(&registry) != MK_OK ||
        mk_registry_get_system(registry, "descriptive", &descriptive) != MK_OK) {
        fprintf(stderr, "FAIL: setup\n");
        return 1;
    }
    /* PHOIBLE is not in the cc-by profile; its operations reuse descriptive. */
    if (profile_lacks_system(registry, "phoible")) {
        phoible = descriptive;
    } else if (mk_registry_get_system(registry, "phoible", &phoible) != MK_OK) {
        fprintf(stderr, "FAIL: phoible\n");
        return 1;
    }

    for (op = 0; op < OP_COUNT; op++) {
        long n;
        int completed = 0;

        for (n = 0; !completed && n < 100000; n++) {
            mk_status status;

            fail_at = n;
            seen = 0;
            status = run(op);
            fail_at = -1;
            /* Fewer allocations than n: the injected failure never happened. */
            completed = seen <= n;
            if (completed && status != MK_OK) {
                fprintf(stderr, "FAIL: %s: clean run returned %s\n", op_names[op], mk_status_string(status));
                failures++;
            } else if (!completed && status != MK_OK && status != MK_ERR_OOM) {
                fprintf(stderr, "FAIL: %s: allocation %ld failed and it returned %s\n", op_names[op], n, mk_status_string(status));
                failures++;
            }
        }
        if (!completed) {
            fprintf(stderr, "FAIL: %s: never completed\n", op_names[op]);
            failures++;
        }
    }

    mk_registry_free(registry);
    if (failures == 0) {
        printf("alloc_failure: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
