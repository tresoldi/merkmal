/* Tests the scoring seam directly.
 *
 * Which scorer a system reaches depends on two fields: `kind` chooses
 * categorical against valued, and `scalar_dimension_count` chooses scalar
 * against leaf -- the second is what picks the scorer for `distinctive`, the
 * default system. These cases assert which scorer a system selects, so a
 * change that quietly moves a system from one to another fails here rather
 * than passing unnoticed.
 *
 * The second half covers mk_system_segment_distance_ex from C, so its
 * coverage does not depend on the Python wrapper. */

#include "basis.h"
#include "geometry.h"
#include "merkmal.h"
#include "system.h"
#include "profile.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void fail(const char *what, const char *detail)
{
    printf("FAIL %s: %s\n", what, detail);
    failures++;
}

typedef struct scorer_case {
    const char *system;
    const char *scorer;
} scorer_case;

/* Every compiled-in system, and the scorer it is scored by. `distinctive` is
 * the only one carrying scalar dimensions of its own; the other categorical
 * system and every runtime model fall to leaf. */
static const scorer_case scorer_cases[] = {
    {"descriptive", "leaf"},
    {"distinctive", "scalar"},
    {"phoible", "valued"},
    {"pbase-hc", "valued"},
    {"pbase-jfh", "valued"},
    {"pbase-spe", "valued"},
    {"pbase-uftc", "valued"}
};

static void check_selection(mk_registry *registry)
{
    size_t i;

    for (i = 0; i < sizeof(scorer_cases) / sizeof(scorer_cases[0]); i++) {
        const mk_system *system = NULL;
        const char *got;

        if (profile_lacks_system(registry, scorer_cases[i].system)) {
            continue;
        }
        if (mk_registry_get_system(registry, scorer_cases[i].system, &system) != MK_OK) {
            fail(scorer_cases[i].system, "system not found");
            continue;
        }
        got = mki_scorer_name(mki_scorer_for(system->builtin));
        if (strcmp(got, scorer_cases[i].scorer) != 0) {
            char detail[128];
            snprintf(detail, sizeof(detail), "expected %s, got %s", scorer_cases[i].scorer, got);
            fail(scorer_cases[i].system, detail);
        }
    }
}

/* mk_sound_distance scores against the compiled geometry with no system at all,
 * so the selector has to answer for a NULL one rather than leaving the caller
 * to special-case it. A NULL system can never select valued, which is the
 * scorer that would read a geometry map it does not have. */
static void check_null_system_selects_leaf(void)
{
    mki_scorer scorer = mki_scorer_for(NULL);

    if (strcmp(mki_scorer_name(scorer), "leaf") != 0) {
        fail("null system", "did not select leaf");
    }
}

/* A runtime model declares no scalar dimensions, so it is scored by leaf like
 * the compiled categorical system that declares none. */
static void check_runtime_model_selects_leaf(void)
{
    static const char model[] =
        "@model toy\n"
        "@type categorical\n"
        "@geometry merkmal-default\n"
        "grapheme X consonant voiceless bilabial stop\n";
    mk_registry *registry = NULL;
    const mk_system *system = NULL;

    if (mk_registry_new_builtin(&registry) != MK_OK) {
        fail("runtime model", "registry");
        return;
    }
    if (mk_registry_add_model_text(registry, model) != MK_OK) {
        fail("runtime model", "add_model_text");
        mk_registry_free(registry);
        return;
    }
    if (mk_registry_get_system(registry, "toy", &system) != MK_OK) {
        fail("runtime model", "get_system");
        mk_registry_free(registry);
        return;
    }
    if (strcmp(mki_scorer_name(mki_scorer_for(system->builtin)), "leaf") != 0) {
        fail("runtime model", "did not select leaf");
    }
    mk_registry_free(registry);
}

