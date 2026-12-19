/* R bindings for merkmal.
 *
 * Includes merkmal.h and nothing else from the C core, as the Python
 * extension and the WebAssembly adapter do
 * (docs/development/adr/0001-c-api-is-the-canonical-interface.md).
 *
 * Every function is called through .Call from R/. Strings cross the boundary
 * as UTF-8: inputs are translated with translateCharUTF8 and outputs marked
 * CE_UTF8. The vectorized functions never raise for a grapheme a system
 * refuses; they return a status per element and leave the policy (NA, warning
 * or error) to the R code. Library memory is always released before an R
 * error can unwind the stack. */

#define R_NO_REMAP
#include <R.h>
#include <Rinternals.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "merkmal.h"

/* ---- registries ------------------------------------------------------- */

/* A registry shared by the R objects that borrow from it. A bundle borrows a
 * system, so the registry must outlive every bundle; R runs finalizers in no
 * guaranteed order, so the registry is freed only when its own finalizer has
 * run and no bundle still holds it. */
typedef struct r_registry {
    mk_registry *registry;
    int holders;
    int released;
} r_registry;

static void r_registry_drop(r_registry *box)
{
    if (box != NULL && box->released && box->holders == 0) {
        mk_registry_free(box->registry);
        free(box);
    }
}

static void r_registry_finalize(SEXP ptr)
{
    r_registry *box = (r_registry *)R_ExternalPtrAddr(ptr);
    if (box == NULL) {
        return;
    }
    box->released = 1;
    R_ClearExternalPtr(ptr);
    r_registry_drop(box);
}

static void fail_status(mk_status status, const char *what)
{
    Rf_error("merkmal: %s: %s", what, mk_status_string(status));
}

/* Raises "merkmal: <message>; valid <what>: a, b, c". Frees `names`; the
 * message is built in R_alloc memory, which R releases after the error. */
static void fail_listing(const char *message, const char *what, mk_string_list *names)
{
    size_t length = strlen(message) + strlen(what) + 32;
    size_t i;
    char *text;

    for (i = 0; i < mk_string_list_size(names); i++) {
        length += strlen(mk_string_list_get(names, i)) + 2;
    }
    text = R_alloc(length, 1);
    snprintf(text, length, "merkmal: %s; valid %s: ", message, what);
    for (i = 0; i < mk_string_list_size(names); i++) {
        if (i > 0) {
            strcat(text, ", ");
        }
        strcat(text, mk_string_list_get(names, i));
    }
    mk_string_list_free(names);
    Rf_error("%s", text);
}

/* Raises with a diagnostic from the library naming what failed, or with the
 * status when there is none. Frees `diagnostic` first. */
static void fail_diagnostic(mk_status status, const char *what, char *diagnostic)
{
    const char *message = mk_status_string(status);

    if (diagnostic != NULL) {
        char *copy = R_alloc(strlen(diagnostic) + 1, 1);

        strcpy(copy, diagnostic);
        mk_string_free(diagnostic);
        message = copy;
    }
    Rf_error("merkmal: %s: %s", what, message);
}

/* What is wrong with a grapheme a call refused, or NULL when the status is
 * not about one grapheme; the words of the Python binding. */
static const char *grapheme_problem(mk_status status)
{
    switch (status) {
    case MK_ERR_UNKNOWN_GRAPHEME:
        return "unknown grapheme";
    case MK_ERR_PARSE:
        return "malformed grapheme";
    case MK_ERR_SOURCE_MARKER:
        return "source markup, not a sound:";
    case MK_ERR_UNSUPPORTED_MODEL:
        return "unsupported grapheme";
    default:
        return NULL;
    }
}

/* Raises for a grapheme a call refused, naming it and, when given, where it
 * was: "merkmal: what: unknown grapheme 'xx%' (graphemes[2])". */
static void fail_grapheme(mk_status status, const char *what, const char *grapheme, const char *position)
{
    const char *problem = grapheme_problem(status);

    if (problem == NULL) {
        fail_status(status, what);
    }
    if (position != NULL) {
        Rf_error("merkmal: %s: %s '%s' (%s)", what, problem, grapheme, position);
    }
    Rf_error("merkmal: %s: %s '%s'", what, problem, grapheme);
}

static r_registry *get_box(SEXP ptr)
{
    r_registry *box;
    if (TYPEOF(ptr) != EXTPTRSXP) {
        Rf_error("merkmal: not a registry");
    }
    box = (r_registry *)R_ExternalPtrAddr(ptr);
    if (box == NULL || box->registry == NULL) {
        Rf_error("merkmal: the registry has been released");
    }
    return box;
}

static const char *one_string(SEXP x, const char *what)
{
    if (!Rf_isString(x) || XLENGTH(x) != 1 || STRING_ELT(x, 0) == NA_STRING) {
        Rf_error("merkmal: %s must be a single string", what);
    }
    return Rf_translateCharUTF8(STRING_ELT(x, 0));
}

/* NULL or a single string. */
static const char *optional_string(SEXP x, const char *what)
{
    return Rf_isNull(x) ? NULL : one_string(x, what);
}

/* An unknown system is an error naming it and the systems of the registry. */
static const mk_system *get_system(SEXP reg, SEXP system)
{
    const mk_system *out = NULL;
    const char *name = Rf_isNull(system) ? mk_default_system() : one_string(system, "system");
    mk_registry *registry = get_box(reg)->registry;
    mk_status status = mk_registry_get_system(registry, name, &out);
    if (status != MK_OK) {
        mk_string_list *names = NULL;
        char message[192];

        if (mk_registry_list_systems(registry, &names) != MK_OK) {
            Rf_error("merkmal: unknown system '%s'", name);
        }
        snprintf(message, sizeof(message), "unknown system '%.100s'", name);
        fail_listing(message, "systems", names);
    }
    return out;
}

/* A weight preset by name, or NULL for the default weights; an unknown one
 * is an error naming it and the valid presets. */
static const char *checked_preset(SEXP weights)
{
    const char *preset = optional_string(weights, "node_weights");
    mk_string_list *names = NULL;
    char message[192];

    if (preset == NULL || mk_weight_preset_valid(preset)) {
        return preset;
    }
    if (mk_weight_presets(&names) != MK_OK) {
        Rf_error("merkmal: out of memory");
    }
    snprintf(message, sizeof(message), "unknown weight preset '%.100s'", preset);
    fail_listing(message, "presets", names);
    return NULL;
}

static SEXP mkutf8(const char *s)
{
    return Rf_mkCharCE(s, CE_UTF8);
}

/* An owned string list as a character vector; frees the list. */
static SEXP take_list(mk_string_list *list)
{
    size_t n = mk_string_list_size(list);
    SEXP out = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t)n));
    for (size_t i = 0; i < n; i++) {
        SET_STRING_ELT(out, (R_xlen_t)i, mkutf8(mk_string_list_get(list, i)));
    }
    mk_string_list_free(list);
    UNPROTECT(1);
    return out;
}

SEXP r_mk_build_info(void)
{
    SEXP out = PROTECT(Rf_allocVector(STRSXP, 3));
    SET_STRING_ELT(out, 0, Rf_mkChar(mk_version_string()));
    SET_STRING_ELT(out, 1, Rf_mkChar(mk_data_profile()));
    SET_STRING_ELT(out, 2, Rf_mkChar(mk_unicode_version()));
    UNPROTECT(1);
    return out;
}

