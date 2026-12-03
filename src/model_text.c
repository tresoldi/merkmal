/* The runtime-model text parser. See model_text.h. */

#include "model_text.h"

#include "array.h"
#include "classes.h"
#include "geometry.h"
#include "normalize.h"
#include "strings.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MK_MIN_EFFECT_PAIRS 3

/* ASCII whitespace, the field separator of the format. Not isspace: under a
 * single-byte locale it can classify bytes of a UTF-8 sequence as space and
 * split a grapheme. */
static bool mk_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

static char *mk_trim(char *line)
{
    char *end;

    while (*line != '\0' && mk_is_space(*line)) {
        line++;
    }
    end = line + strlen(line);
    while (end > line && mk_is_space(end[-1])) {
        end--;
    }
    *end = '\0';
    return line;
}

static char *mk_next_token(char **cursor)
{
    char *start;

    while (**cursor != '\0' && mk_is_space(**cursor)) {
        (*cursor)++;
    }
    if (**cursor == '\0') {
        return NULL;
    }
    start = *cursor;
    while (**cursor != '\0' && !mk_is_space(**cursor)) {
        (*cursor)++;
    }
    if (**cursor != '\0') {
        **cursor = '\0';
        (*cursor)++;
    }
    return start;
}

static void mk_free_entries(mki_builtin_entry *entries, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        size_t j;

        free(entries[i].grapheme);
        for (j = 0; j < entries[i].feature_count; j++) {
            free(entries[i].features[j]);
        }
        free(entries[i].features);
    }
    free(entries);
}

void mki_owned_valued_clear(mki_owned_valued *valued)
{
    size_t i;

    if (valued == NULL) {
        return;
    }
    for (i = 0; i < valued->feature_count; i++) {
        free(valued->feature_names[i]);
        free(valued->node_names[i]);
    }
    free(valued->feature_names);
    free(valued->node_names);
    free(valued->geometry_map);
    free(valued->dimension_weights);
    for (i = 0; i < valued->effect_count; i++) {
        free(valued->effect_storage[i].modifier);
        free(valued->effect_storage[i].feature_views);
        free(valued->effect_storage[i].states);
    }
    free(valued->effect_storage);
    free(valued->effects);
    memset(valued, 0, sizeof(*valued));
}

void mki_parsed_model_clear(mki_parsed_model *model)
{
    if (model == NULL) {
        return;
    }
    free(model->name);
    mk_free_entries(model->entries, model->entry_count);
    mki_owned_valued_clear(&model->valued);
    memset(model, 0, sizeof(*model));
}

/* Keeps the first problem found. A caller-supplied model that fails validation
 * needs to know which line and which token, not just MK_ERR_PARSE. */
static void mk_set_diagnostic(char **out, int line_no, const char *message, const char *detail)
{
    char buffer[512];

    if (out == NULL || *out != NULL) {
        return;
    }
    /* Truncation is acceptable here and only here: this builds a message for a
     * human, not a value the library acts on. A 600-character feature name
     * still produces a diagnostic naming the line and most of the token, which
     * is better than refusing to report the problem at all. */
    if (line_no > 0) {
        snprintf(buffer, sizeof(buffer), "line %d: %s: %s", line_no, message, detail);
    } else {
        snprintf(buffer, sizeof(buffer), "%s: %s", message, detail);
    }
    *out = mki_strdup_internal(buffer);
}

/* Appends an owned copy of `feature` without deduplicating; categorical rows
 * deduplicate during finalization, while valued rows reject duplicate feature
 * assignments on the same grapheme row. */
static mk_status mk_append_raw_token(
    char ***features,
    size_t *count,
    size_t *cap,
    const char *feature
)
{
    char **next = (char **)mki_grow_array(*features, cap, *count, 1, sizeof(**features), 8);

    if (next == NULL) {
        return MK_ERR_OOM;
    }
    *features = next;
    (*features)[*count] = mki_strdup_internal(feature);
    if ((*features)[*count] == NULL) {
        return MK_ERR_OOM;
    }
    (*count)++;
    return MK_OK;
}

/* Appends an owned copy of `feature` unless the row already has it: a label
 * written twice in a categorical row is one label, as in a compiled row. */
static mk_status mk_append_unique_feature(
    char ***features,
    size_t *count,
    size_t *cap,
    const char *feature
)
{
    size_t i;

    for (i = 0; i < *count; i++) {
        if (strcmp((*features)[i], feature) == 0) {
            return MK_OK;
        }
    }
    return mk_append_raw_token(features, count, cap, feature);
}

