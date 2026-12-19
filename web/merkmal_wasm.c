/* WebAssembly adapter: a JSON-in, JSON-out surface over the C ABI.
 *
 * Every entry point that returns `char *` returns a caller-owned JSON string
 * that JavaScript must hand back to merkmal_free. merkmal_version is the
 * exception: its string is static and must not be freed. The library is
 * reached only through its compiled-in models, so this links with
 * -sFILESYSTEM=0. */

#include "merkmal.h"

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

/* Declared so -Wmissing-prototypes has something to match. */
EMSCRIPTEN_KEEPALIVE char *merkmal_list_systems(void);
EMSCRIPTEN_KEEPALIVE char *merkmal_grapheme_features(const char *system_name, const char *grapheme);
EMSCRIPTEN_KEEPALIVE char *merkmal_segment_distance(const char *system_name, const char *a, const char *b);
EMSCRIPTEN_KEEPALIVE char *merkmal_tokenize(const char *system_name, const char *input, int merge_tones, int system_aware);
EMSCRIPTEN_KEEPALIVE char *merkmal_distance_matrix(const char *system_name, const char *segments_csv);
EMSCRIPTEN_KEEPALIVE char *merkmal_normalize(const char *grapheme);
EMSCRIPTEN_KEEPALIVE char *merkmal_diagnose(const char *system_name, const char *grapheme);
EMSCRIPTEN_KEEPALIVE char *merkmal_register_model(const char *model_text);
EMSCRIPTEN_KEEPALIVE char *merkmal_reading(const char *system_name, const char *grapheme);
EMSCRIPTEN_KEEPALIVE char *merkmal_ascii_chao_digits(const char *input);
EMSCRIPTEN_KEEPALIVE char *merkmal_weight_presets(void);
EMSCRIPTEN_KEEPALIVE char *merkmal_system_fingerprint(const char *system_name);
EMSCRIPTEN_KEEPALIVE char *merkmal_sha256(const char *input);
EMSCRIPTEN_KEEPALIVE char *merkmal_system_inventory(const char *system_name);
EMSCRIPTEN_KEEPALIVE char *merkmal_segment_compare(
    const char *system_name,
    const char *a,
    const char *b_seg,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
);
EMSCRIPTEN_KEEPALIVE char *merkmal_distance_matrix_ex(
    const char *system_name,
    const char *segments_csv,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
);
EMSCRIPTEN_KEEPALIVE char *merkmal_bundle_columns(const char *system_name);
EMSCRIPTEN_KEEPALIVE char *merkmal_bundle_from_grapheme(const char *system_name, const char *grapheme);
EMSCRIPTEN_KEEPALIVE char *merkmal_bundle_parse(const char *system_name, const char *text);
EMSCRIPTEN_KEEPALIVE char *merkmal_bundle_compare(
    const char *system_name,
    const char *text_a,
    const char *text_b,
    const char *node_weights
);
EMSCRIPTEN_KEEPALIVE char *merkmal_bundle_matching(
    const char *system_name,
    const char *text,
    const char *anchors_csv
);
EMSCRIPTEN_KEEPALIVE char *merkmal_matching(const char *system_name, const char *query, int exact);
EMSCRIPTEN_KEEPALIVE char *merkmal_bundle_covering(const char *system_name, const char *segments_csv);
EMSCRIPTEN_KEEPALIVE char *merkmal_shared_features(const char *system_name, const char *segments_csv);
EMSCRIPTEN_KEEPALIVE char *merkmal_minimal_matrix(const char *system_name, const char *segments_csv);
EMSCRIPTEN_KEEPALIVE char *merkmal_candidates_compare(
    const char *system_name,
    const char *candidates_csv,
    const char *other_csv,
    int other_is_set,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
);
EMSCRIPTEN_KEEPALIVE char *merkmal_natural_classes(
    const char *system_name,
    const char *segments_csv
);
EMSCRIPTEN_KEEPALIVE const char *merkmal_version(void);
EMSCRIPTEN_KEEPALIVE void merkmal_free(char *text);

/* Growable JSON buffer
 *
 * An allocation failure frees the buffer and leaves data NULL; every later
 * append is then a no-op, and jb_finish returns an "oom" error object (or
 * NULL if even that cannot be allocated). Callers need not check each
 * append. */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} jbuf;

static void jb_init(jbuf *b)
{
    b->cap = 512;
    b->data = (char *)malloc(b->cap);
    b->len = 0;
    if (b->data)
        b->data[0] = '\0';
}

static void jb_grow(jbuf *b, size_t need)
{
    if (!b->data)
        return;
    if (b->len + need < b->cap)
        return;
    size_t nc = b->cap * 2;
    if (nc < b->len + need + 1)
        nc = b->len + need + 1;
    char *nd = (char *)realloc(b->data, nc);
    if (!nd) {
        free(b->data);
        b->data = NULL;
        return;
    }
    b->data = nd;
    b->cap = nc;
}

static void jb_cat(jbuf *b, const char *s)
{
    size_t n = strlen(s);
    jb_grow(b, n);
    if (!b->data)
        return;
    memcpy(b->data + b->len, s, n + 1);
    b->len += n;
}

static void jb_catf(jbuf *b, const char *fmt, ...)
{
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    jb_cat(b, tmp);
}

/* JSON has no NaN or infinity, and printf writes them as `nan` and `inf`,
 * which JSON.parse refuses. A valued system's unknown value is NaN in a
 * feature vector, so a non-finite number is written as null. */
static void jb_num(jbuf *b, double value)
{
    if (isfinite(value)) {
        jb_catf(b, "%.15g", value);
    } else {
        jb_cat(b, "null");
    }
}

static void jb_str(jbuf *b, const char *s);

/* Appends the first `n` bytes of `s` as a JSON string. A diagnosis reports its
 * valid prefix by length, and the prefix can be of any length. */
static void jb_strn(jbuf *b, const char *s, size_t n)
{
    char *copy = (char *)malloc(n + 1);

    if (!copy) {
        jb_str(b, "");
        return;
    }
    memcpy(copy, s, n);
    copy[n] = '\0';
    jb_str(b, copy);
    free(copy);
}

static void jb_str(jbuf *b, const char *s)
{
    jb_cat(b, "\"");
    if (s) {
        for (const char *p = s; *p; p++) {
            if (*p == '"')
                jb_cat(b, "\\\"");
            else if (*p == '\\')
                jb_cat(b, "\\\\");
            else if ((unsigned char)*p < 0x20) {
                char esc[8];
                snprintf(esc, sizeof(esc), "\\u%04x", (unsigned char)*p);
                jb_cat(b, esc);
            } else {
                jb_grow(b, 1);
                if (!b->data)
                    return;
                b->data[b->len++] = *p;
                b->data[b->len] = '\0';
            }
        }
    }
    jb_cat(b, "\"");
}

static char *jb_finish(jbuf *b)
{
    if (!b->data) {
        char *oom = (char *)malloc(32);
        if (oom)
            strcpy(oom, "{\"ok\":false,\"error\":\"oom\"}");
        return oom;
    }
    return b->data;
}

/* Helpers */

/* One built-in registry for the life of the module, never freed. Returns NULL
 * if it cannot be created; the next call tries again. */

static mk_registry *shared_registry(void)
{
    static mk_registry *reg = NULL;
    if (!reg)
        mk_registry_new_builtin(&reg);
    return reg;
}