SEXP r_mk_registry_new(void)
{
    r_registry *box = (r_registry *)calloc(1, sizeof *box);
    mk_status status;
    SEXP ptr;
    if (box == NULL) {
        Rf_error("merkmal: out of memory");
    }
    status = mk_registry_new_builtin(&box->registry);
    if (status != MK_OK) {
        free(box);
        fail_status(status, "creating the registry");
    }
    ptr = PROTECT(R_MakeExternalPtr(box, R_NilValue, R_NilValue));
    R_RegisterCFinalizerEx(ptr, r_registry_finalize, TRUE);
    UNPROTECT(1);
    return ptr;
}

SEXP r_mk_registry_add_model(SEXP reg, SEXP text)
{
    r_registry *box = get_box(reg);
    const char *model;
    char *diagnostic = NULL;
    mk_status status;
    char message[512];
    if (!Rf_isString(text) || XLENGTH(text) != 1 || STRING_ELT(text, 0) == NA_STRING) {
        Rf_error("merkmal: the model text must be a single string");
    }
    model = Rf_translateCharUTF8(STRING_ELT(text, 0));
    status = mk_registry_add_model_text(box->registry, model, strlen(model), NULL, &diagnostic);
    if (status == MK_OK) {
        return R_NilValue;
    }
    snprintf(message, sizeof message, "%s%s%s", mk_status_string(status), diagnostic != NULL ? ": " : "", diagnostic != NULL ? diagnostic : "");
    mk_string_free(diagnostic);
    Rf_error("merkmal: the model was not added: %s", message);
    return R_NilValue;
}

SEXP r_mk_weight_presets(void)
{
    mk_string_list *list = NULL;
    mk_status status = mk_weight_presets(&list);
    if (status != MK_OK) {
        fail_status(status, "weight presets");
    }
    return take_list(list);
}

SEXP r_mk_list_systems(SEXP reg)
{
    mk_string_list *list = NULL;
    mk_status status = mk_registry_list_systems(get_box(reg)->registry, &list);
    if (status != MK_OK) {
        fail_status(status, "listing systems");
    }
    return take_list(list);
}

SEXP r_mk_system_kind(SEXP reg, SEXP system)
{
    const char *kind = NULL;
    mk_status status = mk_system_kind(get_system(reg, system), &kind);
    if (status != MK_OK) {
        fail_status(status, "system kind");
    }
    return Rf_mkString(kind);
}

SEXP r_mk_fingerprint(SEXP reg, SEXP system)
{
    char *payload = NULL;
    char *digest = NULL;
    SEXP out;
    mk_status status = mk_system_semantic_fingerprint(get_system(reg, system), &payload, &digest);
    if (status != MK_OK) {
        fail_status(status, "fingerprint");
    }
    out = PROTECT(Rf_allocVector(STRSXP, 2));
    SET_STRING_ELT(out, 0, mkutf8(payload));
    SET_STRING_ELT(out, 1, mkutf8(digest));
    mk_string_free(payload);
    mk_string_free(digest);
    UNPROTECT(1);
    return out;
}

SEXP r_mk_inventory(SEXP reg, SEXP system)
{
    mk_string_list *list = NULL;
    mk_status status = mk_system_inventory(get_system(reg, system), &list);
    if (status != MK_OK) {
        fail_status(status, "inventory");
    }
    return take_list(list);
}

SEXP r_mk_vector_labels(SEXP reg, SEXP system)
{
    mk_string_list *list = NULL;
    mk_status status = mk_system_vector_labels(get_system(reg, system), &list);
    if (status != MK_OK) {
        fail_status(status, "vector labels");
    }
    return take_list(list);
}

/* ---- per-grapheme functions -------------------------------------------- */

/* The status of each element as its stable English label, "ok" for MK_OK. */
static SEXP status_label(mk_status status)
{
    return Rf_mkChar(status == MK_OK ? "ok" : mk_status_string(status));
}

SEXP r_mk_is_segment(SEXP reg, SEXP system, SEXP x)
{
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(x);
    SEXP out = PROTECT(Rf_allocVector(LGLSXP, n));
    for (R_xlen_t i = 0; i < n; i++) {
        bool ok = false;
        if (STRING_ELT(x, i) == NA_STRING) {
            LOGICAL(out)
            [i] = NA_LOGICAL;
            continue;
        }
        /* Every status but MK_OK is a refusal here, as in is_segment(). */
        if (mk_system_is_segment(sys, Rf_translateCharUTF8(STRING_ELT(x, i)), &ok) != MK_OK) {
            ok = false;
        }
        LOGICAL(out)
        [i] = ok ? TRUE : FALSE;
    }
    UNPROTECT(1);
    return out;
}

/* list(features = list of character vectors or NULL, status = character) */
SEXP r_mk_features(SEXP reg, SEXP system, SEXP x)
{
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(x);
    SEXP features = PROTECT(Rf_allocVector(VECSXP, n));
    SEXP statuses = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 2));
    for (R_xlen_t i = 0; i < n; i++) {
        mk_string_list *list = NULL;
        mk_status status;
        if (STRING_ELT(x, i) == NA_STRING) {
            SET_STRING_ELT(statuses, i, NA_STRING);
            continue;
        }
        status = mk_system_grapheme_features(sys, Rf_translateCharUTF8(STRING_ELT(x, i)), &list);
        SET_STRING_ELT(statuses, i, status_label(status));
        if (status == MK_OK) {
            SET_VECTOR_ELT(features, i, take_list(list));
        } else {
            mk_string_list_free(list);
        }
    }
    SET_VECTOR_ELT(out, 0, features);
    SET_VECTOR_ELT(out, 1, statuses);
    UNPROTECT(3);
    return out;
}

/* list(status, valid_prefix, offset, offending) */
SEXP r_mk_diagnose(SEXP reg, SEXP system, SEXP x)
{
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(x);
    SEXP status = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP prefix = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP offset = PROTECT(Rf_allocVector(INTSXP, n));
    SEXP offending = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 4));
    for (R_xlen_t i = 0; i < n; i++) {
        mk_diagnosis d;
        const char *g;
        mk_status rc;
        char *head;

        if (STRING_ELT(x, i) == NA_STRING) {
            SET_STRING_ELT(status, i, NA_STRING);
            SET_STRING_ELT(prefix, i, NA_STRING);
            INTEGER(offset)
            [i] = NA_INTEGER;
            SET_STRING_ELT(offending, i, NA_STRING);
            continue;
        }
        g = Rf_translateCharUTF8(STRING_ELT(x, i));
        mk_diagnosis_init(&d);
        rc = mk_system_diagnose(sys, g, &d);
        if (rc != MK_OK) {
            fail_status(rc, "diagnose");
        }
        head = R_alloc(d.valid_prefix_bytes + 1, 1);
        memcpy(head, g, d.valid_prefix_bytes);
        head[d.valid_prefix_bytes] = '\0';
        SET_STRING_ELT(status, i, status_label(d.status));
        SET_STRING_ELT(prefix, i, mkutf8(head));
        INTEGER(offset)
        [i] = (int)d.offending_offset;
        SET_STRING_ELT(offending, i, mkutf8(d.offending));
    }
    SET_VECTOR_ELT(out, 0, status);
    SET_VECTOR_ELT(out, 1, prefix);
    SET_VECTOR_ELT(out, 2, offset);
    SET_VECTOR_ELT(out, 3, offending);
    UNPROTECT(5);
    return out;
}

/* list(status, path, read_as, kinds, steps); kinds and steps are lists of
 * character vectors, one per grapheme. */
