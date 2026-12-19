/* Tests the scoring seam directly.
 *
 * Which scorer a system reaches depends on two fields: `kind` chooses
 * categorical against valued, and `scalar_dimension_count` chooses scalar
 * against leaf -- the second is what picks the scorer for `distinctive`, the
 * default system. These cases assert which scorer a system selects, so a
 * change that quietly moves a system from one to another fails here rather
 * than passing unnoticed.
 *
 * The second half covers mk_system_segment_compare from C, so its
 * coverage does not depend on the Python wrapper. */

#include "basis.h"
#include "geometry.h"
#include "merkmal.h"
#include "score_helpers.h"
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
    if (mk_registry_add_model_text(registry, model, strlen(model), NULL, NULL) != MK_OK) {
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
    if (test_distance_ex(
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
    if (mk_system_segment_distance(phoible, "p", "p", NULL, &score) != MK_OK || score != 0.0) {
        fail("phoible p/p", "shortcut disagrees with the scorer");
    }

    /* A PHOIBLE tone row has a value only on `tone`, so it shares no dimension
     * with a segment. It is a tone, on another tier, and costs the declared
     * cross-tier cost as in the categorical systems. */
    if (test_distance_ex(
            phoible, "˦˨", "d", NULL, &score, &coverage, &why
        ) != MK_OK) {
        fail("phoible tone/d", "status");
    } else if (score != 1.0 || coverage != 0.0 || why != MK_CMP_CROSS_TIER) {
        fail("phoible tone/d", "expected the cross-tier cost, zero coverage and MK_CMP_CROSS_TIER");
    }

    /* Two segments can share no dimension too: nothing compared, a 0.0 that
     * does not mean identical. */
    if (test_distance_ex(
            phoible, "ae̯", "ɹ̪̹̩", NULL, &score, &coverage, &why
        ) != MK_OK) {
        fail("phoible ae/r", "status");
    } else if (score != 0.0 || coverage != 0.0 || why != MK_CMP_NO_SHARED_DIMENSION) {
        fail("phoible ae/r", "expected zero coverage and no-shared-dimension");
    }

    /* Coverage is the share of declared dimensions compared: an ordinary pair
     * compares some but not all of them. leaf answers for descriptive, scalar
     * for distinctive, and they report coverage the same way. */
    if (test_distance_ex(
            descriptive, "p", "b", NULL, &score, &coverage, &why
        ) != MK_OK ||
        !(coverage > 0.0 && coverage < 1.0) || why != MK_CMP_OK) {
        fail("descriptive p/b", "expected partial coverage");
    }
    if (test_distance_ex(
            distinctive, "p", "b", NULL, &score, &coverage, &why
        ) != MK_OK ||
        !(coverage > 0.0 && coverage < 1.0) || why != MK_CMP_OK) {
        fail("distinctive p/b", "expected partial coverage");
    }

    /* A struct not prepared by its _init function (struct_size 0) is refused
     * and left untouched; so is one smaller than the released layout. */
    {
        mk_segment_comparison c;
        mk_score_options options;

        memset(&c, 0, sizeof(c));
        c.distance = 0.5;
        if (mk_system_segment_compare(phoible, "p", "b", NULL, &c) != MK_ERR_INVALID_ARGUMENT ||
            c.distance != 0.5) {
            fail("struct_size 0", "expected MK_ERR_INVALID_ARGUMENT and an untouched struct");
        }
        c.struct_size = sizeof(c) - 1;
        if (mk_system_segment_compare(phoible, "p", "b", NULL, &c) != MK_ERR_INVALID_ARGUMENT) {
            fail("struct_size too small", "expected MK_ERR_INVALID_ARGUMENT");
        }
        /* A caller built against a later header passes a larger struct: the
         * fields this library knows are written, the rest kept. */
        {
            struct {
                mk_segment_comparison known;
                double later;
            } grown;

            memset(&grown, 0, sizeof(grown));
            grown.known.struct_size = sizeof(grown);
            grown.later = 7.0;
            if (mk_system_segment_compare(phoible, "p", "b", NULL, &grown.known) != MK_OK ||
                grown.later != 7.0 || !(grown.known.distance > 0.0)) {
                fail("struct_size larger", "expected MK_OK with the later field kept");
            }
        }
        mk_segment_comparison_init(&c);
        memset(&options, 0, sizeof(options));
        if (mk_system_segment_compare(phoible, "p", "b", &options, &c) != MK_ERR_INVALID_ARGUMENT) {
            fail("options struct_size 0", "expected MK_ERR_INVALID_ARGUMENT");
        }
        if (mk_system_segment_distance(phoible, "p", "b", &options, &score) != MK_ERR_INVALID_ARGUMENT) {
            fail("options struct_size 0", "distance: expected MK_ERR_INVALID_ARGUMENT");
        }
    }
}

/* mk_system_segment_compare: with default options it agrees with the
 * distance and coverage the tests' short form reports; its ratio is its numerator over its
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
            mk_segment_comparison d;
            mk_score_options options;
            double score = 0.0;
            double coverage = 0.0;
            mk_comparability why = MK_CMP_OK;
            double by_policy[4];
            int k;

            mk_segment_comparison_init(&d);
            mk_score_options_init(&options);
            if (test_distance_ex(sys, pairs[j][0], pairs[j][1], NULL, &score, &coverage, &why) != MK_OK ||
                mk_system_segment_compare(sys, pairs[j][0], pairs[j][1], NULL, &d) != MK_OK) {
                fail(name, "compare status");
                continue;
            }
            if (d.distance != score || d.coverage != coverage || d.comparability != why) {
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
                if (by_policy[MK_MISSING_DEFAULT] != by_policy[MK_MISSING_JOINT]) {
                    fail(name, "a valued system's own rule is not joint");
                }
            }
        }
    }
    mk_string_list_free(systems);

    {
        const mk_system *descriptive = NULL;
        mk_segment_comparison d;
        mk_score_options options;
        mk_missing_policy policy = MK_MISSING_DEFAULT;
        double system_pa;

        mk_segment_comparison_init(&d);
        mk_score_options_init(&options);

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
        options.missing = MK_MISSING_DEFAULT;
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
        {
            mk_missing_policy cell = MK_MISSING_DEFAULT;
            double joint_pa;

            /* The bindings' spellings: "system" for the default, "skip" for
             * joint. */
            if (mk_missing_policy_from_string("skip", &cell) != MK_OK || cell != MK_MISSING_JOINT ||
                mk_missing_policy_from_string("system", &cell) != MK_OK || cell != MK_MISSING_DEFAULT ||
                mk_missing_policy_from_string("default", &cell) != MK_OK || cell != MK_MISSING_DEFAULT ||
                strcmp(mk_missing_policy_string(MK_MISSING_DEFAULT), "default") != 0 ||
                strcmp(mk_missing_policy_string(MK_MISSING_JOINT), "joint") != 0) {
                fail("policy aliases", "round trip");
            }
            options.node_weights = NULL;
            options.missing = MK_MISSING_JOINT;
            if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_OK) {
                fail("descriptive p/a", "joint status");
            }
            joint_pa = d.distance;
            /* A categorical one-sided dimension is inapplicable: skipping it
             * under the system rule is the joint score. */
            options.missing = MK_MISSING_DEFAULT;
            options.inapplicable = MK_MISSING_JOINT;
            if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_OK ||
                d.distance != joint_pa) {
                fail("descriptive p/a", "inapplicable=skip should equal joint");
            }
            options.inapplicable = MK_MISSING_DEFAULT;
            options.unknown = MK_MISSING_FULL;
            if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_OK ||
                d.distance != system_pa) {
                fail("descriptive p/a", "a categorical system has no unknown cells");
            }
            options.unknown = (mk_missing_policy)9;
            if (mk_system_segment_compare(descriptive, "p", "a", &options, &d) != MK_ERR_INVALID_ARGUMENT) {
                fail("cell policy 9", "expected MK_ERR_INVALID_ARGUMENT");
            }
        }
    }
}