static mk_status mk_add_raw_entry(
    mki_builtin_entry **entries,
    int **entry_lines,
    size_t *count,
    size_t *cap,
    size_t *line_cap,
    int line_no,
    char *cursor
)
{
    char *grapheme;
    char **features = NULL;
    size_t feature_count = 0;
    size_t feature_cap = 0;
    mki_builtin_entry *next_entries;
    int *next_lines;

    grapheme = mk_next_token(&cursor);
    /* `+` is the word boundary of the tokenizers and is never looked up, so a
     * row for it could not be reached. */
    if (grapheme == NULL || strcmp(grapheme, "+") == 0) {
        return MK_ERR_PARSE;
    }

    while (1) {
        char *feature = mk_next_token(&cursor);
        mk_status status;
        if (feature == NULL) {
            break;
        }
        status = mk_append_raw_token(&features, &feature_count, &feature_cap, feature);
        if (status != MK_OK) {
            mki_free_items(features, feature_count);
            return status;
        }
    }
    if (feature_count == 0) {
        free(features);
        return MK_ERR_PARSE;
    }

    next_entries = (mki_builtin_entry *)mki_grow_array(
        *entries, cap, *count, 1, sizeof(**entries), 8
    );
    if (next_entries == NULL) {
        mki_free_items(features, feature_count);
        return MK_ERR_OOM;
    }
    *entries = next_entries;

    next_lines = (int *)mki_grow_array(
        *entry_lines, line_cap, *count, 1, sizeof(**entry_lines), 8
    );
    if (next_lines == NULL) {
        mki_free_items(features, feature_count);
        return MK_ERR_OOM;
    }
    *entry_lines = next_lines;

    /* Store the lookup key, not the spelling. Queries are normalized before
     * they reach an inventory, so a row stored as written with a precomposed
     * "ã" could never be matched, while the same row in a built-in inventory,
     * which the generator normalizes at build time, would be. Both model paths
     * share one normalization. */
    {
        char *key = NULL;
        mk_status status = mki_normalize_input_grapheme(grapheme, &key);

        if (status != MK_OK) {
            mki_free_items(features, feature_count);
            return status;
        }
        (*entries)[*count].grapheme = key;
    }
    (*entries)[*count].features = features;
    (*entries)[*count].feature_count = feature_count;
    (*entry_lines)[*count] = line_no;
    (*count)++;
    return MK_OK;
}

static int mk_compare_grapheme_pointers(const void *a, const void *b)
{
    /* Both casts add const rather than remove it. */
    const char *const *left = (const char *const *)a;
    const char *const *right = (const char *const *)b;

    return strcmp(*left, *right);
}

static int mk_compare_string_pointers(const void *a, const void *b)
{
    const char *const *left = (const char *const *)a;
    const char *const *right = (const char *const *)b;

    return strcmp(*left, *right);
}

/* Whether any grapheme is declared twice. Sorted and walked once rather than
 * compared against every earlier row so validation stays O(n log n). */
static mk_status mk_check_no_duplicate_grapheme(
    const mki_builtin_entry *entries,
    size_t entry_count,
    char **diagnostic
)
{
    const char **sorted;
    size_t i;

    if (entry_count < 2) {
        return MK_OK;
    }
    sorted = (const char **)malloc(entry_count * sizeof(*sorted));
    if (sorted == NULL) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < entry_count; i++) {
        sorted[i] = entries[i].grapheme;
    }
    qsort(sorted, entry_count, sizeof(*sorted), mk_compare_grapheme_pointers);
    for (i = 1; i < entry_count; i++) {
        if (strcmp(sorted[i - 1], sorted[i]) == 0) {
            mk_set_diagnostic(
                diagnostic,
                0,
                "strict validation: grapheme declared more than once",
                sorted[i]
            );
            free(sorted);
            return MK_ERR_PARSE;
        }
    }
    free(sorted);
    return MK_OK;
}

static mk_status mk_validate_strict_entries(
    const mki_builtin_entry *entries,
    size_t entry_count,
    char **diagnostic
)
{
    size_t i;
    size_t j;
    mk_status status;

    status = mk_check_no_duplicate_grapheme(entries, entry_count, diagnostic);
    if (status != MK_OK) {
        return status;
    }

    for (i = 0; i < entry_count; i++) {
        for (j = 0; j < entries[i].feature_count; j++) {
            if (!mki_geometry_knows_feature(entries[i].features[j])) {
                mk_set_diagnostic(
                    diagnostic,
                    0,
                    "strict validation: feature is unknown to the geometry and so cannot "
                    "affect any distance; add it to the geometry or use "
                    "'@validation permissive'",
                    entries[i].features[j]
                );
                return MK_ERR_PARSE;
            }
        }
        {
            int scorable = 0;
            for (j = 0; j < entries[i].feature_count; j++) {
                if (mki_geometry_scores_feature(entries[i].features[j])) {
                    scorable = 1;
                    break;
                }
            }
            if (!scorable) {
                mk_set_diagnostic(
                    diagnostic,
                    0,
                    "strict validation: grapheme has no feature that can affect a "
                    "distance, so every comparison involving it would score zero",
                    entries[i].grapheme
                );
                return MK_ERR_PARSE;
            }
        }
    }
    return MK_OK;
}

typedef struct mk_declared_feature {
    char *feature;
    char *node;
    int line_no;
} mk_declared_feature;

static void mk_free_declared_features(mk_declared_feature *items, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        free(items[i].feature);
        free(items[i].node);
    }
    free(items);
}

static int mk_compare_declared_features(const void *a, const void *b)
{
    const mk_declared_feature *left = (const mk_declared_feature *)a;
    const mk_declared_feature *right = (const mk_declared_feature *)b;

    return strcmp(left->feature, right->feature);
}

static bool mk_lookup_node_depth(const char *node, double *depth_out)
{
    size_t i;

    for (i = 0; i < mki_geometry_node_depth_count; i++) {
        if (mki_streq(mki_geometry_node_depths[i].node, node)) {
            *depth_out = mki_geometry_node_depths[i].depth;
            return true;
        }
    }
    *depth_out = 2.0;
    return false;
}

static bool mk_is_valued_state(char c)
{
    return c == '+' || c == '-' || c == '0' || c == '?' ||
        c == 'n' || c == '.' || c == 'o' || c == 'x';
}