SEXP r_mk_reading(SEXP reg, SEXP system, SEXP x)
{
    static const mk_reading_kind kinds[] = {
        MK_READING_ENCODING, MK_READING_ALIAS, MK_READING_POLICY, MK_READING_PROJECTION
    };
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(x);
    SEXP status = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP path = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP read_as = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP kind_col = PROTECT(Rf_allocVector(VECSXP, n));
    SEXP step_col = PROTECT(Rf_allocVector(VECSXP, n));
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 5));
    for (R_xlen_t i = 0; i < n; i++) {
        mk_reading r;
        mk_status rc;
        size_t k;
        size_t count = 0;
        SEXP ks;
        SEXP st;

        mk_reading_init(&r);
        if (STRING_ELT(x, i) == NA_STRING) {
            SET_STRING_ELT(status, i, NA_STRING);
            SET_STRING_ELT(path, i, NA_STRING);
            SET_STRING_ELT(read_as, i, NA_STRING);
            SET_VECTOR_ELT(kind_col, i, Rf_allocVector(STRSXP, 0));
            SET_VECTOR_ELT(step_col, i, Rf_allocVector(STRSXP, 0));
            continue;
        }
        rc = mk_system_reading(sys, Rf_translateCharUTF8(STRING_ELT(x, i)), &r);
        if (rc != MK_OK) {
            mk_reading_clear(&r);
            fail_status(rc, "reading");
        }
        SET_STRING_ELT(status, i, status_label(r.status));
        SET_STRING_ELT(path, i, Rf_mkChar(r.path));
        SET_STRING_ELT(read_as, i, r.read_as != NULL ? mkutf8(r.read_as) : NA_STRING);
        for (k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
            count += (r.kinds & (unsigned)kinds[k]) ? 1u : 0u;
        }
        ks = Rf_allocVector(STRSXP, (R_xlen_t)count);
        SET_VECTOR_ELT(kind_col, i, ks);
        count = 0;
        for (k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
            if (r.kinds & (unsigned)kinds[k]) {
                SET_STRING_ELT(ks, (R_xlen_t)count++, Rf_mkChar(mk_reading_kind_string(kinds[k])));
            }
        }
        st = Rf_allocVector(STRSXP, (R_xlen_t)mk_string_list_size(r.steps));
        SET_VECTOR_ELT(step_col, i, st);
        for (k = 0; k < mk_string_list_size(r.steps); k++) {
            SET_STRING_ELT(st, (R_xlen_t)k, mkutf8(mk_string_list_get(r.steps, k)));
        }
        mk_reading_clear(&r);
    }
    SET_VECTOR_ELT(out, 0, status);
    SET_VECTOR_ELT(out, 1, path);
    SET_VECTOR_ELT(out, 2, read_as);
    SET_VECTOR_ELT(out, 3, kind_col);
    SET_VECTOR_ELT(out, 4, step_col);
    UNPROTECT(6);
    return out;
}

/* The missing-value policy from an optional string; NULL is the system's own. */
static mk_missing_policy missing_policy(SEXP missing)
{
    const char *label = optional_string(missing, "missing");
    mk_missing_policy policy = MK_MISSING_DEFAULT;

    /* "system", "joint", "half" or "full": the C labels but for the
     * default, which `missing` calls "system". */
    if (label != NULL &&
        (strcmp(label, "skip") == 0 || strcmp(label, "default") == 0 ||
         mk_missing_policy_from_string(label, &policy) != MK_OK)) {
        Rf_error("merkmal: unknown missing-value policy '%s' (system, joint, half, full)", label);
    }
    return policy;
}

/* A cell policy from an optional string; NULL follows `missing`. */
static mk_missing_policy cell_policy(SEXP value, const char *name)
{
    const char *label = optional_string(value, name);
    mk_missing_policy policy = MK_MISSING_DEFAULT;

    /* "skip", "half" or "full": joint is spelled "skip" here, and following
     * `missing` is leaving the argument NULL. */
    if (label != NULL &&
        (strcmp(label, "joint") == 0 || mk_missing_policy_from_string(label, &policy) != MK_OK ||
         policy == MK_MISSING_DEFAULT)) {
        Rf_error("merkmal: invalid %s policy '%s' (skip, half, full)", name, label);
    }
    return policy;
}

/* The three policies of `options` from list(missing, unknown, inapplicable),
 * as the R wrappers pass them; NULL for the defaults. */
static void score_policies(SEXP policies, mk_score_options *options)
{
    if (Rf_isNull(policies)) {
        return;
    }
    if (TYPEOF(policies) != VECSXP || XLENGTH(policies) != 3) {
        Rf_error("merkmal: internal error: expected list(missing, unknown, inapplicable)");
    }
    options->missing = missing_policy(VECTOR_ELT(policies, 0));
    options->unknown = cell_policy(VECTOR_ELT(policies, 1), "unknown");
    options->inapplicable = cell_policy(VECTOR_ELT(policies, 2), "inapplicable");
}

/* Pairwise over equal-length a and b (recycled in R). list(distance, coverage,
 * comparability, status, numerator, denominator, dimensions_declared,
 * dimensions_either, dimensions_both, dimensions_compared,
 * joint_specification, composite) */
SEXP r_mk_distance(SEXP reg, SEXP system, SEXP a, SEXP b, SEXP weights, SEXP missing)
{
    static const char *const names[] = {
        "distance",
        "coverage",
        "comparability",
        "status",
        "numerator",
        "denominator",
        "dimensions_declared",
        "dimensions_either",
        "dimensions_both",
        "dimensions_compared",
        "joint_specification",
        "composite",
    };
    const mk_system *sys = get_system(reg, system);
    mk_score_options options;
    R_xlen_t n = XLENGTH(a);
    SEXP out;
    SEXP col[12];
    int k;

    mk_score_options_init(&options);
    options.node_weights = checked_preset(weights);
    score_policies(missing, &options);
    if (XLENGTH(b) != n) {
        Rf_error("merkmal: a and b must have the same length");
    }
    out = PROTECT(Rf_allocVector(VECSXP, 12));
    for (k = 0; k < 12; k++) {
        SEXPTYPE type = (k == 2 || k == 3) ? STRSXP : (k >= 6 && k <= 9) ? INTSXP
            : k == 11                                                    ? LGLSXP
                                                                         : REALSXP;
        col[k] = Rf_allocVector(type, n);
        SET_VECTOR_ELT(out, k, col[k]);
    }
    {
        SEXP nm = PROTECT(Rf_allocVector(STRSXP, 12));
        for (k = 0; k < 12; k++) {
            SET_STRING_ELT(nm, k, Rf_mkChar(names[k]));
        }
        Rf_setAttrib(out, R_NamesSymbol, nm);
        UNPROTECT(1);
    }
    for (R_xlen_t i = 0; i < n; i++) {
        mk_segment_comparison d;
        mk_status status = MK_OK;
        bool ok;

        mk_segment_comparison_init(&d);
        if (STRING_ELT(a, i) == NA_STRING || STRING_ELT(b, i) == NA_STRING) {
            ok = false;
            SET_STRING_ELT(col[3], i, NA_STRING);
        } else {
            status = mk_system_segment_compare(
                sys, Rf_translateCharUTF8(STRING_ELT(a, i)), Rf_translateCharUTF8(STRING_ELT(b, i)), &options, &d
            );
            ok = status == MK_OK;
            SET_STRING_ELT(col[3], i, status_label(status));
        }
        REAL(col[0])
        [i] = ok ? d.distance : NA_REAL;
        REAL(col[1])
        [i] = ok ? d.coverage : NA_REAL;
        SET_STRING_ELT(col[2], i, ok ? Rf_mkChar(mk_comparability_string(d.comparability)) : NA_STRING);
        REAL(col[4])
        [i] = ok ? d.numerator : NA_REAL;
        REAL(col[5])
        [i] = ok ? d.denominator : NA_REAL;
        INTEGER(col[6])
        [i] = ok ? (int)d.dimensions_declared : NA_INTEGER;
        INTEGER(col[7])
        [i] = ok ? (int)d.dimensions_either : NA_INTEGER;
        INTEGER(col[8])
        [i] = ok ? (int)d.dimensions_both : NA_INTEGER;
        INTEGER(col[9])
        [i] = ok ? (int)d.dimensions_compared : NA_INTEGER;
        REAL(col[10])
        [i] = ok ? d.joint_specification : NA_REAL;
        LOGICAL(col[11])
        [i] = ok ? (int)d.composite : NA_LOGICAL;
    }
    UNPROTECT(1);
    return out;
}