static char *error_json(mk_status status, const char *detail)
{
    jbuf b;
    jb_init(&b);
    jb_cat(&b, "{\"ok\":false,\"error\":");
    jb_str(&b, mk_status_string(status));
    if (detail) {
        jb_cat(&b, ",\"detail\":");
        jb_str(&b, detail);
    }
    jb_cat(&b, "}");
    return jb_finish(&b);
}

static mk_status get_system(const char *name, const mk_system **out)
{
    mk_registry *reg = shared_registry();
    if (!reg)
        return MK_ERR_OOM;
    return mk_registry_get_system(reg, name, out);
}

/* An owned copy of `text`, or NULL when out of memory. */
static char *copy_text(const char *text)
{
    char *copy = (char *)malloc(strlen(text) + 1);

    if (copy)
        strcpy(copy, text);
    return copy;
}

/* "<message>; valid <what>: a, b, c" as an owned string, or NULL when out of
 * memory. Frees `names`. */
static char *listing_message(const char *message, const char *what, mk_string_list *names)
{
    size_t length = strlen(message) + strlen(what) + 16;
    char *text;

    for (size_t i = 0; i < mk_string_list_size(names); i++)
        length += strlen(mk_string_list_get(names, i)) + 2;
    text = (char *)malloc(length);
    if (text) {
        snprintf(text, length, "%s; valid %s: ", message, what);
        for (size_t i = 0; i < mk_string_list_size(names); i++) {
            if (i > 0)
                strcat(text, ", ");
            strcat(text, mk_string_list_get(names, i));
        }
    }
    mk_string_list_free(names);
    return text;
}

/* An error whose detail is an owned message; frees it. */
static char *owned_error_json(mk_status status, char *detail)
{
    char *out = error_json(status, detail);

    free(detail);
    return out;
}

/* The error for a system get_system() refused: an unknown one names itself
 * and the systems there are, as the Python and R bindings do. */
static char *system_error_json(mk_status status, const char *name)
{
    mk_string_list *names = NULL;
    char message[192];

    if (status != MK_ERR_UNKNOWN_SYSTEM || mk_registry_list_systems(shared_registry(), &names) != MK_OK)
        return error_json(status, name);
    snprintf(message, sizeof(message), "unknown system '%.100s'", name ? name : "");
    return owned_error_json(status, listing_message(message, "systems", names));
}

/* What is wrong with a grapheme a call refused, or NULL when the status is
 * not about one grapheme; the words of the Python and R bindings. */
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

/* The error for a failed comparison of two graphemes, naming the one the
 * system cannot read: "unknown grapheme 'xx%' (second argument)". */
static char *pair_error_json(const mk_system *sys, mk_status status, const char *a, const char *b)
{
    const char *graphemes[2] = {a, b};
    const char *positions[2] = {"first argument", "second argument"};

    if (grapheme_problem(status) == NULL)
        return error_json(status, NULL);
    for (int i = 0; i < 2; i++) {
        mk_diagnosis diagnosis;

        mk_diagnosis_init(&diagnosis);
        if (mk_system_diagnose(sys, graphemes[i], &diagnosis) == MK_OK && diagnosis.status != MK_OK) {
            char message[256];

            snprintf(
                message, sizeof(message), "%s '%.120s' (%s)", grapheme_problem(diagnosis.status),
                graphemes[i], positions[i]
            );
            return error_json(diagnosis.status, message);
        }
    }
    return error_json(status, NULL);
}

/* The error for bundle text the library refused: its diagnostic, naming the
 * column or cell, or the text itself. Frees `diagnostic`. */
static char *bundle_error_json(mk_status status, char *diagnostic, const char *text)
{
    char *out = error_json(status, diagnostic ? diagnostic : text);

    mk_string_free(diagnostic);
    return out;
}

/* Exported functions */