static bool mk_is_comparable_valued_state(char c)
{
    return c == '+' || c == '-' || c == 'n' || c == 'o' || c == 'x';
}

static bool mk_find_declared_feature(
    char *const *feature_names,
    size_t count,
    const char *name,
    size_t name_len,
    size_t *index_out
)
{
    size_t lo = 0;
    size_t hi = count;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const char *candidate = feature_names[mid];
        int cmp = strncmp(name, candidate, name_len);

        if (cmp == 0 && candidate[name_len] != '\0') {
            cmp = -1;
        }
        if (cmp == 0) {
            *index_out = mid;
            return true;
        }
        if (cmp < 0) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return false;
}

static char *mk_format_valued_cell(const char *name, char state)
{
    size_t len = strlen(name);
    char *cell = (char *)malloc(len + 3);

    if (cell == NULL) {
        return NULL;
    }
    memcpy(cell, name, len);
    cell[len] = '=';
    cell[len + 1] = state;
    cell[len + 2] = '\0';
    return cell;
}

typedef struct mk_indexed_row {
    const char *grapheme;
    size_t index;
} mk_indexed_row;

static int mk_compare_indexed_rows(const void *a, const void *b)
{
    const mk_indexed_row *left = (const mk_indexed_row *)a;
    const mk_indexed_row *right = (const mk_indexed_row *)b;
    int cmp = strcmp(left->grapheme, right->grapheme);

    if (cmp != 0) {
        return cmp;
    }
    return left->index < right->index ? -1 : (left->index > right->index ? 1 : 0);
}

static bool mk_lookup_unique_row(
    const mk_indexed_row *rows,
    size_t row_count,
    const char *grapheme,
    size_t grapheme_len,
    size_t *row_index_out
)
{
    size_t lo = 0;
    size_t hi = row_count;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const char *candidate = rows[mid].grapheme;
        int cmp = strncmp(grapheme, candidate, grapheme_len);

        if (cmp == 0 && candidate[grapheme_len] != '\0') {
            cmp = -1;
        }
        if (cmp == 0) {
            *row_index_out = rows[mid].index;
            return true;
        }
        if (cmp < 0) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return false;
}

typedef struct mk_effect_pair {
    const char *modifier;
    size_t base_row;
    size_t marked_row;
} mk_effect_pair;

static int mk_compare_effect_pairs(const void *a, const void *b)
{
    const mk_effect_pair *left = (const mk_effect_pair *)a;
    const mk_effect_pair *right = (const mk_effect_pair *)b;
    int cmp = strcmp(left->modifier, right->modifier);

    if (cmp != 0) {
        return cmp;
    }
    if (left->base_row != right->base_row) {
        return left->base_row < right->base_row ? -1 : 1;
    }
    return left->marked_row < right->marked_row ? -1 : (left->marked_row > right->marked_row ? 1 : 0);
}

static mk_status mk_push_effect_pair(
    mk_effect_pair **pairs,
    size_t *count,
    size_t *cap,
    const char *modifier,
    size_t base_row,
    size_t marked_row
)
{
    mk_effect_pair *next = (mk_effect_pair *)mki_grow_array(
        *pairs, cap, *count, 1, sizeof(**pairs), 16
    );

    if (next == NULL) {
        return MK_ERR_OOM;
    }
    *pairs = next;
    (*pairs)[*count].modifier = modifier;
    (*pairs)[*count].base_row = base_row;
    (*pairs)[*count].marked_row = marked_row;
    (*count)++;
    return MK_OK;
}

static bool mk_match_suffix_diacritic(
    const char *grapheme,
    size_t len,
    const mki_diacritic_map *table,
    size_t table_count,
    const char **modifier_out,
    size_t *base_len_out
)
{
    size_t i;

    for (i = 0; i < table_count; i++) {
        size_t mark_len = strlen(table[i].mark);
        if (len > mark_len && memcmp(grapheme + len - mark_len, table[i].mark, mark_len) == 0) {
            *modifier_out = table[i].feature;
            *base_len_out = len - mark_len;
            return true;
        }
    }
    return false;
}

/* Learns per-mark feature transitions from the model's own inventory rows,
 * using the same rule as tools/generate_c_data.py (learn_valued_effects). */