/* mk_system_reading: the path, the spelling looked up and the classified
 * steps, on one case per kind. */
static bool has_step(const mk_reading *r, const char *prefix)
{
    size_t i;

    for (i = 0; i < mk_string_list_size(r->steps); i++) {
        if (strncmp(mk_string_list_get(r->steps, i), prefix, strlen(prefix)) == 0) {
            return true;
        }
    }
    return false;
}

static void check_reading(mk_registry *registry)
{
    static const struct {
        const char *grapheme;
        unsigned kinds;
        const char *path;
        const char *read_as;
        const char *step;
    } cases[] = {
        {"p", 0u, "inventory", "p", NULL},
        {"ʧ", MK_READING_ENCODING, "inventory", "tʃ", "encoding: 'ʧ' is read as 'tʃ'"},
        {"t͡ʃ", MK_READING_POLICY, "tie-stripped", NULL, "policy: a tie bar is removed"},
        {"tˢ", MK_READING_ALIAS, "inventory", "ts", "alias: 'tˢ' is read as 'ts'"},
        {"’w", MK_READING_POLICY, "diacritics", "ˀw", "policy: an apostrophe"},
        {"ˈp", MK_READING_PROJECTION, "inventory", "p", "projection: a leading stress mark"},
        {"a/b", MK_READING_PROJECTION, "inventory", "b", "projection: the form after"},
        {"a:", MK_READING_ALIAS, "diacritics", "aː", "alias: ':' is read as 'ː'"},
        {"a⁵⁵", MK_READING_ALIAS, "diacritics", "a⁵⁵", "alias: Chao tone digits"},
        {"tʰʷ", MK_READING_POLICY, "diacritics", "tʰʷ", "policy: diacritics are read as an unordered set"},
        {"ts", MK_READING_POLICY, "inventory", "ts", "policy: two letters are read as one complex"},
        {"nd", MK_READING_POLICY, "complex", "nd", "policy: two letters are read as one complex"},
        {"aa", MK_READING_POLICY, "vowel-cluster", "aa", "policy: a doubled letter"},
        {"tʰ", 0u, "diacritics", "tʰ", NULL},
        {"ai", 0u, "vowel-cluster", "ai", NULL},
    };
    const mk_system *descriptive = NULL;
    mk_reading r;
    size_t i;

    mk_reading_init(&r);
    if (mk_registry_get_system(registry, "descriptive", &descriptive) != MK_OK) {
        fail("reading", "no descriptive system");
        return;
    }
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (mk_system_reading(descriptive, cases[i].grapheme, &r) != MK_OK) {
            fail(cases[i].grapheme, "reading status");
            continue;
        }
        if (r.status != MK_OK || r.kinds != cases[i].kinds || strcmp(r.path, cases[i].path) != 0 ||
            (cases[i].read_as != NULL && (r.read_as == NULL || strcmp(r.read_as, cases[i].read_as) != 0)) ||
            (cases[i].step != NULL && !has_step(&r, cases[i].step)) ||
            (cases[i].step == NULL && mk_string_list_size(r.steps) != 0)) {
            fail(cases[i].grapheme, "reading differs from what was expected");
        }
        mk_reading_clear(&r);
    }
    if (mk_system_reading(descriptive, "nɔ", &r) != MK_OK || r.status != MK_ERR_UNKNOWN_GRAPHEME ||
        strcmp(r.path, "none") != 0) {
        fail("nɔ", "a refusal is reported in the status");
    }
    mk_reading_clear(&r);
    mk_reading_clear(&r);
    mk_reading_clear(NULL);
    if (mk_system_reading(descriptive, NULL, &r) != MK_ERR_INVALID_ARGUMENT ||
        mk_system_reading(descriptive, "p", NULL) != MK_ERR_INVALID_ARGUMENT) {
        fail("reading", "NULL arguments");
    }
    if (strcmp(mk_reading_kind_string(MK_READING_PROJECTION), "projection") != 0 ||
        strcmp(mk_reading_kind_string((mk_reading_kind)0), "unknown") != 0) {
        fail("reading", "kind labels");
    }
}