/* Every pair of x, as a symmetric matrix, scored by the library in one call
 * with each grapheme resolved once. A grapheme the system cannot read is NA
 * in its row and column, as is a pair the system refuses to score (NaN from
 * mk_segment_distance_matrix). list(matrix, status per grapheme) */
SEXP r_mk_distance_matrix(SEXP reg, SEXP system, SEXP x, SEXP weights, SEXP missing)
{
    const mk_system *sys = get_system(reg, system);
    const char *preset = checked_preset(weights);
    mk_score_options options;
    R_xlen_t n = XLENGTH(x);
    mk_segment **segments;
    const mk_segment **read;
    R_xlen_t *where;
    double *sub;
    size_t count = 0;
    mk_status status = MK_OK;

    mk_score_options_init(&options);
    if (n > INT_MAX) {
        Rf_error("merkmal: input exceeds R matrix row limit");
    }
    options.node_weights = preset;
    score_policies(missing, &options);
    SEXP m = PROTECT(Rf_allocMatrix(REALSXP, (int)n, (int)n));
    SEXP st = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 2));
    double *v = REAL(m);
    /* R_alloc'd scratch is released when the call returns, error or not; the
     * segments are freed below before anything can raise. */
    segments = (mk_segment **)R_alloc((size_t)n + 1, sizeof(*segments));
    read = (const mk_segment **)R_alloc((size_t)n + 1, sizeof(*read));
    where = (R_xlen_t *)R_alloc((size_t)n + 1, sizeof(*where));
    for (R_xlen_t i = 0; i < n; i++) {
        segments[i] = NULL;
    }
    for (R_xlen_t i = 0; i < n; i++) {
        if (STRING_ELT(x, i) == NA_STRING) {
            SET_STRING_ELT(st, i, NA_STRING);
            continue;
        }
        status = mk_segment_new(sys, Rf_translateCharUTF8(STRING_ELT(x, i)), &segments[i]);
        if (status == MK_ERR_OOM) {
            break;
        }
        SET_STRING_ELT(st, i, status_label(status));
        if (status == MK_OK) {
            where[count] = i;
            read[count++] = segments[i];
        }
        status = MK_OK;
    }
    sub = status == MK_OK ? (double *)R_alloc(count * count + 1, sizeof(*sub)) : NULL;
    if (status == MK_OK) {
        status = mk_segment_distance_matrix(read, count, NULL, 0, &options, sub, NULL);
    }
    for (R_xlen_t i = 0; i < n; i++) {
        mk_segment_free(segments[i]);
    }
    if (status != MK_OK) {
        fail_status(status, "distance_matrix");
    }
    for (R_xlen_t k = 0; k < n * n; k++) {
        v[k] = NA_REAL;
    }
    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < count; j++) {
            double d = sub[i * count + j];

            v[where[i] + where[j] * n] = ISNAN(d) ? NA_REAL : d;
        }
    }
    SET_VECTOR_ELT(out, 0, m);
    SET_VECTOR_ELT(out, 1, st);
    UNPROTECT(3);
    return out;
}

/* One row per grapheme, NA rows for refusals. list(matrix, status) */
SEXP r_mk_feature_vectors(SEXP reg, SEXP system, SEXP x)
{
    const mk_system *sys = get_system(reg, system);
    size_t width = 0;
    R_xlen_t n = XLENGTH(x);
    mk_status status = mk_system_vector_width(sys, &width);
    SEXP m;
    SEXP st;
    SEXP out;
    double *row;
    if (status != MK_OK) {
        fail_status(status, "vector width");
    }
    if (n > INT_MAX || width > (size_t)INT_MAX) {
        Rf_error("merkmal: input exceeds R matrix dimension limit");
    }
    m = PROTECT(Rf_allocMatrix(REALSXP, (int)n, (int)width));
    st = PROTECT(Rf_allocVector(STRSXP, n));
    out = PROTECT(Rf_allocVector(VECSXP, 2));
    row = (double *)R_alloc(width > 0 ? width : 1, sizeof(double));
    for (R_xlen_t i = 0; i < n; i++) {
        size_t written = 0;
        if (STRING_ELT(x, i) == NA_STRING) {
            status = MK_ERR_INVALID_ARGUMENT;
            SET_STRING_ELT(st, i, NA_STRING);
        } else {
            status = mk_system_feature_vector(sys, Rf_translateCharUTF8(STRING_ELT(x, i)), row, width, &written);
            SET_STRING_ELT(st, i, status_label(status));
        }
        for (size_t k = 0; k < width; k++) {
            REAL(m)
            [i + (R_xlen_t)k * n] = status == MK_OK && k < written ? row[k] : NA_REAL;
        }
    }
    SET_VECTOR_ELT(out, 0, m);
    SET_VECTOR_ELT(out, 1, st);
    UNPROTECT(3);
    return out;
}

/* ---- strings and tokenization ------------------------------------------ */

typedef mk_status (*string_fn)(const char *, char **);

static mk_status nfc(const char *in, char **out)
{
    return mk_unicode_normalize(in, MK_NFC, out);
}

static mk_status nfd(const char *in, char **out)
{
    return mk_unicode_normalize(in, MK_NFD, out);
}

static SEXP map_strings(SEXP x, string_fn fn, const char *what)
{
    R_xlen_t n = XLENGTH(x);
    SEXP out = PROTECT(Rf_allocVector(STRSXP, n));
    for (R_xlen_t i = 0; i < n; i++) {
        char *s = NULL;
        mk_status status;
        if (STRING_ELT(x, i) == NA_STRING) {
            SET_STRING_ELT(out, i, NA_STRING);
            continue;
        }
        status = fn(Rf_translateCharUTF8(STRING_ELT(x, i)), &s);
        if (status != MK_OK) {
            mk_string_free(s);
            fail_status(status, what);
        }
        SET_STRING_ELT(out, i, mkutf8(s));
        mk_string_free(s);
    }
    UNPROTECT(1);
    return out;
}

SEXP r_mk_normalize(SEXP x)
{
    return map_strings(x, mk_normalize_grapheme, "normalize");
}

SEXP r_mk_unicode_normalize(SEXP x, SEXP form)
{
    const char *f = one_string(form, "form");
    if (strcmp(f, "NFC") == 0) {
        return map_strings(x, nfc, "unicode_normalize");
    }
    if (strcmp(f, "NFD") == 0) {
        return map_strings(x, nfd, "unicode_normalize");
    }
    Rf_error("merkmal: form must be \"NFC\" or \"NFD\"");
    return R_NilValue;
}

SEXP r_mk_ascii_chao_digits(SEXP x)
{
    return map_strings(x, mk_ascii_chao_digits, "ascii_chao_digits");
}

typedef mk_status (*split_fn)(const char *, mk_string_list **);