static mk_status mk_learn_valued_effects(
    const mki_builtin_entry *entries,
    size_t entry_count,
    mki_owned_valued *valued
)
{
    static const char state_order[] = "+-.0?nox";
    mk_indexed_row *unique = NULL;
    size_t unique_count = 0;
    mk_effect_pair *pairs = NULL;
    size_t pair_count = 0;
    size_t pair_cap = 0;
    size_t *name_lens = NULL;
    char *setting = NULL;
    mki_owned_valued_effect *storage = NULL;
    size_t effect_count = 0;
    size_t effect_cap = 0;
    size_t F = valued->feature_count;
    size_t i;
    mk_status status = MK_OK;

    if (entry_count < MK_MIN_EFFECT_PAIRS || F == 0) {
        return MK_OK;
    }

    unique = (mk_indexed_row *)malloc(entry_count * sizeof(*unique));
    name_lens = (size_t *)malloc(F * sizeof(*name_lens));
    setting = (char *)malloc(F);
    if (unique == NULL || name_lens == NULL || setting == NULL) {
        status = MK_ERR_OOM;
        goto cleanup;
    }
    for (i = 0; i < F; i++) {
        name_lens[i] = strlen(valued->feature_names[i]);
    }
    for (i = 0; i < entry_count; i++) {
        unique[i].grapheme = entries[i].grapheme;
        unique[i].index = i;
    }
    qsort(unique, entry_count, sizeof(*unique), mk_compare_indexed_rows);
    for (i = 0; i < entry_count; i++) {
        if (unique_count == 0 ||
            strcmp(unique[unique_count - 1].grapheme, unique[i].grapheme) != 0) {
            unique[unique_count++] = unique[i];
        }
    }

    for (i = 0; i < unique_count; i++) {
        const char *g = unique[i].grapheme;
        size_t len = strlen(g);
        const char *modifier = NULL;
        size_t base_len = 0;
        size_t base_row = 0;
        size_t d;

        if (mk_match_suffix_diacritic(
                g,
                len,
                mki_default_combining_diacritics,
                mki_default_combining_diacritic_count,
                &modifier,
                &base_len
            ) ||
            mk_match_suffix_diacritic(
                g,
                len,
                mki_default_suffix_diacritics,
                mki_default_suffix_diacritic_count,
                &modifier,
                &base_len
            )) {
            if (mk_lookup_unique_row(unique, unique_count, g, base_len, &base_row)) {
                status = mk_push_effect_pair(
                    &pairs, &pair_count, &pair_cap, modifier, base_row, unique[i].index
                );
                if (status != MK_OK) {
                    goto cleanup;
                }
            }
        }

        for (d = 0; d < mki_default_prefix_diacritic_count; d++) {
            size_t mark_len = strlen(mki_default_prefix_diacritics[d].mark);
            if (len > mark_len &&
                memcmp(g, mki_default_prefix_diacritics[d].mark, mark_len) == 0) {
                if (mk_lookup_unique_row(
                        unique, unique_count, g + mark_len, len - mark_len, &base_row
                    )) {
                    status = mk_push_effect_pair(
                        &pairs,
                        &pair_count,
                        &pair_cap,
                        mki_default_prefix_diacritics[d].feature,
                        base_row,
                        unique[i].index
                    );
                    if (status != MK_OK) {
                        goto cleanup;
                    }
                }
                break;
            }
        }
    }

    if (pair_count > 1) {
        qsort(pairs, pair_count, sizeof(*pairs), mk_compare_effect_pairs);
    }

    i = 0;
    while (i < pair_count) {
        size_t start = i;
        size_t run_len;
        size_t f;
        size_t set_count = 0;
        size_t reproduced = 0;
        size_t p;

        while (i < pair_count && strcmp(pairs[i].modifier, pairs[start].modifier) == 0) {
            i++;
        }
        run_len = i - start;
        if (run_len < MK_MIN_EFFECT_PAIRS) {
            continue;
        }

        memset(setting, 0, F);
        for (f = 0; f < F; f++) {
            size_t counts[sizeof(state_order) - 1] = {0};
            size_t best_k = 0;
            size_t best_count = 0;
            size_t k;

            for (p = start; p < i; p++) {
                char b_state = entries[pairs[p].base_row].features[f][name_lens[f] + 1];
                char m_state = entries[pairs[p].marked_row].features[f][name_lens[f] + 1];
                if (m_state != b_state) {
                    for (k = 0; k < sizeof(state_order) - 1; k++) {
                        if (state_order[k] == m_state) {
                            counts[k]++;
                            break;
                        }
                    }
                }
            }
            for (k = 0; k < sizeof(state_order) - 1; k++) {
                if (counts[k] > best_count) {
                    best_count = counts[k];
                    best_k = k;
                }
            }
            if (best_count > 0 && 2 * best_count >= run_len) {
                setting[f] = state_order[best_k];
                set_count++;
            }
        }

        for (p = start; p < i; p++) {
            bool matches = true;

            for (f = 0; f < F; f++) {
                char b_state = entries[pairs[p].base_row].features[f][name_lens[f] + 1];
                char m_state = entries[pairs[p].marked_row].features[f][name_lens[f] + 1];
                char expected = setting[f] != '\0' ? setting[f] : b_state;
                if (expected != m_state) {
                    matches = false;
                    break;
                }
            }
            if (matches) {
                reproduced++;
            }
        }

        if (2 * reproduced >= run_len) {
            mki_owned_valued_effect *next_storage = (mki_owned_valued_effect *)mki_grow_array(
                storage, &effect_cap, effect_count, 1, sizeof(*storage), 4
            );
            char *mod_copy;
            char *states_copy;
            const char **views = NULL;
            size_t pos = 0;

            if (next_storage == NULL) {
                status = MK_ERR_OOM;
                goto cleanup;
            }
            storage = next_storage;
            mod_copy = mki_strdup_internal(pairs[start].modifier);
            states_copy = (char *)malloc(set_count + 1);
            if (set_count > 0) {
                views = (const char **)calloc(set_count, sizeof(*views));
            }
            if (mod_copy == NULL || states_copy == NULL || (set_count > 0 && views == NULL)) {
                free(mod_copy);
                free(states_copy);
                free(views);
                status = MK_ERR_OOM;
                goto cleanup;
            }
            for (f = 0; f < F; f++) {
                if (setting[f] != '\0') {
                    views[pos] = valued->feature_names[f];
                    states_copy[pos] = setting[f];
                    pos++;
                }
            }
            states_copy[set_count] = '\0';
            storage[effect_count].modifier = mod_copy;
            storage[effect_count].feature_views = views;
            storage[effect_count].states = states_copy;
            storage[effect_count].feature_count = set_count;
            effect_count++;
        }
    }

    if (effect_count > 0) {
        mki_valued_effect *effects =
            (mki_valued_effect *)calloc(effect_count, sizeof(*effects));
        if (effects == NULL) {
            status = MK_ERR_OOM;
            goto cleanup;
        }
        for (i = 0; i < effect_count; i++) {
            effects[i].modifier = storage[i].modifier;
            effects[i].features = storage[i].feature_views;
            effects[i].states = storage[i].states;
            effects[i].feature_count = storage[i].feature_count;
        }
        valued->effect_storage = storage;
        valued->effects = effects;
        valued->effect_count = effect_count;
        storage = NULL;
        effect_count = 0;
    }

cleanup:
    for (i = 0; i < effect_count; i++) {
        free(storage[i].modifier);
        free(storage[i].feature_views);
        free(storage[i].states);
    }
    free(storage);
    free(setting);
    free(name_lens);
    free(pairs);
    free(unique);
    return status;
}

