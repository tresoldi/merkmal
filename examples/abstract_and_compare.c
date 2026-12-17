/* Detailed comparison, abstract segments, candidate sets, and natural classes
 * through the public C99 API.
 *
 * Build and run it with the rest of the tree; `ctest -R example` runs it. */

#include "merkmal.h"

#include <stdio.h>
#include <string.h>

static int show_compare_policies(const mk_system *phoible)
{
    mk_score_options opts;
    mk_comparison_detail detail;
    mk_status status;

    memset(&opts, 0, sizeof(opts));
    status = mk_system_segment_compare(phoible, "p", "a", &opts, &detail);
    if (status != MK_OK) {
        fprintf(stderr, "compare (default): %s\n", mk_status_string(status));
        return 1;
    }
    printf(
        "phoible d(p, a) [system]: %.4f  (compared %zu/%zu, joint_spec %.3f, %s)\n",
        detail.distance,
        detail.dimensions_compared,
        detail.dimensions_declared,
        detail.joint_specification,
        mk_comparability_string(detail.why)
    );

    opts.missing = MK_MISSING_HALF;
    opts.inapplicable = MK_CELL_SKIP;
    status = mk_system_segment_compare(phoible, "p", "a", &opts, &detail);
    if (status != MK_OK) {
        fprintf(stderr, "compare (half/skip): %s\n", mk_status_string(status));
        return 1;
    }
    printf(
        "phoible d(p, a) [half, inapplicable=skip]: %.4f  (compared %zu/%zu)\n",
        detail.distance,
        detail.dimensions_compared,
        detail.dimensions_declared
    );
    return 0;
}

static int show_abstract_and_candidates(const mk_system *desc)
{
    mk_bundle *laryngeal = NULL;
    mk_bundle *target = NULL;
    mk_bundle_comparison bcmp;
    mk_candidates *nasals = NULL;
    mk_candidate_comparison ccmp;
    const char *bantu_n[3] = {"m", "n", "\xc5\x8b"}; /* m, n, ŋ */
    mk_status status;

    /* Start from /ħ/ and leave voice and guttural_place unspecified. */
    status = mk_bundle_from_grapheme(desc, "\xc4\xa7", &laryngeal);
    if (status != MK_OK) {
        fprintf(stderr, "bundle_from_grapheme: %s\n", mk_status_string(status));
        return 1;
    }
    if (mk_bundle_set(laryngeal, "voice", "?") != MK_OK ||
        mk_bundle_set(laryngeal, "guttural_place", "?") != MK_OK) {
        fprintf(stderr, "bundle_set failed\n");
        mk_bundle_free(laryngeal);
        return 1;
    }

    status = mk_bundle_from_grapheme(desc, "a", &target);
    if (status != MK_OK) {
        mk_bundle_free(laryngeal);
        return 1;
    }
    status = mk_bundle_compare(laryngeal, target, NULL, &bcmp);
    mk_bundle_free(target);
    mk_bundle_free(laryngeal);
    if (status != MK_OK) {
        fprintf(stderr, "bundle_compare: %s\n", mk_status_string(status));
        return 1;
    }
    printf(
        "\nabstract laryngeal vs /a/: point %.3f, bounds [%.3f, %.3f] (coverage %.3f)\n",
        bcmp.distance,
        bcmp.minimum,
        bcmp.maximum,
        bcmp.coverage
    );

    /* Bantu *N- archiphoneme as an explicit candidate set {m, n, ŋ} vs /p/. */
    status = mk_candidates_new(desc, bantu_n, 3, &nasals, NULL);
    if (status != MK_OK) {
        fprintf(stderr, "candidates_new: %s\n", mk_status_string(status));
        return 1;
    }
    status = mk_candidates_compare_segment(nasals, "p", NULL, &ccmp);
    if (status != MK_OK) {
        mk_candidates_free(nasals);
        fprintf(stderr, "candidates_compare_segment: %s\n", mk_status_string(status));
        return 1;
    }
    printf(
        "candidates {m, n, \xc5\x8b} vs /p/: min %.3f (%s), max %.3f (%s), mean %.3f\n",
        ccmp.minimum,
        mk_candidates_get(nasals, ccmp.argmin_a),
        ccmp.maximum,
        mk_candidates_get(nasals, ccmp.argmax_a),
        ccmp.mean
    );
    mk_candidates_free(nasals);
    return 0;
}

static int show_natural_classes(const mk_system *desc)
{
    const char *vowels[4] = {"i", "u", "a", "e"};
    mk_natural_classes *nc = NULL;
    mk_natural_class_similarity sim;
    mk_status status;

    status = mk_natural_classes_new(desc, vowels, 4, &nc, NULL);
    if (status != MK_OK) {
        fprintf(stderr, "natural_classes_new: %s\n", mk_status_string(status));
        return 1;
    }
    status = mk_natural_classes_similarity(nc, "i", "u", &sim);
    if (status != MK_OK) {
        mk_natural_classes_free(nc);
        fprintf(stderr, "natural_classes_similarity: %s\n", mk_status_string(status));
        return 1;
    }
    printf(
        "\nnatural classes over {i, u, a, e}: %zu classes; sim(i, u) = %.3f (shared %zu)\n",
        mk_natural_classes_count(nc),
        sim.similarity,
        sim.shared
    );
    mk_natural_classes_free(nc);
    return 0;
}

int main(void)
{
    mk_registry *registry = NULL;
    const mk_system *desc = NULL;
    const mk_system *phoible = NULL;
    int failed = 0;

    if (mk_registry_new_builtin(&registry) != MK_OK) {
        fprintf(stderr, "failed to create builtin registry\n");
        return 1;
    }
    if (mk_registry_get_system(registry, mk_default_system(), &desc) != MK_OK) {
        mk_registry_free(registry);
        return 1;
    }

    failed |= show_abstract_and_candidates(desc);
    failed |= show_natural_classes(desc);

    if (mk_registry_get_system(registry, "phoible", &phoible) == MK_OK) {
        failed |= show_compare_policies(phoible);
    }

    mk_registry_free(registry);
    return failed;
}