static SEXP map_splits(SEXP x, split_fn fn, const mk_system *sys, const char *what)
{
    R_xlen_t n = XLENGTH(x);
    SEXP out = PROTECT(Rf_allocVector(VECSXP, n));
    for (R_xlen_t i = 0; i < n; i++) {
        mk_string_list *list = NULL;
        mk_status status;
        const char *text;
        if (STRING_ELT(x, i) == NA_STRING) {
            SET_VECTOR_ELT(out, i, Rf_ScalarString(NA_STRING));
            continue;
        }
        text = Rf_translateCharUTF8(STRING_ELT(x, i));
        status = sys != NULL ? mk_system_tokenize_ipa(sys, text, &list) : fn(text, &list);
        if (status != MK_OK) {
            mk_string_list_free(list);
            fail_status(status, what);
        }
        SET_VECTOR_ELT(out, i, take_list(list));
    }
    UNPROTECT(1);
    return out;
}

SEXP r_mk_segment_ipa(SEXP x)
{
    return map_splits(x, mk_tokenize_ipa, NULL, "segment_ipa");
}

SEXP r_mk_segment_ipa_merged(SEXP x)
{
    return map_splits(x, mk_tokenize_ipa_merged, NULL, "segment_ipa_merged");
}

SEXP r_mk_system_segment_ipa(SEXP reg, SEXP system, SEXP x)
{
    return map_splits(x, NULL, get_system(reg, system), "system_segment_ipa");
}

/* A character vector of segments in, the merged segments out. */
SEXP r_mk_merge_tone_digits(SEXP segments)
{
    R_xlen_t n = XLENGTH(segments);
    const char **items = (const char **)R_alloc(n > 0 ? (size_t)n : 1, sizeof(char *));
    mk_string_list *in = NULL;
    mk_string_list *merged = NULL;
    mk_status status;
    for (R_xlen_t i = 0; i < n; i++) {
        if (STRING_ELT(segments, i) == NA_STRING) {
            Rf_error("merkmal: segments must not contain NA");
        }
        items[i] = Rf_translateCharUTF8(STRING_ELT(segments, i));
    }
    status = mk_string_list_new(items, (size_t)n, &in);
    if (status != MK_OK) {
        fail_status(status, "merge_tone_digits");
    }
    status = mk_merge_tone_digits(in, &merged);
    mk_string_list_free(in);
    if (status != MK_OK) {
        mk_string_list_free(merged);
        fail_status(status, "merge_tone_digits");
    }
    return take_list(merged);
}

/* list(base, tone, status) */
SEXP r_mk_split_tone(SEXP x)
{
    R_xlen_t n = XLENGTH(x);
    SEXP base = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP tone = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP st = PROTECT(Rf_allocVector(STRSXP, n));
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 3));
    for (R_xlen_t i = 0; i < n; i++) {
        char *b = NULL;
        char *t = NULL;
        mk_status status;
        if (STRING_ELT(x, i) == NA_STRING) {
            SET_STRING_ELT(base, i, NA_STRING);
            SET_STRING_ELT(tone, i, NA_STRING);
            SET_STRING_ELT(st, i, NA_STRING);
            continue;
        }
        status = mk_split_tone(Rf_translateCharUTF8(STRING_ELT(x, i)), &b, &t);
        SET_STRING_ELT(base, i, status == MK_OK ? mkutf8(b) : NA_STRING);
        SET_STRING_ELT(tone, i, status == MK_OK && t != NULL ? mkutf8(t) : NA_STRING);
        SET_STRING_ELT(st, i, status_label(status));
        mk_string_free(b);
        mk_string_free(t);
    }
    SET_VECTOR_ELT(out, 0, base);
    SET_VECTOR_ELT(out, 1, tone);
    SET_VECTOR_ELT(out, 2, st);
    UNPROTECT(4);
    return out;
}

/* ---- the geometry ------------------------------------------------------ */

SEXP r_mk_feature_distance(SEXP a, SEXP b)
{
    int hops = 0;
    mk_status status = mk_feature_distance(one_string(a, "feature a"), one_string(b, "feature b"), &hops);
    if (status == MK_ERR_NO_TREE_PATH) {
        return Rf_ScalarInteger(NA_INTEGER);
    }
    if (status != MK_OK) {
        fail_status(status, "feature_distance");
    }
    return Rf_ScalarInteger(hops);
}

static mk_feature_view view_of(SEXP x, const char ***store)
{
    mk_feature_view view;
    R_xlen_t n = XLENGTH(x);
    *store = (const char **)R_alloc(n > 0 ? (size_t)n : 1, sizeof(char *));
    for (R_xlen_t i = 0; i < n; i++) {
        if (STRING_ELT(x, i) == NA_STRING) {
            Rf_error("merkmal: feature sets must not contain NA");
        }
        (*store)[i] = Rf_translateCharUTF8(STRING_ELT(x, i));
    }
    view.features = *store;
    view.count = (size_t)n;
    return view;
}

SEXP r_mk_sound_distance(SEXP a, SEXP b, SEXP weights)
{
    const char **sa;
    const char **sb;
    double d = 0.0;
    mk_feature_view va = view_of(a, &sa);
    mk_feature_view vb = view_of(b, &sb);
    mk_score_options options;
    mk_status status;

    mk_score_options_init(&options);
    options.node_weights = checked_preset(weights);
    status = mk_sound_distance(va, vb, &options, &d);
    if (status != MK_OK) {
        fail_status(status, "sound_distance");
    }
    return Rf_ScalarReal(d);
}

/* ---- abstract segments (bundles) --------------------------------------- */

typedef struct r_bundle {
    mk_bundle *bundle;
    r_registry *owner;
} r_bundle;

static void r_bundle_finalize(SEXP ptr)
{
    r_bundle *rb = (r_bundle *)R_ExternalPtrAddr(ptr);
    if (rb == NULL) {
        return;
    }
    mk_bundle_free(rb->bundle);
    rb->owner->holders--;
    r_registry_drop(rb->owner);
    free(rb);
    R_ClearExternalPtr(ptr);
}

static SEXP wrap_bundle(mk_bundle *bundle, r_registry *owner, SEXP reg)
{
    r_bundle *rb = (r_bundle *)calloc(1, sizeof *rb);
    SEXP ptr;
    if (rb == NULL) {
        mk_bundle_free(bundle);
        Rf_error("merkmal: out of memory");
    }
    rb->bundle = bundle;
    rb->owner = owner;
    owner->holders++;
    ptr = PROTECT(R_MakeExternalPtr(rb, R_NilValue, reg));
    R_RegisterCFinalizerEx(ptr, r_bundle_finalize, TRUE);
    UNPROTECT(1);
    return ptr;
}

static r_bundle *get_bundle(SEXP ptr)
{
    r_bundle *rb;
    if (TYPEOF(ptr) != EXTPTRSXP) {
        Rf_error("merkmal: not an abstract segment");
    }
    rb = (r_bundle *)R_ExternalPtrAddr(ptr);
    if (rb == NULL) {
        Rf_error("merkmal: the abstract segment has been released");
    }
    return rb;
}

SEXP r_mk_bundle_new(SEXP reg, SEXP system, SEXP text)
{
    r_registry *box = get_box(reg);
    const mk_system *sys = get_system(reg, system);
    const char *t = optional_string(text, "text");
    mk_bundle *bundle = NULL;
    char *diagnostic = NULL;
    mk_status status = (t == NULL || t[0] == '\0') ? mk_bundle_new(sys, &bundle) : mk_bundle_from_text(sys, t, &bundle, &diagnostic);
    if (status != MK_OK) {
        mk_bundle_free(bundle);
        fail_diagnostic(status, "abstract_segment", diagnostic);
    }
    return wrap_bundle(bundle, box, reg);
}