mk_status mki_parse_model_text(
    const char *model_text,
    mki_parsed_model *out,
    char **diagnostic
)
{
    if (model_text == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    return mki_parse_model_text_n(model_text, strlen(model_text), out, diagnostic);
}

#define MK_MODEL_TEXT_FORMAT_VERSION 1L

static mk_status mk_check_format_version(const char *token, int line_no, char **diagnostic)
{
    const char *p;
    long version = 0;

    if (token == NULL || token[0] == '\0') {
        mk_set_diagnostic(diagnostic, line_no, "@format_version needs a version number", "(missing)");
        return MK_ERR_PARSE;
    }
    for (p = token; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            mk_set_diagnostic(diagnostic, line_no, "@format_version must be a positive integer", token);
            return MK_ERR_PARSE;
        }
        if (version <= MK_MODEL_TEXT_FORMAT_VERSION) {
            version = version * 10 + (*p - '0');
        }
    }
    if (version < 1) {
        mk_set_diagnostic(diagnostic, line_no, "@format_version must be a positive integer", token);
        return MK_ERR_PARSE;
    }
    if (version > MK_MODEL_TEXT_FORMAT_VERSION) {
        mk_set_diagnostic(
            diagnostic,
            line_no,
            "model text format version is newer than this library reads (it reads version 1)",
            token
        );
        return MK_ERR_UNSUPPORTED_MODEL;
    }
    return MK_OK;
}

typedef struct mk_model_parse {
    char *name;
    bool saw_type;
    mki_system_type kind;
    bool strict;
    char unknown_directive[256];
    int unknown_directive_line;
    mk_declared_feature *declared_features;
    size_t declared_feature_count;
    size_t declared_feature_cap;
    mki_builtin_entry *entries;
    int *entry_lines;
    size_t entry_count;
    size_t entry_cap;
    size_t entry_line_cap;
} mk_model_parse;

static char *mk_directive_args(char *line, const char *keyword)
{
    size_t n = strlen(keyword);

    if (strncmp(line, keyword, n) == 0 && mk_is_space(line[n])) {
        return line + n;
    }
    return NULL;
}

static mk_status mk_add_declared_feature(
    mk_model_parse *parse,
    char *args,
    int line_no,
    const char *trimmed,
    char **diagnostic
)
{
    char *feat = mk_next_token(&args);
    char *node = mk_next_token(&args);
    mk_declared_feature *next;
    char *feat_copy;
    char *node_copy;
    size_t i;

    if (feat == NULL || node == NULL || mk_next_token(&args) != NULL || strchr(feat, '=') != NULL) {
        mk_set_diagnostic(diagnostic, line_no, "@feature requires FEATURE and NODE", trimmed);
        return MK_ERR_PARSE;
    }
    for (i = 0; i < parse->declared_feature_count; i++) {
        if (strcmp(parse->declared_features[i].feature, feat) == 0) {
            mk_set_diagnostic(diagnostic, line_no, "@feature declared more than once", feat);
            return MK_ERR_PARSE;
        }
    }
    next = (mk_declared_feature *)mki_grow_array(
        parse->declared_features,
        &parse->declared_feature_cap,
        parse->declared_feature_count,
        1,
        sizeof(*parse->declared_features),
        8
    );
    if (next == NULL) {
        return MK_ERR_OOM;
    }
    parse->declared_features = next;
    feat_copy = mki_strdup_internal(feat);
    node_copy = mki_strdup_internal(node);
    if (feat_copy == NULL || node_copy == NULL) {
        free(feat_copy);
        free(node_copy);
        return MK_ERR_OOM;
    }
    parse->declared_features[parse->declared_feature_count].feature = feat_copy;
    parse->declared_features[parse->declared_feature_count].node = node_copy;
    parse->declared_features[parse->declared_feature_count].line_no = line_no;
    parse->declared_feature_count++;
    return MK_OK;
}