static void check_coverage(mk_registry *registry)
{
    const mk_system *phoible = NULL;
    const mk_system *descriptive = NULL;
    const mk_system *distinctive = NULL;
    double score;
    double coverage;
    mk_comparability why;

    /* Every case below involves PHOIBLE; the full build runs them. */
    if (profile_lacks_system(registry, "phoible")) {
        return;
    }
    if (mk_registry_get_system(registry, "phoible", &phoible) != MK_OK ||
        mk_registry_get_system(registry, "descriptive", &descriptive) != MK_OK ||
        mk_registry_get_system(registry, "distinctive", &distinctive) != MK_OK) {
        fail("coverage", "system not found");
        return;
    }

    /* A segment against itself is not fully covered. A valued system skips the
     * dimensions the segment leaves unset, and PHOIBLE's /p/ leaves some of
     * its cells at `.`. Guards against the identity shortcut speaking for the
     * scorer: its 1.0 would be coverage relative to the segment, where the
     * documented quantity is relative to the system's dimensions. */
    if (mk_system_segment_distance_ex(
            phoible, "p", "p", NULL, &score, &coverage, &why
        ) != MK_OK) {
        fail("phoible p/p", "status");
    } else {
        if (score != 0.0) {
            fail("phoible p/p", "score is not 0.0");
        }
        if (!(coverage > 0.0 && coverage < 1.0)) {
            char detail[128];
            snprintf(detail, sizeof(detail), "expected partial coverage, got %.10f", coverage);
            fail("phoible p/p", detail);
        }
        if (why != MK_CMP_OK) {
            fail("phoible p/p", "why is not MK_CMP_OK");
        }
    }

    /* The same pair without asking for coverage takes the identity shortcut,
     * and both routes must agree on the score. */
    if (mk_system_segment_distance(phoible, "p", "p", &score) != MK_OK || score != 0.0) {
        fail("phoible p/p", "shortcut disagrees with the scorer");
    }

    /* A PHOIBLE tone row has a value only on `tone`, so it shares no dimension
     * with a segment. It is a tone, on another tier, and costs the declared
     * cross-tier cost as in the categorical systems. */
    if (mk_system_segment_distance_ex(
            phoible, "˦˨", "d", NULL, &score, &coverage, &why
        ) != MK_OK) {
        fail("phoible tone/d", "status");
    } else if (score != 1.0 || coverage != 0.0 || why != MK_CMP_CROSS_TIER) {
        fail("phoible tone/d", "expected the cross-tier cost, zero coverage and MK_CMP_CROSS_TIER");
    }

    /* Two segments can share no dimension too: nothing compared, a 0.0 that
     * does not mean identical. */
    if (mk_system_segment_distance_ex(
            phoible, "ae̯", "ɹ̪̹̩", NULL, &score, &coverage, &why
        ) != MK_OK) {
        fail("phoible ae/r", "status");
    } else if (score != 0.0 || coverage != 0.0 || why != MK_CMP_NO_SHARED_DIMENSION) {
        fail("phoible ae/r", "expected zero coverage and no-shared-dimension");
    }

    /* Both categorical scorers weigh any dimension either segment sets, so an
     * ordinary pair is fully covered. leaf answers for descriptive, scalar for
     * distinctive, and they report coverage the same way. */
    if (mk_system_segment_distance_ex(
            descriptive, "p", "b", NULL, &score, &coverage, &why
        ) != MK_OK ||
        coverage != 1.0 || why != MK_CMP_OK) {
        fail("descriptive p/b", "expected full coverage");
    }
    if (mk_system_segment_distance_ex(
            distinctive, "p", "b", NULL, &score, &coverage, &why
        ) != MK_OK ||
        coverage != 1.0 || why != MK_CMP_OK) {
        fail("distinctive p/b", "expected full coverage");
    }

    /* Coverage is the reason this entry point exists, so it is required rather
     * than optional -- unlike `why`, which may be NULL. */
    if (mk_system_segment_distance_ex(
            phoible, "p", "b", NULL, &score, NULL, &why
        ) != MK_ERR_INVALID_ARGUMENT) {
        fail("null coverage", "expected MK_ERR_INVALID_ARGUMENT");
    }
    if (mk_system_segment_distance_ex(
            phoible, "p", "b", NULL, &score, &coverage, NULL
        ) != MK_OK) {
        fail("null why", "why must stay optional");
    }
}

/* mk_system_segment_compare: with default options it agrees with
 * mk_system_segment_distance_ex; its ratio is its numerator over its
 * denominator; it declares as many dimensions as an abstract segment has
 * columns; and the missing-value policies move a categorical score but leave a
 * valued system's own rule (joint) where it was. */