SEXP r_mk_bundle_from_grapheme(SEXP reg, SEXP system, SEXP grapheme)
{
    r_registry *box = get_box(reg);
    const mk_system *sys = get_system(reg, system);
    mk_bundle *bundle = NULL;
    const char *g = one_string(grapheme, "grapheme");
    mk_status status = mk_bundle_from_grapheme(sys, g, &bundle);
    if (status != MK_OK) {
        mk_bundle_free(bundle);
        fail_grapheme(status, "abstract_segment_from_grapheme", g, NULL);
    }
    return wrap_bundle(bundle, box, reg);
}

SEXP r_mk_bundle_text(SEXP ptr)
{
    char *text = NULL;
    SEXP out;
    mk_status status = mk_bundle_to_text(get_bundle(ptr)->bundle, &text);
    if (status != MK_OK) {
        fail_status(status, "abstract segment text");
    }
    out = PROTECT(Rf_allocVector(STRSXP, 1));
    SET_STRING_ELT(out, 0, mkutf8(text));
    mk_string_free(text);
    UNPROTECT(1);
    return out;
}

SEXP r_mk_bundle_columns(SEXP ptr)
{
    const mk_bundle *bundle = get_bundle(ptr)->bundle;
    size_t n = 0;
    SEXP out;
    mk_status status = mk_bundle_column_count(bundle, &n);
    if (status != MK_OK) {
        fail_status(status, "abstract segment columns");
    }
    out = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t)n));
    for (size_t i = 0; i < n; i++) {
        const char *name = NULL;
        status = mk_bundle_column_name(bundle, i, &name);
        if (status != MK_OK) {
            fail_status(status, "abstract segment column");
        }
        SET_STRING_ELT(out, (R_xlen_t)i, mkutf8(name));
    }
    UNPROTECT(1);
    return out;
}

SEXP r_mk_bundle_column_values(SEXP ptr, SEXP column)
{
    mk_string_list *list = NULL;
    mk_status status = mk_bundle_column_values(get_bundle(ptr)->bundle, one_string(column, "column"), &list);
    if (status != MK_OK) {
        fail_status(status, "column values");
    }
    return take_list(list);
}

SEXP r_mk_bundle_get(SEXP ptr, SEXP column)
{
    char *cell = NULL;
    SEXP out;
    mk_status status = mk_bundle_get(get_bundle(ptr)->bundle, one_string(column, "column"), &cell);
    if (status != MK_OK) {
        fail_status(status, "cell");
    }
    out = PROTECT(Rf_allocVector(STRSXP, 1));
    SET_STRING_ELT(out, 0, mkutf8(cell));
    mk_string_free(cell);
    UNPROTECT(1);
    return out;
}

SEXP r_mk_bundle_compare(SEXP a, SEXP b, SEXP weights)
{
    mk_bundle_comparison cmp;
    mk_score_options options;
    SEXP out;
    SEXP names;
    mk_status status;

    mk_bundle_comparison_init(&cmp);
    mk_score_options_init(&options);
    options.node_weights = checked_preset(weights);
    status = mk_bundle_compare(get_bundle(a)->bundle, get_bundle(b)->bundle, &options, &cmp);
    if (status != MK_OK) {
        fail_status(status, "compare");
    }
    out = PROTECT(Rf_allocVector(VECSXP, 5));
    names = PROTECT(Rf_allocVector(STRSXP, 5));
    SET_VECTOR_ELT(out, 0, Rf_ScalarReal(cmp.distance));
    SET_VECTOR_ELT(out, 1, Rf_ScalarReal(cmp.coverage));
    SET_VECTOR_ELT(out, 2, Rf_ScalarReal(cmp.minimum));
    SET_VECTOR_ELT(out, 3, Rf_ScalarReal(cmp.maximum));
    SET_VECTOR_ELT(out, 4, Rf_mkString(mk_comparability_string(cmp.comparability)));
    SET_STRING_ELT(names, 0, Rf_mkChar("distance"));
    SET_STRING_ELT(names, 1, Rf_mkChar("coverage"));
    SET_STRING_ELT(names, 2, Rf_mkChar("minimum"));
    SET_STRING_ELT(names, 3, Rf_mkChar("maximum"));
    SET_STRING_ELT(names, 4, Rf_mkChar("comparability"));
    Rf_setAttrib(out, R_NamesSymbol, names);
    UNPROTECT(2);
    return out;
}

SEXP r_mk_bundle_compatible(SEXP ptr, SEXP x)
{
    const mk_bundle *bundle = get_bundle(ptr)->bundle;
    R_xlen_t n = XLENGTH(x);
    SEXP out = PROTECT(Rf_allocVector(LGLSXP, n));
    for (R_xlen_t i = 0; i < n; i++) {
        bool ok = false;
        if (STRING_ELT(x, i) == NA_STRING ||
            mk_bundle_compatible(bundle, Rf_translateCharUTF8(STRING_ELT(x, i)), &ok) != MK_OK) {
            LOGICAL(out)
            [i] = STRING_ELT(x, i) == NA_STRING ? NA_LOGICAL : FALSE;
            continue;
        }
        LOGICAL(out)
        [i] = ok ? TRUE : FALSE;
    }
    UNPROTECT(1);
    return out;
}

/* A character vector as an array of UTF-8 strings, allocated with R_alloc;
 * NA is an error naming `what`. */
static const char **r_strings(SEXP x, const char *what)
{
    R_xlen_t n = XLENGTH(x);
    const char **items = (const char **)R_alloc((size_t)n + 1, sizeof(*items));

    for (R_xlen_t i = 0; i < n; i++) {
        if (STRING_ELT(x, i) == NA_STRING) {
            Rf_error("merkmal: %s: NA", what);
        }
        items[i] = Rf_translateCharUTF8(STRING_ELT(x, i));
    }
    return items;
}

/* Raises for a failed call over graphemes, naming the first that failed. */
static void fail_graphemes(mk_status status, const char *what, const char **items, R_xlen_t n, size_t failed)
{
    if (status != MK_OK && status != MK_ERR_OOM && (R_xlen_t)failed < n) {
        char position[64];

        snprintf(position, sizeof(position), "graphemes[%lld]", (long long)failed + 1);
        fail_grapheme(status, what, items[failed], position);
    }
    fail_status(status, what);
}

/* The compatible graphemes, ranked by mean dissimilarity to `anchors` (a
 * character vector, possibly empty) or in inventory order. */
SEXP r_mk_bundle_compatible_graphemes(SEXP ptr, SEXP anchors)
{
    mk_string_list *list = NULL;
    R_xlen_t n = Rf_isNull(anchors) ? 0 : XLENGTH(anchors);
    const char **items = n > 0 ? r_strings(anchors, "anchor") : NULL;
    mk_status status = mk_bundle_compatible_graphemes(get_bundle(ptr)->bundle, items, (size_t)n, &list);
    if (status != MK_OK) {
        fail_status(status, "compatible graphemes");
    }
    return take_list(list);
}

SEXP r_mk_matching(SEXP reg, SEXP system, SEXP query, SEXP exact)
{
    const mk_system *sys = get_system(reg, system);
    mk_string_list *list = NULL;
    char *diagnostic = NULL;
    mk_status status = mk_system_matching(sys, one_string(query, "query"), Rf_asLogical(exact) == TRUE, &list, &diagnostic);
    if (status != MK_OK) {
        fail_diagnostic(status, "matching", diagnostic);
    }
    return take_list(list);
}