/* Candidate sets: bounds and mean over the listed segments, against the
 * distances computed one by one. */
static void check_candidates(mk_registry *registry)
{
    static const char *const nasals[] = {"m", "n", "ŋ", "n"};
    static const char *const stops[] = {"p", "t"};
    static const char *const bad[] = {"m", "nɔ"};
    const mk_system *sys = NULL;
    mk_candidates *n = NULL;
    mk_candidates *s = NULL;
    mk_candidates *none = NULL;
    mk_candidate_comparison c;
    double d[3];
    double lo;
    double hi;
    size_t failed = 99;
    size_t i;
    size_t j;

    mk_candidate_comparison_init(&c);
    if (mk_registry_get_system(registry, "descriptive", &sys) != MK_OK ||
        mk_candidates_new(sys, nasals, 4, &n, NULL) != MK_OK ||
        mk_candidates_new(sys, stops, 2, &s, NULL) != MK_OK) {
        fail("candidates", "construction");
        mk_candidates_free(n);
        return;
    }
    if (mk_candidates_size(n) != 3 || strcmp(mk_candidates_get(n, 2), "ŋ") != 0 ||
        mk_candidates_get(n, 3) != NULL) {
        fail("candidates", "a repeated candidate is kept once");
    }
    for (i = 0; i < 3; i++) {
        mk_system_segment_distance(sys, mk_candidates_get(n, i), "p", NULL, &d[i]);
    }
    lo = d[0] < d[1] ? (d[0] < d[2] ? d[0] : d[2]) : (d[1] < d[2] ? d[1] : d[2]);
    hi = d[0] > d[1] ? (d[0] > d[2] ? d[0] : d[2]) : (d[1] > d[2] ? d[1] : d[2]);
    if (mk_candidates_compare_segment(n, "p", NULL, &c) != MK_OK || c.minimum != lo || c.maximum != hi ||
        fabs(c.mean - (d[0] + d[1] + d[2]) / 3.0) > 1e-12 || c.pairs != 3 || d[c.argmin_a] != lo ||
        d[c.argmax_a] != hi) {
        fail("candidates", "segment bounds");
    }
    if (mk_candidates_compare(n, s, NULL, &c) != MK_OK || c.pairs != 6) {
        fail("candidates", "set against set");
    } else {
        double best = 2.0;
        double worst = -1.0;

        for (i = 0; i < 3; i++) {
            for (j = 0; j < 2; j++) {
                double x = 0.0;

                mk_system_segment_distance(sys, mk_candidates_get(n, i), mk_candidates_get(s, j), NULL, &x);
                best = x < best ? x : best;
                worst = x > worst ? x : worst;
            }
        }
        if (c.minimum != best || c.maximum != worst) {
            fail("candidates", "set bounds");
        }
    }
    if (mk_candidates_new(sys, bad, 2, &none, &failed) != MK_ERR_UNKNOWN_GRAPHEME || failed != 1 ||
        none != NULL) {
        fail("candidates", "an unknown candidate is refused with its index");
    }
    if (mk_candidates_new(sys, nasals, 0, &none, NULL) != MK_ERR_INVALID_ARGUMENT) {
        fail("candidates", "an empty set is refused");
    }
    mk_candidates_free(n);
    mk_candidates_free(s);
    mk_candidates_free(NULL);
}