static void check_compare(mk_registry *registry)
{
    static const char *const pairs[][2] = {{"p", "b"}, {"p", "a"}, {"i", "u"}, {"k", "j"}};
    mk_string_list *systems = NULL;
    size_t i;
    size_t j;

    if (mk_registry_list_systems(registry, &systems) != MK_OK) {
        fail("compare", "failed to list systems");
        return;
    }
    for (i = 0; i < mk_string_list_size(systems); i++) {
        const char *name = mk_string_list_get(systems, i);
        const mk_system *sys = NULL;
        mk_bundle *bundle = NULL;
        size_t columns = 0;

        if (mk_registry_get_system(registry, name, &sys) != MK_OK) {
            fail(name, "get_system failed");
            continue;
        }
        if (mk_bundle_new(sys, &bundle) != MK_OK || mk_bundle_column_count(bundle, &columns) != MK_OK) {
            fail(name, "bundle columns");
        }
        mk_bundle_free(bundle);
        for (j = 0; j < sizeof(pairs) / sizeof(pairs[0]); j++) {
            mk_comparison_detail d;
            mk_score_options options;
            double score = 0.0;
            double coverage = 0.0;
            mk_comparability why = MK_CMP_OK;
            double by_policy[4];
            int k;

            if (mk_system_segment_distance_ex(sys, pairs[j][0], pairs[j][1], NULL, &score, &coverage, &why) != MK_OK ||
                mk_system_segment_compare(sys, pairs[j][0], pairs[j][1], NULL, &d) != MK_OK) {
                fail(name, "compare status");
                continue;
            }
            if (d.distance != score || d.coverage != coverage || d.why != why) {
                fail(name, "compare disagrees with distance_ex");
            }
            if (d.composite) {
                fail(name, "a single segment pair reported as composite");
            }
            if (d.denominator <= 0.0 || fabs(d.numerator / d.denominator - d.distance) > 1e-12) {
                fail(name, "distance is not numerator over denominator");
            }
            if (d.dimensions_declared != columns) {
                fail(name, "declared dimensions differ from the abstract segment's columns");
            }
            if (!(d.dimensions_both <= d.dimensions_either && d.dimensions_compared <= d.dimensions_either &&
                  d.dimensions_either <= d.dimensions_declared)) {
                fail(name, "dimension counts out of order");
            }
            for (k = 0; k < 4; k++) {
                options.node_weights = NULL;
                options.missing = (mk_missing_policy)k;
                if (mk_system_segment_compare(sys, pairs[j][0], pairs[j][1], &options, &d) != MK_OK) {
                    fail(name, "compare under a policy");
                }
                by_policy[k] = d.distance;
                if (k == MK_MISSING_JOINT && d.dimensions_compared != d.dimensions_both) {
                    fail(name, "joint compared a dimension specified on one side");
                }
                if ((k == MK_MISSING_HALF || k == MK_MISSING_FULL) && d.dimensions_compared != d.dimensions_either) {
                    fail(name, "half/full left out a dimension specified on one side");
                }
            }
            if (by_policy[MK_MISSING_FULL] + 1e-12 < by_policy[MK_MISSING_HALF]) {
                fail(name, "full charged less than half");
            }
            if (strncmp(name, "pbase", 5) == 0 || strcmp(name, "phoible") == 0) {
                if (by_policy[MK_MISSING_SYSTEM] != by_policy[MK_MISSING_JOINT]) {
                    fail(name, "a valued system's own rule is not joint");
                }
            }
        }
    }
    mk_string_list_free(systems);

    {
        const mk_system *descriptive = NULL;
        mk_comparison_detail d;
        mk_score_options options = {NULL, MK_MISSING_SYSTEM};
        mk_missing_policy policy = MK_MISSING_SYSTEM;
        double system_pa;

        if (profile_lacks_system(registry, "descriptive") ||
            mk_registry_get_system(registry, "descriptive", &descriptive) != MK_OK) {
            return;
        }
        if (mk_system_segment_compare(descriptive, "p", "a", NULL, &d) != MK_OK) {
            fail("descriptive p/a", "status");
            return;
        }
        system_pa = d.distance;
        options.missing = MK_MISSING_JOINT;
        if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_OK || d.distance == system_pa) {
            fail("descriptive p/a", "joint should move a categorical score");
        }
        if (mk_system_segment_compare(descriptive, "ai", "a", NULL, &d) != MK_OK || !d.composite ||
            d.denominator != 0.0 || d.dimensions_declared != 0) {
            fail("descriptive ai/a", "a cluster should be composite with no terms");
        }
        options.missing = (mk_missing_policy)9;
        if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_ERR_INVALID_ARGUMENT) {
            fail("policy 9", "expected MK_ERR_INVALID_ARGUMENT");
        }
        options.missing = MK_MISSING_SYSTEM;
        options.node_weights = "no-such-preset";
        if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_ERR_INVALID_ARGUMENT) {
            fail("unknown preset", "expected MK_ERR_INVALID_ARGUMENT");
        }
        if (mk_system_segment_compare(descriptive, "p", "a", NULL, NULL) != MK_ERR_INVALID_ARGUMENT) {
            fail("null out", "expected MK_ERR_INVALID_ARGUMENT");
        }
        if (mk_missing_policy_from_string("half", &policy) != MK_OK || policy != MK_MISSING_HALF ||
            strcmp(mk_missing_policy_string(MK_MISSING_FULL), "full") != 0 ||
            mk_missing_policy_from_string("Half", &policy) != MK_ERR_INVALID_ARGUMENT ||
            strcmp(mk_missing_policy_string((mk_missing_policy)9), "unknown") != 0) {
            fail("policy labels", "round trip");
        }
    }
}