SEXP r_mk_bundle_covering(SEXP reg, SEXP system, SEXP graphemes)
{
    r_registry *box = get_box(reg);
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(graphemes);
    const char **items = r_strings(graphemes, "graphemes");
    mk_bundle *bundle = NULL;
    size_t failed = 0;
    mk_status status = mk_bundle_covering(sys, items, (size_t)n, &bundle, &failed);
    if (status != MK_OK) {
        fail_graphemes(status, "abstract_segment_covering", items, n, failed);
    }
    return wrap_bundle(bundle, box, reg);
}

/* A named character vector: values named by column, in column order. */
SEXP r_mk_shared_features(SEXP reg, SEXP system, SEXP graphemes)
{
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(graphemes);
    const char **items = r_strings(graphemes, "graphemes");
    mk_string_list *list = NULL;
    size_t failed = 0;
    size_t count;
    SEXP out;
    SEXP names;
    mk_status status = mk_system_shared_features(sys, items, (size_t)n, &list, &failed);
    if (status != MK_OK) {
        fail_graphemes(status, "shared_features", items, n, failed);
    }
    count = mk_string_list_size(list);
    out = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t)count));
    names = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t)count));
    for (size_t i = 0; i < count; i++) {
        const char *item = mk_string_list_get(list, i);
        const char *eq = strchr(item, '=');
        size_t len = eq != NULL ? (size_t)(eq - item) : strlen(item);
        SET_STRING_ELT(names, (R_xlen_t)i, Rf_mkCharLenCE(item, (int)len, CE_UTF8));
        SET_STRING_ELT(out, (R_xlen_t)i, mkutf8(eq != NULL ? eq + 1 : ""));
    }
    mk_string_list_free(list);
    Rf_setAttrib(out, R_NamesSymbol, names);
    UNPROTECT(2);
    return out;
}

/* list(segments, columns, table [character matrix], method, groups). */
SEXP r_mk_minimal_matrix(SEXP reg, SEXP system, SEXP graphemes)
{
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(graphemes);
    const char **items = r_strings(graphemes, "graphemes");
    mk_minimal_matrix *m = NULL;
    size_t failed = 0;
    size_t nseg;
    size_t ncol;
    size_t ngroup;
    SEXP out;
    SEXP segments;
    SEXP columns;
    SEXP table;
    SEXP groups;
    mk_status status = mk_minimal_matrix_new(sys, items, (size_t)n, &m, &failed);
    if (status != MK_OK) {
        fail_graphemes(status, "minimal_matrix", items, n, failed);
    }
    nseg = mk_minimal_matrix_segment_count(m);
    ncol = mk_minimal_matrix_column_count(m);
    ngroup = mk_minimal_matrix_group_count(m);
    out = PROTECT(Rf_allocVector(VECSXP, 5));
    segments = Rf_allocVector(STRSXP, (R_xlen_t)nseg);
    SET_VECTOR_ELT(out, 0, segments);
    for (size_t i = 0; i < nseg; i++) {
        SET_STRING_ELT(segments, (R_xlen_t)i, mkutf8(mk_minimal_matrix_segment(m, i)));
    }
    columns = Rf_allocVector(STRSXP, (R_xlen_t)ncol);
    SET_VECTOR_ELT(out, 1, columns);
    for (size_t j = 0; j < ncol; j++) {
        SET_STRING_ELT(columns, (R_xlen_t)j, mkutf8(mk_minimal_matrix_column(m, j)));
    }
    table = Rf_allocMatrix(STRSXP, (int)nseg, (int)ncol);
    SET_VECTOR_ELT(out, 2, table);
    for (size_t i = 0; i < nseg; i++) {
        for (size_t j = 0; j < ncol; j++) {
            SET_STRING_ELT(table, (R_xlen_t)(i + j * nseg), mkutf8(mk_minimal_matrix_cell(m, i, j)));
        }
    }
    SET_VECTOR_ELT(out, 3, Rf_mkString(mk_minimal_matrix_method(m)));
    groups = Rf_allocVector(VECSXP, (R_xlen_t)ngroup);
    SET_VECTOR_ELT(out, 4, groups);
    for (size_t g = 0; g < ngroup; g++) {
        mk_string_list *members = NULL;
        status = mk_minimal_matrix_group(m, g, &members);
        if (status != MK_OK) {
            mk_minimal_matrix_free(m);
            fail_status(status, "minimal_matrix");
        }
        SET_VECTOR_ELT(groups, (R_xlen_t)g, take_list(members));
    }
    mk_minimal_matrix_free(m);
    UNPROTECT(1);
    return out;
}

SEXP r_mk_default_system(void)
{
    return Rf_mkString(mk_default_system());
}

SEXP r_mk_sha256(SEXP x)
{
    const char *s;
    char *digest = NULL;
    mk_status status;
    SEXP out;

    if (TYPEOF(x) != STRSXP || XLENGTH(x) != 1 || STRING_ELT(x, 0) == NA_STRING) {
        Rf_error("merkmal: expected one non-NA string");
    }
    s = Rf_translateCharUTF8(STRING_ELT(x, 0));
    status = mk_sha256_hex(s, strlen(s), &digest);
    if (status != MK_OK) {
        fail_status(status, "sha256");
    }
    out = Rf_mkString(digest);
    mk_string_free(digest);
    return out;
}

/* A candidate set from a character vector, or an R error naming the first
 * candidate the system cannot read. */
static mk_candidates *r_candidates_new(const mk_system *sys, SEXP x, const char *what)
{
    R_xlen_t n = XLENGTH(x);
    const char **items;
    mk_candidates *set = NULL;
    size_t failed = 0;
    mk_status rc;

    if (n == 0) {
        Rf_error("merkmal: %s: no candidates", what);
    }
    items = (const char **)R_alloc((size_t)n, sizeof(*items));
    for (R_xlen_t i = 0; i < n; i++) {
        if (STRING_ELT(x, i) == NA_STRING) {
            Rf_error("merkmal: %s: NA candidate", what);
        }
        items[i] = Rf_translateCharUTF8(STRING_ELT(x, i));
    }
    rc = mk_candidates_new(sys, items, (size_t)n, &set, &failed);
    if (rc != MK_OK) {
        if (rc != MK_ERR_OOM && (R_xlen_t)failed < n) {
            char position[64];

            snprintf(position, sizeof(position), "%s[%lld]", what, (long long)failed + 1);
            fail_grapheme(rc, "candidate_set", items[failed], position);
        }
        fail_status(rc, "candidate_set");
    }
    return set;
}

/* The distinct candidates of a character vector, in order, or an R error
 * naming the first the system cannot read. */
SEXP r_mk_candidates(SEXP reg, SEXP system, SEXP x)
{
    const mk_system *sys = get_system(reg, system);
    mk_candidates *set = r_candidates_new(sys, x, "graphemes");
    SEXP out = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t)mk_candidates_size(set)));

    for (size_t i = 0; i < mk_candidates_size(set); i++) {
        SET_STRING_ELT(out, (R_xlen_t)i, mkutf8(mk_candidates_get(set, i)));
    }
    mk_candidates_free(set);
    UNPROTECT(1);
    return out;
}

/* list(minimum, maximum, mean, nearest_a, nearest_b, farthest_a, farthest_b,
 * pairs, candidates). `other` is a character vector: one segment when
 * `as_set` is FALSE, a second candidate set otherwise. */