/* Natural classes: a two-by-two stop inventory has the whole set, the two
 * voicing classes, the two place classes and four singletons, and similarity
 * is shared over shared plus unshared classes. */
static void check_natural_classes(mk_registry *registry)
{
    static const char *const stops[] = {"p", "b", "t", "d", "p"};
    static const char *const bad[] = {"p", "str"};
    const mk_system *sys = NULL;
    mk_natural_classes *nc = NULL;
    mk_natural_classes *none = NULL;
    mk_natural_class_similarity sim;
    size_t failed = 99;
    size_t k;

    mk_natural_class_similarity_init(&sim);
    /* PHOIBLE is CC-BY-SA, so the cc-by data profile does not carry it. */
    if (strcmp(mk_data_profile(), "full") != 0) {
        return;
    }
    if (mk_registry_get_system(registry, "phoible", &sys) != MK_OK ||
        mk_natural_classes_new(sys, stops, 5, &nc, NULL) != MK_OK) {
        fail("natural classes", "construction");
        return;
    }
    if (mk_natural_classes_segment_count(nc) != 4 || strcmp(mk_natural_classes_segment(nc, 3), "d") != 0 ||
        mk_natural_classes_segment(nc, 4) != NULL) {
        fail("natural classes", "a repeated segment is kept once");
    }
    if (mk_natural_classes_count(nc) != 9) {
        fail("natural classes", "class count of a two-by-two inventory");
    }
    if (mk_natural_classes_similarity(nc, "p", "b", &sim) != MK_OK || sim.shared != 2 || sim.only_a != 2 ||
        sim.only_b != 2 || fabs(sim.similarity - 1.0 / 3.0) > 1e-12) {
        fail("natural classes", "similarity of p and b");
    }
    if (mk_natural_classes_similarity(nc, "p", "d", &sim) != MK_OK || sim.shared != 1) {
        fail("natural classes", "p and d share only the whole inventory");
    }
    if (mk_natural_classes_similarity(nc, "t", "t", &sim) != MK_OK || sim.similarity != 1.0) {
        fail("natural classes", "self-similarity");
    }
    if (mk_natural_classes_similarity(nc, "p", "k", &sim) != MK_ERR_UNKNOWN_GRAPHEME) {
        fail("natural classes", "a segment outside the inventory");
    }
    /* Every class is the extension of the features its members share. */
    for (k = 0; k < mk_natural_classes_count(nc); k++) {
        mk_string_list *members = NULL;
        mk_string_list *features = NULL;
        size_t i;

        if (mk_natural_classes_members(nc, k, &members) != MK_OK ||
            mk_natural_classes_features(nc, k, &features) != MK_OK || mk_string_list_size(features) == 0) {
            fail("natural classes", "members and features");
        } else {
            for (i = 0; i < 4; i++) {
                const char *seg = mk_natural_classes_segment(nc, i);
                mk_bundle *b = NULL;
                bool all = true;
                bool member = false;
                size_t f;
                size_t m;

                mk_bundle_from_grapheme(sys, seg, &b);
                for (f = 0; f < mk_string_list_size(features); f++) {
                    const char *text = mk_string_list_get(features, f);
                    const char *eq = strchr(text, '=');
                    char column[128];
                    char *cell = NULL;

                    if (eq == NULL || (size_t)(eq - text) >= sizeof(column)) {
                        all = false;
                        break;
                    }
                    memcpy(column, text, (size_t)(eq - text));
                    column[eq - text] = '\0';
                    mk_bundle_get(b, column, &cell);
                    all = all && cell != NULL && strcmp(cell, eq + 1) == 0;
                    mk_string_free(cell);
                }
                for (m = 0; m < mk_string_list_size(members); m++) {
                    member = member || strcmp(mk_string_list_get(members, m), seg) == 0;
                }
                mk_bundle_free(b);
                if (all != member) {
                    fail("natural classes", "a class is not the extension of its features");
                }
            }
        }
        mk_string_list_free(members);
        mk_string_list_free(features);
    }
    if (mk_natural_classes_new(sys, bad, 2, &none, &failed) == MK_OK || failed != 1 || none != NULL) {
        fail("natural classes", "a cluster is refused with its index");
    }
    if (mk_natural_classes_new(sys, stops, 0, &none, NULL) != MK_ERR_INVALID_ARGUMENT) {
        fail("natural classes", "an empty inventory is refused");
    }
    mk_natural_classes_free(nc);
    mk_natural_classes_free(NULL);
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
    check_reading(registry);
    check_candidates(registry);
    check_natural_classes(registry);

    mk_registry_free(registry);
    if (failures > 0) {
        printf("%d scoring check(s) failed\n", failures);
        return 1;
    }
    printf("scoring tests passed\n");
    return 0;
}