static mk_status mk_parse_line(
    mk_model_parse *parse,
    char *trimmed,
    int line_no,
    char **diagnostic
)
{
    char *args;
    char *token;

    if ((args = mk_directive_args(trimmed, "@validation")) != NULL) {
        token = mk_next_token(&args);
        if (token != NULL && mk_next_token(&args) == NULL && strcmp(token, "permissive") == 0) {
            parse->strict = false;
        } else if (token != NULL && mk_next_token(&args) == NULL && strcmp(token, "strict") == 0) {
            parse->strict = true;
        } else {
            mk_set_diagnostic(
                diagnostic,
                line_no,
                "@validation must be 'strict' or 'permissive'",
                token == NULL ? "(missing)" : trimmed
            );
            return MK_ERR_PARSE;
        }
    } else if ((args = mk_directive_args(trimmed, "@format_version")) != NULL) {
        token = mk_next_token(&args);
        if (mk_next_token(&args) != NULL) {
            mk_set_diagnostic(diagnostic, line_no, "@format_version takes one integer", trimmed);
            return MK_ERR_PARSE;
        }
        return mk_check_format_version(token, line_no, diagnostic);
    } else if ((args = mk_directive_args(trimmed, "@model")) != NULL) {
        token = mk_next_token(&args);
        if (parse->name != NULL) {
            mk_set_diagnostic(diagnostic, line_no, "@model is declared more than once", trimmed);
            return MK_ERR_PARSE;
        }
        if (token == NULL || mk_next_token(&args) != NULL) {
            mk_set_diagnostic(diagnostic, line_no, "@model takes exactly one name", trimmed);
            return MK_ERR_PARSE;
        }
        parse->name = mki_strdup_internal(token);
        if (parse->name == NULL) {
            return MK_ERR_OOM;
        }
    } else if ((args = mk_directive_args(trimmed, "@type")) != NULL) {
        if (parse->saw_type) {
            mk_set_diagnostic(diagnostic, line_no, "@type is declared more than once", trimmed);
            return MK_ERR_PARSE;
        }
        token = mk_next_token(&args);
        if (token == NULL) {
            return MK_ERR_UNSUPPORTED_MODEL;
        }
        if (mk_next_token(&args) != NULL) {
            mk_set_diagnostic(diagnostic, line_no, "@type takes exactly one kind", trimmed);
            return MK_ERR_PARSE;
        }
        if (strcmp(token, "categorical") == 0) {
            parse->kind = MKI_SYSTEM_CATEGORICAL;
            parse->saw_type = true;
        } else if (strcmp(token, "valued") == 0) {
            parse->kind = MKI_SYSTEM_VALUED;
            parse->saw_type = true;
        } else {
            mk_set_diagnostic(
                diagnostic,
                line_no,
                "unsupported runtime model @type (expected 'categorical' or 'valued')",
                token
            );
            return MK_ERR_UNSUPPORTED_MODEL;
        }
    } else if ((args = mk_directive_args(trimmed, "@feature")) != NULL) {
        return mk_add_declared_feature(parse, args, line_no, trimmed, diagnostic);
    } else if ((args = mk_directive_args(trimmed, "grapheme")) != NULL) {
        mk_status status = mk_add_raw_entry(
            &parse->entries,
            &parse->entry_lines,
            &parse->entry_count,
            &parse->entry_cap,
            &parse->entry_line_cap,
            line_no,
            args
        );
        if (status != MK_OK) {
            mk_set_diagnostic(diagnostic, line_no, "malformed grapheme row", trimmed);
            return status;
        }
    } else if ((args = mk_directive_args(trimmed, "@geometry")) != NULL) {
        token = mk_next_token(&args);
        /* `clements-hume` is the geometry's earlier name, kept as an alias. */
        if (token == NULL || mk_next_token(&args) != NULL ||
            (strcmp(token, "merkmal-default") != 0 && strcmp(token, "clements-hume") != 0)) {
            mk_set_diagnostic(
                diagnostic,
                line_no,
                "unsupported runtime geometry (only 'merkmal-default' is compiled)",
                token == NULL ? "(missing)" : token
            );
            return MK_ERR_UNSUPPORTED_MODEL;
        }
    } else if (mk_directive_args(trimmed, "feature") != NULL) {
        /* Readability rows in categorical models. */
    } else if (parse->unknown_directive_line == 0) {
        parse->unknown_directive_line = line_no;
        snprintf(parse->unknown_directive, sizeof(parse->unknown_directive), "%s", trimmed);
    }
    return MK_OK;
}

static mk_status mk_finalize_categorical_entries(
    mk_model_parse *parse,
    char **diagnostic
)
{
    size_t i;

    if (parse->declared_feature_count > 0) {
        mk_set_diagnostic(
            diagnostic,
            parse->declared_features[0].line_no,
            "@feature declarations apply only to '@type valued' models",
            parse->declared_features[0].feature
        );
        return MK_ERR_PARSE;
    }

    for (i = 0; i < parse->entry_count; i++) {
        mki_builtin_entry *entry = &parse->entries[i];
        char **dedup = NULL;
        size_t dedup_count = 0;
        size_t dedup_cap = 0;
        const char *added[MKI_MAX_CLASS_FEATURES];
        size_t added_count;
        size_t j;
        mk_status status;

        for (j = 0; j < entry->feature_count; j++) {
            status = mk_append_unique_feature(&dedup, &dedup_count, &dedup_cap, entry->features[j]);
            if (status != MK_OK) {
                mki_free_items(dedup, dedup_count);
                return status;
            }
        }
        if (mki_features_contain((const char *const *)dedup, dedup_count, "devoiced") ||
            mki_features_contain((const char *const *)dedup, dedup_count, "revoiced")) {
            size_t write_at = 0;

            for (j = 0; j < dedup_count; j++) {
                if (mki_voice_shift_overrides(
                        (const char *const *)dedup,
                        dedup_count,
                        dedup[j]
                    )) {
                    free(dedup[j]);
                    dedup[j] = NULL;
                }
            }
            for (j = 0; j < dedup_count; j++) {
                if (dedup[j] != NULL) {
                    dedup[write_at++] = dedup[j];
                }
            }
            dedup_count = write_at;
        }
        added_count = mki_class_features((const char *const *)dedup, dedup_count, added);
        for (j = 0; j < added_count; j++) {
            status = mk_append_unique_feature(&dedup, &dedup_count, &dedup_cap, added[j]);
            if (status != MK_OK) {
                mki_free_items(dedup, dedup_count);
                return status;
            }
        }
        mki_free_items(entry->features, entry->feature_count);
        entry->features = dedup;
        entry->feature_count = dedup_count;
    }

    if (parse->strict) {
        return mk_validate_strict_entries(parse->entries, parse->entry_count, diagnostic);
    }
    return MK_OK;
}