SEXP r_mk_candidates_compare(SEXP reg, SEXP system, SEXP x, SEXP other, SEXP as_set, SEXP weights, SEXP missing)
{
    const mk_system *sys = get_system(reg, system);
    mk_score_options options;
    mk_candidates *a;
    mk_candidates *b = NULL;
    mk_candidate_comparison c;
    mk_status rc;
    SEXP out;
    SEXP cands;
    const char *seg;

    mk_score_options_init(&options);
    mk_candidate_comparison_init(&c);
    options.node_weights = checked_preset(weights);
    score_policies(missing, &options);
    if (XLENGTH(other) < 1 || STRING_ELT(other, 0) == NA_STRING) {
        Rf_error("merkmal: other must be a segment or candidates");
    }
    seg = Rf_translateCharUTF8(STRING_ELT(other, 0));
    a = r_candidates_new(sys, x, "a");
    if (Rf_asLogical(as_set) == TRUE) {
        size_t failed = 0;
        R_xlen_t n = XLENGTH(other);
        const char **items = (const char **)R_alloc((size_t)n, sizeof(*items));

        for (R_xlen_t i = 0; i < n; i++) {
            items[i] = STRING_ELT(other, i) == NA_STRING ? NULL : Rf_translateCharUTF8(STRING_ELT(other, i));
        }
        rc = mk_candidates_new(sys, items, (size_t)n, &b, &failed);
        if (rc != MK_OK) {
            mk_candidates_free(a);
            if (rc != MK_ERR_OOM && (R_xlen_t)failed < n && items[failed] != NULL) {
                char position[64];

                snprintf(position, sizeof(position), "b[%lld]", (long long)failed + 1);
                fail_grapheme(rc, "compare", items[failed], position);
            }
            fail_status(rc, "compare");
        }
        rc = mk_candidates_compare(a, b, &options, &c);
    } else {
        rc = mk_candidates_compare_segment(a, seg, &options, &c);
    }
    if (rc != MK_OK) {
        bool against_segment = b == NULL;

        mk_candidates_free(a);
        mk_candidates_free(b);
        if (against_segment) {
            fail_grapheme(rc, "compare", seg, "b");
        }
        fail_status(rc, "compare");
    }
    out = PROTECT(Rf_allocVector(VECSXP, 9));
    SET_VECTOR_ELT(out, 0, Rf_ScalarReal(c.minimum));
    SET_VECTOR_ELT(out, 1, Rf_ScalarReal(c.maximum));
    SET_VECTOR_ELT(out, 2, Rf_ScalarReal(c.mean));
    SET_VECTOR_ELT(out, 3, Rf_ScalarString(mkutf8(mk_candidates_get(a, c.argmin_a))));
    SET_VECTOR_ELT(out, 4, Rf_ScalarString(mkutf8(b != NULL ? mk_candidates_get(b, c.argmin_b) : seg)));
    SET_VECTOR_ELT(out, 5, Rf_ScalarString(mkutf8(mk_candidates_get(a, c.argmax_a))));
    SET_VECTOR_ELT(out, 6, Rf_ScalarString(mkutf8(b != NULL ? mk_candidates_get(b, c.argmax_b) : seg)));
    SET_VECTOR_ELT(out, 7, Rf_ScalarInteger((int)c.pairs));
    cands = Rf_allocVector(STRSXP, (R_xlen_t)mk_candidates_size(a));
    SET_VECTOR_ELT(out, 8, cands);
    for (size_t i = 0; i < mk_candidates_size(a); i++) {
        SET_STRING_ELT(cands, (R_xlen_t)i, mkutf8(mk_candidates_get(a, i)));
    }
    mk_candidates_free(a);
    mk_candidates_free(b);
    UNPROTECT(1);
    return out;
}

/* Natural classes of an inventory: list(segments, classes, similarity, shared),
 * classes a list of list(members, features), similarity and shared n x n. */
SEXP r_mk_natural_classes(SEXP reg, SEXP system, SEXP x)
{
    const mk_system *sys = get_system(reg, system);
    R_xlen_t n = XLENGTH(x);
    const char **items;
    mk_natural_classes *nc = NULL;
    size_t failed = 0;
    size_t count;
    size_t k;
    mk_status rc;
    SEXP out;
    SEXP segs;
    SEXP classes;
    SEXP sim;
    SEXP shared;

    if (n < 1) {
        Rf_error("merkmal: natural_classes: empty inventory");
    }
    items = (const char **)R_alloc((size_t)n, sizeof(*items));
    for (R_xlen_t i = 0; i < n; i++) {
        items[i] = STRING_ELT(x, i) == NA_STRING ? NULL : Rf_translateCharUTF8(STRING_ELT(x, i));
    }
    rc = mk_natural_classes_new(sys, items, (size_t)n, &nc, &failed);
    if (rc != MK_OK) {
        if (rc != MK_ERR_OOM && (R_xlen_t)failed < n && items[failed] != NULL) {
            char position[64];

            snprintf(position, sizeof(position), "inventory[%lld]", (long long)failed + 1);
            fail_grapheme(rc, "natural_classes", items[failed], position);
        }
        fail_status(rc, "natural_classes");
    }
    count = mk_natural_classes_segment_count(nc);
    out = PROTECT(Rf_allocVector(VECSXP, 4));
    segs = Rf_allocVector(STRSXP, (R_xlen_t)count);
    SET_VECTOR_ELT(out, 0, segs);
    for (size_t i = 0; i < count; i++) {
        SET_STRING_ELT(segs, (R_xlen_t)i, mkutf8(mk_natural_classes_segment(nc, i)));
    }
    classes = Rf_allocVector(VECSXP, (R_xlen_t)mk_natural_classes_count(nc));
    SET_VECTOR_ELT(out, 1, classes);
    for (k = 0; k < mk_natural_classes_count(nc); k++) {
        mk_string_list *lists[2] = {NULL, NULL};
        SEXP pair = Rf_allocVector(VECSXP, 2);

        SET_VECTOR_ELT(classes, (R_xlen_t)k, pair);
        rc = mk_natural_classes_members(nc, k, &lists[0]);
        if (rc == MK_OK) {
            rc = mk_natural_classes_features(nc, k, &lists[1]);
        }
        if (rc != MK_OK) {
            mk_string_list_free(lists[0]);
            mk_natural_classes_free(nc);
            fail_status(rc, "natural_classes");
        }
        for (int side = 0; side < 2; side++) {
            SEXP v = Rf_allocVector(STRSXP, (R_xlen_t)mk_string_list_size(lists[side]));
            SET_VECTOR_ELT(pair, side, v);
            for (size_t j = 0; j < mk_string_list_size(lists[side]); j++) {
                SET_STRING_ELT(v, (R_xlen_t)j, mkutf8(mk_string_list_get(lists[side], j)));
            }
            mk_string_list_free(lists[side]);
        }
    }
    sim = Rf_allocMatrix(REALSXP, (int)count, (int)count);
    SET_VECTOR_ELT(out, 2, sim);
    shared = Rf_allocMatrix(INTSXP, (int)count, (int)count);
    SET_VECTOR_ELT(out, 3, shared);
    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < count; j++) {
            mk_natural_class_similarity c;
            mk_natural_class_similarity_init(&c);

            rc = mk_natural_classes_similarity(nc, mk_natural_classes_segment(nc, i), mk_natural_classes_segment(nc, j), &c);
            if (rc != MK_OK) {
                mk_natural_classes_free(nc);
                fail_status(rc, "natural_classes");
            }
            REAL(sim)
            [i + j * count] = c.similarity;
            INTEGER(shared)
            [i + j * count] = (int)c.shared;
        }
    }
    mk_natural_classes_free(nc);
    UNPROTECT(1);
    return out;
}