EMSCRIPTEN_KEEPALIVE
char *merkmal_list_systems(void)
{
    mk_registry *reg = shared_registry();
    mk_string_list *names = NULL;
    jbuf b;

    if (!reg)
        return error_json(MK_ERR_OOM, NULL);
    if (mk_registry_list_systems(reg, &names) != MK_OK)
        return error_json(MK_ERR_OOM, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"default\":");
    jb_str(&b, mk_default_system());
    jb_cat(&b, ",\"systems\":[");
    for (size_t i = 0; i < mk_string_list_size(names); i++) {
        const char *sname = mk_string_list_get(names, i);
        const mk_system *sys = NULL;
        const char *kind = "unknown";

        if (i > 0)
            jb_cat(&b, ",");
        mk_registry_get_system(reg, sname, &sys);
        if (sys)
            mk_system_kind(sys, &kind);
        jb_cat(&b, "{\"name\":");
        jb_str(&b, sname);
        jb_cat(&b, ",\"kind\":");
        jb_str(&b, kind);
        jb_cat(&b, "}");
    }
    jb_cat(&b, "]}");
    mk_string_list_free(names);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_grapheme_features(const char *system_name, const char *grapheme)
{
    const mk_system *sys = NULL;
    mk_string_list *features = NULL;
    mk_string_list *labels = NULL;
    mk_status status;
    jbuf b;

    if (!grapheme || !*grapheme)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty grapheme");

    status = get_system(system_name, &sys);
    if (status != MK_OK)
        return system_error_json(status, system_name);

    status = mk_system_grapheme_features(sys, grapheme, &features);
    if (status != MK_OK) {
        mk_diagnosis diag;
        char *normalized = NULL;

        mk_diagnosis_init(&diag);
        jb_init(&b);
        jb_cat(&b, "{\"ok\":false,\"error\":");
        jb_str(&b, mk_status_string(status));

        if (mk_system_diagnose(sys, grapheme, &diag) == MK_OK) {
            jb_cat(&b, ",\"diagnosis\":{\"valid_prefix\":");
            jb_strn(&b, grapheme, diag.valid_prefix_bytes);
            jb_cat(&b, ",\"offending\":");
            jb_str(&b, diag.offending);
            jb_cat(&b, "}");
        }

        if (mk_normalize_grapheme(grapheme, &normalized) == MK_OK &&
            normalized) {
            bool is_seg = false;
            mk_system_is_segment(sys, normalized, &is_seg);
            if (is_seg) {
                jb_cat(&b, ",\"normalized\":");
                jb_str(&b, normalized);
            }
            mk_string_free(normalized);
        }

        jb_cat(&b, "}");
        return jb_finish(&b);
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"grapheme\":");
    jb_str(&b, grapheme);
    jb_cat(&b, ",\"features\":[");
    for (size_t i = 0; i < mk_string_list_size(features); i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_string_list_get(features, i));
    }
    jb_cat(&b, "]");

    /* Feature vector. */
    {
        size_t width = 0;
        mk_system_vector_width(sys, &width);
        mk_system_vector_labels(sys, &labels);
        if (width > 0 && labels) {
            double *vals = (double *)calloc(width, sizeof(double));
            size_t written = 0;
            if (vals &&
                mk_system_feature_vector(sys, grapheme, vals, width, &written) == MK_OK) {
                jb_cat(&b, ",\"vector\":{\"labels\":[");
                for (size_t i = 0; i < written; i++) {
                    if (i > 0)
                        jb_cat(&b, ",");
                    jb_str(&b, mk_string_list_get(labels, i));
                }
                jb_cat(&b, "],\"values\":[");
                for (size_t i = 0; i < written; i++) {
                    if (i > 0)
                        jb_cat(&b, ",");
                    jb_num(&b, vals[i]);
                }
                jb_cat(&b, "]}");
            }
            free(vals);
        }
    }

    jb_cat(&b, "}");
    mk_string_list_free(features);
    mk_string_list_free(labels);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_segment_distance(const char *system_name, const char *a, const char *b_seg)
{
    const mk_system *sys = NULL;
    double dist = 0.0, cov = 0.0;
    mk_comparability cmp = MK_CMP_OK;
    mk_status status;
    jbuf buf;

    if (!a || !*a || !b_seg || !*b_seg)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty segment");

    status = get_system(system_name, &sys);
    if (status != MK_OK)
        return system_error_json(status, system_name);

    {
        mk_segment_comparison d;

        mk_segment_comparison_init(&d);
        status = mk_system_segment_compare(sys, a, b_seg, NULL, &d);
        if (status != MK_OK)
            return pair_error_json(sys, status, a, b_seg);
        dist = d.distance;
        cov = d.coverage;
        cmp = d.comparability;
    }

    jb_init(&buf);
    jb_cat(&buf, "{\"ok\":true,\"a\":");
    jb_str(&buf, a);
    jb_cat(&buf, ",\"b\":");
    jb_str(&buf, b_seg);
    jb_cat(&buf, ",\"distance\":");
    jb_num(&buf, dist);
    jb_cat(&buf, ",\"coverage\":");
    jb_num(&buf, cov);
    jb_cat(&buf, ",\"comparability\":");
    jb_str(&buf, mk_comparability_string(cmp));
    jb_cat(&buf, "}");
    return jb_finish(&buf);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_tokenize(const char *system_name, const char *input, int merge_tones, int system_aware)
{
    const mk_system *sys = NULL;
    mk_string_list *segments = NULL;
    mk_string_list *merged = NULL;
    mk_status status;
    jbuf b;

    if (!input || !*input)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty input");

    status = get_system(system_name, &sys);
    if (status != MK_OK)
        return system_error_json(status, system_name);

    if (system_aware)
        status = mk_system_tokenize_ipa(sys, input, &segments);
    else
        status = mk_tokenize_ipa(input, &segments);
    if (status != MK_OK)
        return error_json(status, NULL);

    if (merge_tones) {
        mk_status ms = mk_merge_tone_digits(segments, &merged);
        if (ms == MK_OK) {
            mk_string_list_free(segments);
            segments = merged;
            merged = NULL;
        }
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"segments\":[");
    for (size_t i = 0; i < mk_string_list_size(segments); i++) {
        const char *seg = mk_string_list_get(segments, i);
        bool recognized = false;
        mk_system_is_segment(sys, seg, &recognized);

        if (i > 0)
            jb_cat(&b, ",");
        jb_cat(&b, "{\"grapheme\":");
        jb_str(&b, seg);
        jb_catf(&b, ",\"recognized\":%s}", recognized ? "true" : "false");
    }
    jb_cat(&b, "]}");
    mk_string_list_free(segments);
    return jb_finish(&b);
}

/* Every pair of `items` scored once, as row-major count * count matrices
 * (coverage only when `cov_out` is non-NULL). Each grapheme is resolved once;
 * one the system cannot read is NaN in its row and column, and (*rec_out)[i]
 * says which were read. A pair the system refuses to score is NaN too. On
 * MK_OK the caller frees the arrays. */
static mk_status score_matrix(
    const mk_system *sys,
    char *const *items,
    size_t count,
    const mk_score_options *opts,
    bool **rec_out,
    double **dist_out,
    double **cov_out
)
{
    mk_segment **segs = (mk_segment **)calloc(count, sizeof(*segs));
    const mk_segment **read = (const mk_segment **)calloc(count, sizeof(*read));
    size_t *where = (size_t *)calloc(count, sizeof(*where));
    bool *rec = (bool *)calloc(count, sizeof(*rec));
    double *dist = (double *)malloc(count * count * sizeof(*dist));
    double *cov = cov_out ? (double *)malloc(count * count * sizeof(*cov)) : NULL;
    double *sub = (double *)malloc(count * count * sizeof(*sub));
    double *subcov = cov_out ? (double *)malloc(count * count * sizeof(*subcov)) : NULL;
    size_t n = 0;
    mk_status st = MK_OK;

    if (!segs || !read || !where || !rec || !dist || !sub || (cov_out && (!cov || !subcov)))
        st = MK_ERR_OOM;
    for (size_t i = 0; st == MK_OK && i < count; i++) {
        mk_status made = mk_segment_new(sys, items[i], &segs[i]);

        if (made == MK_ERR_OOM) {
            st = made;
        } else if (made == MK_OK) {
            rec[i] = true;
            where[n] = i;
            read[n++] = segs[i];
        }
    }
    if (st == MK_OK)
        st = mk_segment_distance_matrix(read, n, NULL, 0, opts, sub, subcov);
    if (st == MK_OK) {
        for (size_t i = 0; i < count * count; i++) {
            dist[i] = (double)NAN;
            if (cov)
                cov[i] = (double)NAN;
        }
        for (size_t i = 0; i < n; i++) {
            for (size_t j = 0; j < n; j++) {
                dist[where[i] * count + where[j]] = sub[i * n + j];
                if (cov)
                    cov[where[i] * count + where[j]] = subcov[i * n + j];
            }
        }
    }
    for (size_t i = 0; segs && i < count; i++)
        mk_segment_free(segs[i]);
    free(segs);
    free((void *)read);
    free(where);
    free(sub);
    free(subcov);
    if (st != MK_OK) {
        free(rec);
        free(dist);
        free(cov);
        return st;
    }
    *rec_out = rec;
    *dist_out = dist;
    if (cov_out)
        *cov_out = cov;
    return MK_OK;
}

/* {"ok":true,"segments":[...],"recognized":[...],"matrix":[[...]...]}, with
 * "coverage" too when `cov` is non-NULL. NaN cells are null. */
static void matrix_json(jbuf *b, char *const *items, size_t count, const bool *rec, const double *dist, const double *cov)
{
    jb_cat(b, "{\"ok\":true,\"segments\":[");
    for (size_t i = 0; i < count; i++) {
        if (i > 0)
            jb_cat(b, ",");
        jb_str(b, items[i]);
    }
    jb_cat(b, "],\"recognized\":[");
    for (size_t i = 0; i < count; i++) {
        if (i > 0)
            jb_cat(b, ",");
        jb_cat(b, rec[i] ? "true" : "false");
    }
    for (int which = 0; which < (cov ? 2 : 1); which++) {
        const double *m = which == 0 ? dist : cov;

        jb_cat(b, which == 0 ? "],\"matrix\":[" : "],\"coverage\":[");
        for (size_t i = 0; i < count; i++) {
            if (i > 0)
                jb_cat(b, ",");
            jb_cat(b, "[");
            for (size_t j = 0; j < count; j++) {
                if (j > 0)
                    jb_cat(b, ",");
                jb_num(b, m[i * count + j]);
            }
            jb_cat(b, "]");
        }
    }
    jb_cat(b, "]}");
}

EMSCRIPTEN_KEEPALIVE
#define MK_MATRIX_MAX 100

char *merkmal_distance_matrix(const char *system_name, const char *segments_csv)
{
    const mk_system *sys = NULL;
    mk_status status;
    jbuf b;

    /* Parse comma-separated segments. */
    char **items = NULL;
    size_t count = 0;
    size_t cap = 0;

    if (!segments_csv || !*segments_csv)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty input");

    status = get_system(system_name, &sys);
    if (status != MK_OK)
        return system_error_json(status, system_name);

    {
        const char *p = segments_csv;
        while (*p) {
            while (*p == ' ' || *p == '\t')
                p++;
            if (!*p || *p == ',') {
                if (*p == ',')
                    p++;
                continue;
            }
            const char *end = p;
            while (*end && *end != ',')
                end++;
            const char *trim = end;
            while (trim > p && (trim[-1] == ' ' || trim[-1] == '\t'))
                trim--;

            if (trim > p) {
                size_t len = (size_t)(trim - p);
                if (count >= cap) {
                    cap = cap ? cap * 2 : 16;
                    char **ni = (char **)realloc(items, cap * sizeof(char *));
                    if (!ni)
                        goto csv_oom;
                    items = ni;
                }
                items[count] = (char *)malloc(len + 1);
                if (!items[count])
                    goto csv_oom;
                memcpy(items[count], p, len);
                items[count][len] = '\0';
                count++;
                /* The matrix is quadratic, so the demonstration takes a
                 * bounded list; past the bound it says so rather than
                 * silently drop the rest. */
                if (count > MK_MATRIX_MAX) {
                    for (size_t i = 0; i < count; i++)
                        free(items[i]);
                    free(items);
                    return error_json(MK_ERR_INVALID_ARGUMENT, "at most 100 segments");
                }
            }
            p = (*end == ',') ? end + 1 : end;
        }
    }

    {
        double *dist = NULL;
        bool *rec = NULL;

        status = score_matrix(sys, items, count, NULL, &rec, &dist, NULL);
        if (status != MK_OK) {
            for (size_t i = 0; i < count; i++)
                free(items[i]);
            free(items);
            return error_json(status, NULL);
        }
        jb_init(&b);
        matrix_json(&b, items, count, rec, dist, NULL);
        free(dist);
        free(rec);
    }

    for (size_t i = 0; i < count; i++)
        free(items[i]);
    free(items);
    return jb_finish(&b);

csv_oom:
    for (size_t i = 0; i < count; i++)
        free(items[i]);
    free(items);
    return error_json(MK_ERR_OOM, NULL);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_normalize(const char *grapheme)
{
    char *normalized = NULL;
    mk_status status;
    jbuf b;

    if (!grapheme || !*grapheme)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty input");

    status = mk_normalize_grapheme(grapheme, &normalized);
    if (status != MK_OK)
        return error_json(status, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"input\":");
    jb_str(&b, grapheme);
    jb_cat(&b, ",\"normalized\":");
    jb_str(&b, normalized);
    jb_catf(&b, ",\"changed\":%s}", strcmp(grapheme, normalized) != 0 ? "true" : "false");
    mk_string_free(normalized);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_diagnose(const char *system_name, const char *grapheme)
{
    const mk_system *sys = NULL;
    mk_diagnosis diag;
    mk_status status;
    jbuf b;

    mk_diagnosis_init(&diag);
    if (!grapheme || !*grapheme)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty grapheme");

    status = get_system(system_name, &sys);
    if (status != MK_OK)
        return system_error_json(status, system_name);

    status = mk_system_diagnose(sys, grapheme, &diag);
    if (status != MK_OK)
        return error_json(status, NULL);

    {
        jb_init(&b);
        jb_cat(&b, "{\"ok\":true,\"status\":");
        jb_str(&b, mk_status_string(diag.status));
        jb_cat(&b, ",\"valid_prefix\":");
        jb_strn(&b, grapheme, diag.valid_prefix_bytes);
        jb_cat(&b, ",\"offending\":");
        jb_str(&b, diag.offending);
        jb_cat(&b, "}");
    }
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_register_model(const char *model_text)
{
    mk_registry *reg = shared_registry();
    char *diagnostic = NULL;
    mk_status status;
    jbuf b;

    if (!reg)
        return error_json(MK_ERR_OOM, NULL);
    if (!model_text || !*model_text)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty model text");

    const char *name = NULL;
    status = mk_registry_add_model_text(reg, model_text, strlen(model_text), &name, &diagnostic);
    if (status != MK_OK) {
        char *result = error_json(status, diagnostic);
        mk_string_free(diagnostic);
        return result;
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"name\":");
    jb_str(&b, name ? name : "unknown");
    jb_cat(&b, "}");
    return jb_finish(&b);
}

/* A policy label, restricted to the spellings `labels` lists: `missing`
 * says "system" and the two refinements "skip", as the Python and R bindings
 * spell them. */
static mk_status parse_policy(const char *label, const char *const *labels, mk_missing_policy *out)
{
    for (size_t i = 0; labels[i] != NULL; i++) {
        if (strcmp(label, labels[i]) == 0)
            return mk_missing_policy_from_string(label, out);
    }
    return MK_ERR_INVALID_ARGUMENT;
}

/* The scoring options from their labels. On failure `*detail` receives an
 * owned message naming the option that failed and its valid values (NULL
 * when out of memory). */
static mk_status parse_score_options(
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable,
    mk_score_options *out,
    char **detail
)
{
    static const char *const missing_labels[] = {"system", "joint", "half", "full", NULL};
    static const char *const cell_labels[] = {"default", "skip", "half", "full", NULL};
    char message[192];

    *detail = NULL;
    mk_score_options_init(out);
    if (node_weights && *node_weights) {
        if (!mk_weight_preset_valid(node_weights)) {
            mk_string_list *names = NULL;

            if (mk_weight_presets(&names) == MK_OK) {
                snprintf(message, sizeof(message), "unknown weight preset '%.100s'", node_weights);
                *detail = listing_message(message, "presets", names);
            }
            return MK_ERR_INVALID_ARGUMENT;
        }
        out->node_weights = node_weights;
    }
    if (missing && *missing && parse_policy(missing, missing_labels, &out->missing) != MK_OK) {
        snprintf(
            message, sizeof(message),
            "unknown missing-value policy '%.100s'; valid policies: system, joint, half, full", missing
        );
        *detail = copy_text(message);
        return MK_ERR_INVALID_ARGUMENT;
    }
    if (unknown && *unknown && parse_policy(unknown, cell_labels, &out->unknown) != MK_OK) {
        snprintf(message, sizeof(message), "invalid unknown policy '%.100s'; valid policies: skip, half, full", unknown);
        *detail = copy_text(message);
        return MK_ERR_INVALID_ARGUMENT;
    }
    if (inapplicable && *inapplicable && parse_policy(inapplicable, cell_labels, &out->inapplicable) != MK_OK) {
        snprintf(
            message, sizeof(message), "invalid inapplicable policy '%.100s'; valid policies: skip, half, full",
            inapplicable
        );
        *detail = copy_text(message);
        return MK_ERR_INVALID_ARGUMENT;
    }
    return MK_OK;
}

static mk_status split_csv(
    const char *csv,
    size_t max_items,
    char ***items_out,
    size_t *count_out
)
{
    char **items = NULL;
    size_t count = 0;
    size_t cap = 0;
    const char *p = csv;

    *items_out = NULL;
    *count_out = 0;
    if (!csv || !*csv)
        return MK_ERR_INVALID_ARGUMENT;

    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
            p++;
        if (!*p || *p == ',') {
            if (*p == ',')
                p++;
            continue;
        }
        const char *end = p;
        while (*end && *end != ',' && *end != '\n' && *end != '\r')
            end++;
        const char *trim = end;
        while (trim > p && (trim[-1] == ' ' || trim[-1] == '\t'))
            trim--;
        if (trim > p) {
            size_t len = (size_t)(trim - p);
            if (count >= max_items) {
                for (size_t i = 0; i < count; i++)
                    free(items[i]);
                free(items);
                return MK_ERR_INVALID_ARGUMENT;
            }
            if (count >= cap) {
                cap = cap ? cap * 2 : 16;
                char **ni = (char **)realloc(items, cap * sizeof(char *));
                if (!ni) {
                    for (size_t i = 0; i < count; i++)
                        free(items[i]);
                    free(items);
                    return MK_ERR_OOM;
                }
                items = ni;
            }
            items[count] = (char *)malloc(len + 1);
            if (!items[count]) {
                for (size_t i = 0; i < count; i++)
                    free(items[i]);
                free(items);
                return MK_ERR_OOM;
            }
            memcpy(items[count], p, len);
            items[count][len] = '\0';
            count++;
        }
        p = (*end == ',' || *end == '\n' || *end == '\r') ? end + 1 : end;
    }
    if (count == 0) {
        free(items);
        return MK_ERR_INVALID_ARGUMENT;
    }
    *items_out = items;
    *count_out = count;
    return MK_OK;
}

static void free_csv(char **items, size_t count)
{
    if (!items)
        return;
    for (size_t i = 0; i < count; i++)
        free(items[i]);
    free(items);
}

static char *bundle_to_json(const mk_bundle *bundle)
{
    char *text = NULL;
    size_t ncols = 0;
    jbuf b;
    mk_status st;

    st = mk_bundle_to_text(bundle, &text);
    if (st != MK_OK)
        return error_json(st, NULL);
    st = mk_bundle_column_count(bundle, &ncols);
    if (st != MK_OK) {
        mk_string_free(text);
        return error_json(st, NULL);
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"text\":");
    jb_str(&b, text);
    mk_string_free(text);
    jb_cat(&b, ",\"cells\":{");
    for (size_t i = 0; i < ncols; i++) {
        const char *col = NULL;
        char *cell = NULL;
        if (mk_bundle_column_name(bundle, i, &col) != MK_OK)
            continue;
        if (mk_bundle_get(bundle, col, &cell) != MK_OK)
            continue;
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, col);
        jb_cat(&b, ":");
        jb_str(&b, cell);
        mk_string_free(cell);
    }
    jb_cat(&b, "}}");
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_reading(const char *system_name, const char *grapheme)
{
    const mk_system *sys = NULL;
    mk_reading r;
    mk_status st;
    jbuf b;
    bool first_kind = true;

    mk_reading_init(&r);
    static const mk_reading_kind all_kinds[4] = {
        MK_READING_ENCODING, MK_READING_ALIAS, MK_READING_POLICY, MK_READING_PROJECTION
    };

    if (!grapheme || !*grapheme)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty grapheme");
    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);

    st = mk_system_reading(sys, grapheme, &r);
    if (st != MK_OK) {
        mk_reading_clear(&r);
        return error_json(st, NULL);
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"resolved\":");
    jb_cat(&b, r.status == MK_OK ? "true" : "false");
    jb_cat(&b, ",\"status\":");
    jb_str(&b, mk_status_string(r.status));
    jb_cat(&b, ",\"path\":");
    jb_str(&b, r.path ? r.path : "none");
    jb_cat(&b, ",\"read_as\":");
    if (r.read_as)
        jb_str(&b, r.read_as);
    else
        jb_cat(&b, "null");
    jb_cat(&b, ",\"kinds\":[");
    for (size_t i = 0; i < 4; i++) {
        if ((r.kinds & (unsigned)all_kinds[i]) != 0u) {
            if (!first_kind)
                jb_cat(&b, ",");
            jb_str(&b, mk_reading_kind_string(all_kinds[i]));
            first_kind = false;
        }
    }
    jb_cat(&b, "],\"steps\":[");
    for (size_t i = 0; i < mk_string_list_size(r.steps); i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_string_list_get(r.steps, i));
    }
    jb_cat(&b, "]}");
    mk_reading_clear(&r);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_ascii_chao_digits(const char *input)
{
    char *converted = NULL;
    mk_status st;
    jbuf b;

    if (!input)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty input");
    st = mk_ascii_chao_digits(input, &converted);
    if (st != MK_OK)
        return error_json(st, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"output\":");
    jb_str(&b, converted);
    jb_cat(&b, "}");
    mk_string_free(converted);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_weight_presets(void)
{
    mk_string_list *presets = NULL;
    mk_status st = mk_weight_presets(&presets);
    jbuf b;

    if (st != MK_OK)
        return error_json(st, NULL);
    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"presets\":[");
    for (size_t i = 0; i < mk_string_list_size(presets); i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_string_list_get(presets, i));
    }
    jb_cat(&b, "]}");
    mk_string_list_free(presets);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_system_fingerprint(const char *system_name)
{
    const mk_system *sys = NULL;
    const char *kind = "unknown";
    char *payload = NULL;
    char *digest = NULL;
    mk_status st;
    jbuf b;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    mk_system_kind(sys, &kind);
    st = mk_system_semantic_fingerprint(sys, &payload, &digest);
    if (st != MK_OK)
        return error_json(st, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"system\":");
    jb_str(&b, system_name);
    jb_cat(&b, ",\"kind\":");
    jb_str(&b, kind);
    jb_cat(&b, ",\"unicode_version\":");
    jb_str(&b, mk_unicode_version());
    jb_cat(&b, ",\"data_profile\":");
    jb_str(&b, mk_data_profile());
    jb_cat(&b, ",\"payload\":");
    jb_str(&b, payload);
    jb_cat(&b, ",\"digest\":");
    jb_str(&b, digest);
    jb_cat(&b, "}");
    mk_string_free(payload);
    mk_string_free(digest);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_sha256(const char *input)
{
    char *digest = NULL;
    mk_status st;
    jbuf b;

    if (!input)
        return error_json(MK_ERR_INVALID_ARGUMENT, "null input");
    st = mk_sha256_hex(input, strlen(input), &digest);
    if (st != MK_OK)
        return error_json(st, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"digest\":");
    jb_str(&b, digest);
    jb_cat(&b, "}");
    mk_string_free(digest);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_system_inventory(const char *system_name)
{
    const mk_system *sys = NULL;
    mk_string_list *inv = NULL;
    mk_status st;
    jbuf b;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = mk_system_inventory(sys, &inv);
    if (st != MK_OK)
        return error_json(st, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"graphemes\":[");
    for (size_t i = 0; i < mk_string_list_size(inv); i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_string_list_get(inv, i));
    }
    jb_cat(&b, "]}");
    mk_string_list_free(inv);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_segment_compare(
    const char *system_name,
    const char *a,
    const char *b_seg,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
)
{
    const mk_system *sys = NULL;
    mk_score_options opts;
    mk_segment_comparison d;
    mk_status st;
    char *detail = NULL;
    jbuf buf;

    mk_score_options_init(&opts);
    mk_segment_comparison_init(&d);
    if (!a || !*a || !b_seg || !*b_seg)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty segment");
    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = parse_score_options(node_weights, missing, unknown, inapplicable, &opts, &detail);
    if (st != MK_OK)
        return owned_error_json(st, detail);

    st = mk_system_segment_compare(sys, a, b_seg, &opts, &d);
    if (st != MK_OK)
        return pair_error_json(sys, st, a, b_seg);

    jb_init(&buf);
    jb_cat(&buf, "{\"ok\":true,\"a\":");
    jb_str(&buf, a);
    jb_cat(&buf, ",\"b\":");
    jb_str(&buf, b_seg);
    jb_cat(&buf, ",\"distance\":");
    jb_num(&buf, d.distance);
    jb_cat(&buf, ",\"numerator\":");
    jb_num(&buf, d.numerator);
    jb_cat(&buf, ",\"denominator\":");
    jb_num(&buf, d.denominator);
    jb_catf(&buf, ",\"dimensions_declared\":%zu", d.dimensions_declared);
    jb_catf(&buf, ",\"dimensions_either\":%zu", d.dimensions_either);
    jb_catf(&buf, ",\"dimensions_both\":%zu", d.dimensions_both);
    jb_catf(&buf, ",\"dimensions_compared\":%zu", d.dimensions_compared);
    jb_cat(&buf, ",\"joint_specification\":");
    jb_num(&buf, d.joint_specification);
    jb_cat(&buf, ",\"coverage\":");
    jb_num(&buf, d.coverage);
    jb_cat(&buf, ",\"comparability\":");
    jb_str(&buf, mk_comparability_string(d.comparability));
    jb_catf(&buf, ",\"composite\":%s}", d.composite ? "true" : "false");
    return jb_finish(&buf);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_distance_matrix_ex(
    const char *system_name,
    const char *segments_csv,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
)
{
    const mk_system *sys = NULL;
    mk_score_options opts;
    char **items = NULL;
    size_t count = 0;
    mk_status st;
    char *detail = NULL;
    jbuf b;

    mk_score_options_init(&opts);
    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = parse_score_options(node_weights, missing, unknown, inapplicable, &opts, &detail);
    if (st != MK_OK)
        return owned_error_json(st, detail);
    st = split_csv(segments_csv, MK_MATRIX_MAX, &items, &count);
    if (st != MK_OK)
        return error_json(st, "provide 1 to 100 segments");

    {
        double *dist = NULL;
        double *cov = NULL;
        bool *rec = NULL;

        st = score_matrix(sys, items, count, &opts, &rec, &dist, &cov);
        if (st != MK_OK) {
            free_csv(items, count);
            return error_json(st, NULL);
        }
        jb_init(&b);
        matrix_json(&b, items, count, rec, dist, cov);
        free(dist);
        free(cov);
        free(rec);
    }
    free_csv(items, count);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_bundle_columns(const char *system_name)
{
    const mk_system *sys = NULL;
    mk_bundle *bundle = NULL;
    size_t ncols = 0;
    mk_status st;
    jbuf b;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = mk_bundle_new(sys, &bundle);
    if (st != MK_OK)
        return error_json(st, NULL);
    st = mk_bundle_column_count(bundle, &ncols);
    if (st != MK_OK) {
        mk_bundle_free(bundle);
        return error_json(st, NULL);
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"columns\":[");
    for (size_t i = 0; i < ncols; i++) {
        const char *col = NULL;
        mk_string_list *vals = NULL;
        if (mk_bundle_column_name(bundle, i, &col) != MK_OK)
            continue;
        if (mk_bundle_column_values(bundle, col, &vals) != MK_OK)
            continue;
        if (i > 0)
            jb_cat(&b, ",");
        jb_cat(&b, "{\"name\":");
        jb_str(&b, col);
        jb_cat(&b, ",\"values\":[");
        for (size_t j = 0; j < mk_string_list_size(vals); j++) {
            if (j > 0)
                jb_cat(&b, ",");
            jb_str(&b, mk_string_list_get(vals, j));
        }
        jb_cat(&b, "]}");
        mk_string_list_free(vals);
    }
    jb_cat(&b, "]}");
    mk_bundle_free(bundle);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_bundle_from_grapheme(const char *system_name, const char *grapheme)
{
    const mk_system *sys = NULL;
    mk_bundle *bundle = NULL;
    mk_status st;
    char *out;

    if (!grapheme || !*grapheme)
        return error_json(MK_ERR_INVALID_ARGUMENT, "empty grapheme");
    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = mk_bundle_from_grapheme(sys, grapheme, &bundle);
    if (st != MK_OK)
        return error_json(st, grapheme);
    out = bundle_to_json(bundle);
    mk_bundle_free(bundle);
    return out;
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_bundle_parse(const char *system_name, const char *text)
{
    const mk_system *sys = NULL;
    mk_bundle *bundle = NULL;
    mk_status st;
    char *diagnostic = NULL;
    char *out;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = (text && *text) ? mk_bundle_from_text(sys, text, &bundle, &diagnostic) : mk_bundle_new(sys, &bundle);
    if (st != MK_OK)
        return bundle_error_json(st, diagnostic, text);
    out = bundle_to_json(bundle);
    mk_bundle_free(bundle);
    return out;
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_bundle_compare(
    const char *system_name,
    const char *text_a,
    const char *text_b,
    const char *node_weights
)
{
    const mk_system *sys = NULL;
    mk_bundle *ba = NULL;
    mk_bundle *bb = NULL;
    mk_bundle_comparison cmp;
    mk_status st;
    char *diagnostic = NULL;
    jbuf b;
    const char *nw = (node_weights && *node_weights) ? node_weights : NULL;

    mk_bundle_comparison_init(&cmp);
    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    if (nw && !mk_weight_preset_valid(nw)) {
        mk_string_list *names = NULL;
        char message[192];

        if (mk_weight_presets(&names) != MK_OK)
            return error_json(MK_ERR_OOM, NULL);
        snprintf(message, sizeof(message), "unknown weight preset '%.100s'", nw);
        return owned_error_json(MK_ERR_INVALID_ARGUMENT, listing_message(message, "presets", names));
    }
    st = (text_a && *text_a) ? mk_bundle_from_text(sys, text_a, &ba, &diagnostic) : mk_bundle_new(sys, &ba);
    if (st != MK_OK)
        return bundle_error_json(st, diagnostic, text_a);
    st = (text_b && *text_b) ? mk_bundle_from_text(sys, text_b, &bb, &diagnostic) : mk_bundle_new(sys, &bb);
    if (st != MK_OK) {
        mk_bundle_free(ba);
        return bundle_error_json(st, diagnostic, text_b);
    }

    {
        mk_score_options opts;

        mk_score_options_init(&opts);
        opts.node_weights = nw;
        st = mk_bundle_compare(ba, bb, &opts, &cmp);
    }
    mk_bundle_free(ba);
    mk_bundle_free(bb);
    if (st != MK_OK)
        return error_json(st, NULL);

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"distance\":");
    jb_num(&b, cmp.distance);
    jb_cat(&b, ",\"coverage\":");
    jb_num(&b, cmp.coverage);
    jb_cat(&b, ",\"minimum\":");
    jb_num(&b, cmp.minimum);
    jb_cat(&b, ",\"maximum\":");
    jb_num(&b, cmp.maximum);
    jb_cat(&b, ",\"comparability\":");
    jb_str(&b, mk_comparability_string(cmp.comparability));
    jb_cat(&b, "}");
    return jb_finish(&b);
}

static char *graphemes_json(const char *text, mk_string_list *list)
{
    jbuf b;

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,");
    if (text != NULL) {
        jb_cat(&b, "\"text\":");
        jb_str(&b, text);
        jb_cat(&b, ",");
    }
    jb_cat(&b, "\"graphemes\":[");
    for (size_t i = 0; i < mk_string_list_size(list); i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_string_list_get(list, i));
    }
    jb_cat(&b, "]}");
    return jb_finish(&b);
}

/* The compatible graphemes of a bundle, ranked by mean dissimilarity to the
 * anchors in `anchors_csv` (empty: inventory order). */
EMSCRIPTEN_KEEPALIVE
char *merkmal_bundle_matching(
    const char *system_name,
    const char *text,
    const char *anchors_csv
)
{
    const mk_system *sys = NULL;
    mk_bundle *bundle = NULL;
    mk_string_list *matches = NULL;
    char **anchors = NULL;
    size_t anchor_count = 0;
    char *canon = NULL;
    char *out;
    mk_status st;
    char *diagnostic = NULL;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    if (anchors_csv && *anchors_csv) {
        st = split_csv(anchors_csv, MK_MATRIX_MAX, &anchors, &anchor_count);
        if (st != MK_OK)
            return error_json(st, "provide at most 100 anchors");
    }
    st = (text && *text) ? mk_bundle_from_text(sys, text, &bundle, &diagnostic) : mk_bundle_new(sys, &bundle);
    if (st != MK_OK) {
        free_csv(anchors, anchor_count);
        return bundle_error_json(st, diagnostic, text);
    }
    st = mk_bundle_to_text(bundle, &canon);
    if (st == MK_OK)
        st = mk_bundle_compatible_graphemes(bundle, (const char *const *)anchors, anchor_count, &matches);
    mk_bundle_free(bundle);
    free_csv(anchors, anchor_count);
    if (st != MK_OK) {
        mk_string_free(canon);
        return error_json(st, NULL);
    }
    out = graphemes_json(canon, matches);
    mk_string_free(canon);
    mk_string_list_free(matches);
    return out;
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_matching(const char *system_name, const char *query, int exact)
{
    const mk_system *sys = NULL;
    mk_string_list *matches = NULL;
    char *out;
    mk_status st;
    char *diagnostic = NULL;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = mk_system_matching(sys, query ? query : "", exact != 0, &matches, &diagnostic);
    if (st != MK_OK)
        return bundle_error_json(st, diagnostic, query);
    out = graphemes_json(NULL, matches);
    mk_string_list_free(matches);
    return out;
}

/* At most this many segments for the set queries. */
#define MK_SET_MAX 500

EMSCRIPTEN_KEEPALIVE
char *merkmal_bundle_covering(const char *system_name, const char *segments_csv)
{
    const mk_system *sys = NULL;
    char **items = NULL;
    size_t count = 0;
    size_t failed_idx = 0;
    mk_bundle *bundle = NULL;
    char *out;
    mk_status st;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = split_csv(segments_csv, MK_SET_MAX, &items, &count);
    if (st != MK_OK)
        return error_json(st, "provide 1 to 500 segments");
    st = mk_bundle_covering(sys, (const char *const *)items, count, &bundle, &failed_idx);
    if (st != MK_OK) {
        out = error_json(st, failed_idx < count ? items[failed_idx] : NULL);
        free_csv(items, count);
        return out;
    }
    free_csv(items, count);
    out = bundle_to_json(bundle);
    mk_bundle_free(bundle);
    return out;
}

/* {"ok":true,"shared":[["column","value"],...]} in column order. */
EMSCRIPTEN_KEEPALIVE
char *merkmal_shared_features(const char *system_name, const char *segments_csv)
{
    const mk_system *sys = NULL;
    char **items = NULL;
    size_t count = 0;
    size_t failed_idx = 0;
    mk_string_list *shared = NULL;
    char *out;
    mk_status st;
    jbuf b;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = split_csv(segments_csv, MK_SET_MAX, &items, &count);
    if (st != MK_OK)
        return error_json(st, "provide 1 to 500 segments");
    st = mk_system_shared_features(sys, (const char *const *)items, count, &shared, &failed_idx);
    if (st != MK_OK) {
        out = error_json(st, failed_idx < count ? items[failed_idx] : NULL);
        free_csv(items, count);
        return out;
    }
    free_csv(items, count);
    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"shared\":[");
    for (size_t i = 0; i < mk_string_list_size(shared); i++) {
        const char *item = mk_string_list_get(shared, i);
        const char *eq = strchr(item, '=');
        size_t len = eq ? (size_t)(eq - item) : strlen(item);

        if (i > 0)
            jb_cat(&b, ",");
        jb_cat(&b, "[");
        jb_strn(&b, item, len);
        jb_cat(&b, ",");
        jb_str(&b, eq ? eq + 1 : "");
        jb_cat(&b, "]");
    }
    jb_cat(&b, "]}");
    mk_string_list_free(shared);
    return jb_finish(&b);
}

/* {"ok":true,"segments":[...],"columns":[...],"table":[[cell,...],...],
 *  "method":"exact"|"greedy","indistinguishable":[[...],...]} */
EMSCRIPTEN_KEEPALIVE
char *merkmal_minimal_matrix(const char *system_name, const char *segments_csv)
{
    const mk_system *sys = NULL;
    char **items = NULL;
    size_t count = 0;
    size_t failed_idx = 0;
    mk_minimal_matrix *m = NULL;
    char *out;
    mk_status st;
    jbuf b;
    size_t nseg;
    size_t ncol;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = split_csv(segments_csv, MK_SET_MAX, &items, &count);
    if (st != MK_OK)
        return error_json(st, "provide 1 to 500 segments");
    st = mk_minimal_matrix_new(sys, (const char *const *)items, count, &m, &failed_idx);
    if (st != MK_OK) {
        out = error_json(st, failed_idx < count ? items[failed_idx] : NULL);
        free_csv(items, count);
        return out;
    }
    free_csv(items, count);
    nseg = mk_minimal_matrix_segment_count(m);
    ncol = mk_minimal_matrix_column_count(m);
    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"segments\":[");
    for (size_t i = 0; i < nseg; i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_minimal_matrix_segment(m, i));
    }
    jb_cat(&b, "],\"columns\":[");
    for (size_t j = 0; j < ncol; j++) {
        if (j > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_minimal_matrix_column(m, j));
    }
    jb_cat(&b, "],\"table\":[");
    for (size_t i = 0; i < nseg; i++) {
        jb_cat(&b, i > 0 ? ",[" : "[");
        for (size_t j = 0; j < ncol; j++) {
            if (j > 0)
                jb_cat(&b, ",");
            jb_str(&b, mk_minimal_matrix_cell(m, i, j));
        }
        jb_cat(&b, "]");
    }
    jb_cat(&b, "],\"method\":");
    jb_str(&b, mk_minimal_matrix_method(m));
    jb_cat(&b, ",\"indistinguishable\":[");
    for (size_t g = 0; g < mk_minimal_matrix_group_count(m); g++) {
        mk_string_list *group = NULL;

        if (mk_minimal_matrix_group(m, g, &group) != MK_OK) {
            mk_minimal_matrix_free(m);
            free(b.data);
            return error_json(MK_ERR_OOM, NULL);
        }
        jb_cat(&b, g > 0 ? ",[" : "[");
        for (size_t i = 0; i < mk_string_list_size(group); i++) {
            if (i > 0)
                jb_cat(&b, ",");
            jb_str(&b, mk_string_list_get(group, i));
        }
        jb_cat(&b, "]");
        mk_string_list_free(group);
    }
    jb_cat(&b, "]}");
    mk_minimal_matrix_free(m);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_candidates_compare(
    const char *system_name,
    const char *candidates_csv,
    const char *other_csv,
    int other_is_set,
    const char *node_weights,
    const char *missing,
    const char *unknown,
    const char *inapplicable
)
{
    const mk_system *sys = NULL;
    mk_score_options opts;
    char **items_a = NULL;
    char **items_b = NULL;
    size_t count_a = 0;
    size_t count_b = 0;
    size_t failed_idx = 0;
    mk_candidates *ca = NULL;
    mk_candidates *cb = NULL;
    mk_candidate_comparison cmp;
    mk_status st;
    char *detail = NULL;
    jbuf b;

    mk_score_options_init(&opts);
    mk_candidate_comparison_init(&cmp);
    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = parse_score_options(node_weights, missing, unknown, inapplicable, &opts, &detail);
    if (st != MK_OK)
        return owned_error_json(st, detail);
    st = split_csv(candidates_csv, MK_MATRIX_MAX, &items_a, &count_a);
    if (st != MK_OK)
        return error_json(st, "candidates list invalid");

    st = mk_candidates_new(sys, (const char *const *)items_a, count_a, &ca, &failed_idx);
    if (st != MK_OK) {
        char *err = error_json(st, failed_idx < count_a ? items_a[failed_idx] : NULL);
        free_csv(items_a, count_a);
        return err;
    }
    free_csv(items_a, count_a);

    if (other_is_set) {
        st = split_csv(other_csv, MK_MATRIX_MAX, &items_b, &count_b);
        if (st != MK_OK) {
            mk_candidates_free(ca);
            return error_json(st, "second candidate list invalid");
        }
        st = mk_candidates_new(sys, (const char *const *)items_b, count_b, &cb, &failed_idx);
        if (st != MK_OK) {
            char *err = error_json(st, failed_idx < count_b ? items_b[failed_idx] : NULL);
            free_csv(items_b, count_b);
            mk_candidates_free(ca);
            return err;
        }
        free_csv(items_b, count_b);
        st = mk_candidates_compare(ca, cb, &opts, &cmp);
    } else {
        if (!other_csv || !*other_csv) {
            mk_candidates_free(ca);
            return error_json(MK_ERR_INVALID_ARGUMENT, "empty target segment");
        }
        st = mk_candidates_compare_segment(ca, other_csv, &opts, &cmp);
    }

    if (st != MK_OK) {
        mk_candidates_free(ca);
        mk_candidates_free(cb);
        return error_json(st, NULL);
    }

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"candidates_a\":[");
    for (size_t i = 0; i < mk_candidates_size(ca); i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_candidates_get(ca, i));
    }
    jb_cat(&b, "],\"candidates_b\":[");
    if (cb) {
        for (size_t i = 0; i < mk_candidates_size(cb); i++) {
            if (i > 0)
                jb_cat(&b, ",");
            jb_str(&b, mk_candidates_get(cb, i));
        }
    } else {
        jb_str(&b, other_csv);
    }
    jb_cat(&b, "],\"minimum\":");
    jb_num(&b, cmp.minimum);
    jb_cat(&b, ",\"maximum\":");
    jb_num(&b, cmp.maximum);
    jb_cat(&b, ",\"mean\":");
    jb_num(&b, cmp.mean);
    jb_cat(&b, ",\"min_pair\":[");
    jb_str(&b, mk_candidates_get(ca, cmp.argmin_a));
    jb_cat(&b, ",");
    jb_str(&b, cb ? mk_candidates_get(cb, cmp.argmin_b) : other_csv);
    jb_cat(&b, "],\"max_pair\":[");
    jb_str(&b, mk_candidates_get(ca, cmp.argmax_a));
    jb_cat(&b, ",");
    jb_str(&b, cb ? mk_candidates_get(cb, cmp.argmax_b) : other_csv);
    jb_catf(&b, "],\"pairs\":%zu}", cmp.pairs);

    mk_candidates_free(ca);
    mk_candidates_free(cb);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
char *merkmal_natural_classes(const char *system_name, const char *segments_csv)
{
    const mk_system *sys = NULL;
    char **items = NULL;
    size_t count = 0;
    size_t failed_idx = 0;
    mk_natural_classes *nc = NULL;
    mk_status st;
    jbuf b;
    size_t nseg;
    size_t ncls;
    size_t max_emit;

    st = get_system(system_name, &sys);
    if (st != MK_OK)
        return system_error_json(st, system_name);
    st = split_csv(segments_csv, MK_MATRIX_MAX, &items, &count);
    if (st != MK_OK)
        return error_json(st, "provide 1 to 100 segments");

    st = mk_natural_classes_new(sys, (const char *const *)items, count, &nc, &failed_idx);
    if (st != MK_OK) {
        char *err = error_json(st, failed_idx < count ? items[failed_idx] : NULL);
        free_csv(items, count);
        return err;
    }
    free_csv(items, count);

    nseg = mk_natural_classes_segment_count(nc);
    ncls = mk_natural_classes_count(nc);
    max_emit = ncls > 500 ? 500 : ncls;

    jb_init(&b);
    jb_cat(&b, "{\"ok\":true,\"segments\":[");
    for (size_t i = 0; i < nseg; i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_str(&b, mk_natural_classes_segment(nc, i));
    }
    jb_catf(&b, "],\"class_count\":%zu,\"classes\":[", ncls);
    for (size_t k = 0; k < max_emit; k++) {
        mk_string_list *members = NULL;
        mk_string_list *feats = NULL;
        if (k > 0)
            jb_cat(&b, ",");
        jb_cat(&b, "{\"members\":[");
        if (mk_natural_classes_members(nc, k, &members) == MK_OK) {
            for (size_t j = 0; j < mk_string_list_size(members); j++) {
                if (j > 0)
                    jb_cat(&b, ",");
                jb_str(&b, mk_string_list_get(members, j));
            }
            mk_string_list_free(members);
        }
        jb_cat(&b, "],\"features\":[");
        if (mk_natural_classes_features(nc, k, &feats) == MK_OK) {
            for (size_t j = 0; j < mk_string_list_size(feats); j++) {
                if (j > 0)
                    jb_cat(&b, ",");
                jb_str(&b, mk_string_list_get(feats, j));
            }
            mk_string_list_free(feats);
        }
        jb_cat(&b, "]}");
    }
    jb_cat(&b, "],\"similarity\":[");
    for (size_t i = 0; i < nseg; i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_cat(&b, "[");
        for (size_t j = 0; j < nseg; j++) {
            mk_natural_class_similarity sim;
            mk_natural_class_similarity_init(&sim);
            if (j > 0)
                jb_cat(&b, ",");
            if (mk_natural_classes_similarity(
                    nc,
                    mk_natural_classes_segment(nc, i),
                    mk_natural_classes_segment(nc, j),
                    &sim
                ) == MK_OK)
                jb_num(&b, sim.similarity);
            else
                jb_cat(&b, "null");
        }
        jb_cat(&b, "]");
    }
    jb_cat(&b, "],\"shared\":[");
    for (size_t i = 0; i < nseg; i++) {
        if (i > 0)
            jb_cat(&b, ",");
        jb_cat(&b, "[");
        for (size_t j = 0; j < nseg; j++) {
            mk_natural_class_similarity sim;
            mk_natural_class_similarity_init(&sim);
            if (j > 0)
                jb_cat(&b, ",");
            if (mk_natural_classes_similarity(
                    nc,
                    mk_natural_classes_segment(nc, i),
                    mk_natural_classes_segment(nc, j),
                    &sim
                ) == MK_OK)
                jb_catf(&b, "%zu", sim.shared);
            else
                jb_cat(&b, "0");
        }
        jb_cat(&b, "]");
    }
    jb_cat(&b, "]}");
    mk_natural_classes_free(nc);
    return jb_finish(&b);
}

EMSCRIPTEN_KEEPALIVE
const char *merkmal_version(void)
{
    return mk_version_string();
}

EMSCRIPTEN_KEEPALIVE
void merkmal_free(char *text)
{
    free(text);
}