static mk_status mk_finalize_valued_model(
    mk_model_parse *parse,
    mki_owned_valued *valued,
    char **diagnostic
)
{
    size_t F = parse->declared_feature_count;
    char *states = NULL;
    size_t i;
    mk_status status;

    if (F == 0) {
        mk_set_diagnostic(
            diagnostic,
            0,
            "a '@type valued' model needs at least one '@feature FEATURE NODE' declaration",
            parse->name
        );
        return MK_ERR_PARSE;
    }

    for (i = 0; i < F; i++) {
        double depth = 2.0;
        if (!mk_lookup_node_depth(parse->declared_features[i].node, &depth) && parse->strict) {
            mk_set_diagnostic(
                diagnostic,
                parse->declared_features[i].line_no,
                "strict validation: @feature names unknown geometry node",
                parse->declared_features[i].node
            );
            return MK_ERR_PARSE;
        }
    }

    if (parse->strict) {
        status = mk_check_no_duplicate_grapheme(parse->entries, parse->entry_count, diagnostic);
        if (status != MK_OK) {
            return status;
        }
    }

    qsort(parse->declared_features, F, sizeof(*parse->declared_features), mk_compare_declared_features);

    valued->feature_names = (char **)calloc(F, sizeof(*valued->feature_names));
    valued->node_names = (char **)calloc(F, sizeof(*valued->node_names));
    valued->geometry_map = (mki_feature_node_map *)calloc(F, sizeof(*valued->geometry_map));
    valued->dimension_weights = (double *)calloc(F, sizeof(*valued->dimension_weights));
    if (valued->feature_names == NULL || valued->node_names == NULL ||
        valued->geometry_map == NULL || valued->dimension_weights == NULL) {
        free(valued->feature_names);
        free(valued->node_names);
        free(valued->geometry_map);
        free(valued->dimension_weights);
        memset(valued, 0, sizeof(*valued));
        return MK_ERR_OOM;
    }
    valued->feature_count = F;
    for (i = 0; i < F; i++) {
        double depth = 2.0;
        (void)mk_lookup_node_depth(parse->declared_features[i].node, &depth);
        valued->feature_names[i] = parse->declared_features[i].feature;
        valued->node_names[i] = parse->declared_features[i].node;
        parse->declared_features[i].feature = NULL;
        parse->declared_features[i].node = NULL;
        valued->geometry_map[i].feature = valued->feature_names[i];
        valued->geometry_map[i].node = valued->node_names[i];
        valued->dimension_weights[i] = 1.0 / depth;
    }

    states = (char *)malloc(F);
    if (states == NULL) {
        return MK_ERR_OOM;
    }

    for (i = 0; i < parse->entry_count; i++) {
        mki_builtin_entry *entry = &parse->entries[i];
        int line_no = parse->entry_lines[i];
        bool has_comparable = false;
        char **extras = NULL;
        size_t extra_count = 0;
        size_t extra_cap = 0;
        char **canonical = NULL;
        size_t j;

        memset(states, 0, F);
        for (j = 0; j < entry->feature_count; j++) {
            const char *tok = entry->features[j];
            const char *eq = strchr(tok, '=');
            size_t name_len;
            size_t idx = 0;

            if (eq == NULL || eq == tok || eq[1] == '\0' || eq[2] != '\0' ||
                !mk_is_valued_state(eq[1])) {
                mk_set_diagnostic(
                    diagnostic,
                    line_no,
                    "valued grapheme feature must be FEATURE=STATE (+, -, 0, ?, n, ., o, x)",
                    tok
                );
                mki_free_items(extras, extra_count);
                free(states);
                return MK_ERR_PARSE;
            }
            name_len = (size_t)(eq - tok);
            if (mk_find_declared_feature(valued->feature_names, F, tok, name_len, &idx)) {
                if (states[idx] != '\0') {
                    mk_set_diagnostic(
                        diagnostic,
                        line_no,
                        "feature assigned more than once on grapheme row",
                        tok
                    );
                    mki_free_items(extras, extra_count);
                    free(states);
                    return MK_ERR_PARSE;
                }
                states[idx] = eq[1];
                if (mk_is_comparable_valued_state(eq[1])) {
                    has_comparable = true;
                }
            } else if (parse->strict) {
                mk_set_diagnostic(
                    diagnostic,
                    line_no,
                    "strict validation: grapheme row names undeclared @feature",
                    tok
                );
                mki_free_items(extras, extra_count);
                free(states);
                return MK_ERR_PARSE;
            } else {
                size_t e;
                for (e = 0; e < extra_count; e++) {
                    if (strncmp(extras[e], tok, name_len) == 0 && extras[e][name_len] == '=') {
                        mk_set_diagnostic(
                            diagnostic,
                            line_no,
                            "feature assigned more than once on grapheme row",
                            tok
                        );
                        mki_free_items(extras, extra_count);
                        free(states);
                        return MK_ERR_PARSE;
                    }
                }
                status = mk_append_raw_token(&extras, &extra_count, &extra_cap, tok);
                if (status != MK_OK) {
                    mki_free_items(extras, extra_count);
                    free(states);
                    return status;
                }
            }
        }

        if (parse->strict && !has_comparable) {
            mk_set_diagnostic(
                diagnostic,
                line_no,
                "strict validation: grapheme has no comparable feature value",
                entry->grapheme
            );
            mki_free_items(extras, extra_count);
            free(states);
            return MK_ERR_PARSE;
        }

        if (extra_count > 1) {
            qsort(extras, extra_count, sizeof(*extras), mk_compare_string_pointers);
        }

        canonical = (char **)calloc(F + extra_count, sizeof(*canonical));
        if (canonical == NULL) {
            mki_free_items(extras, extra_count);
            free(states);
            return MK_ERR_OOM;
        }
        for (j = 0; j < F; j++) {
            canonical[j] = mk_format_valued_cell(
                valued->feature_names[j], states[j] != '\0' ? states[j] : '.'
            );
            if (canonical[j] == NULL) {
                mki_free_items(canonical, j);
                mki_free_items(extras, extra_count);
                free(states);
                return MK_ERR_OOM;
            }
        }
        for (j = 0; j < extra_count; j++) {
            canonical[F + j] = extras[j];
        }
        free(extras);

        mki_free_items(entry->features, entry->feature_count);
        entry->features = canonical;
        entry->feature_count = F + extra_count;
    }

    free(states);
    return mk_learn_valued_effects(parse->entries, parse->entry_count, valued);
}