static void check_basis_consistency(const mk_registry *registry)
{
    mk_string_list *systems = NULL;
    size_t i;

    if (mk_registry_list_systems(registry, &systems) != MK_OK || systems == NULL) {
        fail("basis", "failed to list systems");
        return;
    }
    for (i = 0; i < mk_string_list_size(systems); i++) {
        const char *name = mk_string_list_get(systems, i);
        const mk_system *sys = NULL;
        mki_basis basis;
        mk_bundle *bundle = NULL;
        mk_string_list *vlabels = NULL;
        size_t bundle_cols = 0;
        size_t expanded = 0;
        size_t j;

        if (mk_registry_get_system(registry, name, &sys) != MK_OK || sys == NULL) {
            fail(name, "get_system failed");
            continue;
        }
        if (mki_basis_build(sys->builtin, &basis) != MK_OK) {
            fail(name, "mki_basis_build failed");
            continue;
        }
        if (mk_bundle_new(sys, &bundle) != MK_OK ||
            mk_bundle_column_count(bundle, &bundle_cols) != MK_OK) {
            fail(name, "bundle column count failed");
        } else if (bundle_cols != basis.count) {
            fail(name, "bundle column count disagrees with basis");
        }
        if (mk_system_vector_labels(sys, &vlabels) != MK_OK || vlabels == NULL) {
            fail(name, "vector_labels failed");
        } else {
            for (j = 0; j < basis.count; j++) {
                expanded += basis.dimensions[j].kind == MKI_DIM_GROUP
                    ? basis.dimensions[j].label_count
                    : 1;
            }
            if (expanded != mki_basis_segment_vector_width(sys->builtin)) {
                fail(name, "expanded basis width disagrees with segment vector width");
            }
            if (mk_string_list_size(vlabels) < expanded) {
                fail(name, "vector labels shorter than expanded basis");
            }
        }
        mk_string_list_free(vlabels);
        mk_bundle_free(bundle);
        mki_basis_clear(&basis);
    }
    mk_string_list_free(systems);
}

int main(void)
{
    mk_registry *registry = NULL;

    if (mk_registry_new_builtin(&registry) != MK_OK) {
        printf("FAIL: could not create registry\n");
        return 1;
    }

    check_selection(registry);
    check_null_system_selects_leaf();
    check_runtime_model_selects_leaf();
    check_coverage(registry);
    check_basis_consistency(registry);
    check_compare(registry);

    mk_registry_free(registry);
    if (failures > 0) {
        printf("%d scoring check(s) failed\n", failures);
        return 1;
    }
    printf("scoring tests passed\n");
    return 0;
}