static mk_status mk_finalize_model(
    mk_model_parse *parse,
    mki_parsed_model *out,
    char **diagnostic
)
{
    if (parse->name == NULL || !parse->saw_type || parse->entry_count == 0) {
        mk_set_diagnostic(
            diagnostic,
            0,
            "a model needs @model, '@type categorical' or '@type valued', and at least one grapheme row",
            parse->name == NULL
                ? "@model is missing"
                : (!parse->saw_type ? "@type is missing" : "no grapheme rows")
        );
        return MK_ERR_PARSE;
    }
    if (parse->strict && parse->unknown_directive_line != 0) {
        mk_set_diagnostic(
            diagnostic,
            parse->unknown_directive_line,
            "strict validation: unrecognized line; ignoring it would hide a typo, "
            "so use '@validation permissive' to allow it",
            parse->unknown_directive
        );
        return MK_ERR_PARSE;
    }
    if (parse->kind == MKI_SYSTEM_VALUED) {
        return mk_finalize_valued_model(parse, &out->valued, diagnostic);
    }
    return mk_finalize_categorical_entries(parse, diagnostic);
}

mk_status mki_parse_model_text_n(
    const char *model_text,
    size_t model_text_length,
    mki_parsed_model *out,
    char **diagnostic
)
{
    mk_model_parse parse;
    char *copy = NULL;
    char *line;
    int line_no = 0;
    mk_status status;

    if (out == NULL || model_text == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    memset(&parse, 0, sizeof(parse));
    parse.strict = true;

    if (memchr(model_text, '\0', model_text_length) != NULL) {
        mk_set_diagnostic(diagnostic, 0, "model text contains an embedded NUL byte", "");
        return MK_ERR_PARSE;
    }

    if (model_text_length == SIZE_MAX) {
        return MK_ERR_OOM;
    }
    copy = (char *)malloc(model_text_length + 1);
    if (copy == NULL) {
        return MK_ERR_OOM;
    }
    memcpy(copy, model_text, model_text_length);
    copy[model_text_length] = '\0';

    line = copy;
    while (line != NULL) {
        char *next = strchr(line, '\n');
        char *trimmed;

        if (next != NULL) {
            *next = '\0';
            next++;
        }
        line_no++;
        trimmed = mk_trim(line);
        if (trimmed[0] != '\0' && trimmed[0] != '#') {
            status = mk_parse_line(&parse, trimmed, line_no, diagnostic);
            if (status != MK_OK) {
                goto failed;
            }
        }
        line = next;
    }
    free(copy);
    copy = NULL;

    status = mk_finalize_model(&parse, out, diagnostic);
    if (status != MK_OK) {
        goto failed;
    }

    free(parse.entry_lines);
    mk_free_declared_features(parse.declared_features, parse.declared_feature_count);

    out->name = parse.name;
    out->kind = parse.kind;
    out->entries = parse.entries;
    out->entry_count = parse.entry_count;
    return MK_OK;

failed:
    free(copy);
    free(parse.name);
    free(parse.entry_lines);
    mk_free_declared_features(parse.declared_features, parse.declared_feature_count);
    mk_free_entries(parse.entries, parse.entry_count);
    mki_owned_valued_clear(&out->valued);
    return status;
}
