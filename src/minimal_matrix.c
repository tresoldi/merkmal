/* Minimal distinguishing matrices: a smallest set of columns on which every
 * pair of the given segments that differs anywhere differs.
 *
 * Each segment is read as its fully specified bundle, and two cells differ
 * when neither is unknown (`?`, `*`) and their canonical texts differ: two
 * values, or a value against "does not apply". The pairs that differ in some
 * column are the elements of a set-cover problem whose sets are the columns.
 * Up to an exact limit of segments the cover is found by iterative deepening,
 * which returns the first smallest set in column order; past that limit, or
 * past a budget of search nodes, it is the greedy cover. Pairs that differ in
 * no column are reported as groups: the maximal cliques of the "differs in no
 * column" graph, which is not transitive when a cell is unknown.
 * See docs/guide/feature-queries.md. */

#include "minimal_matrix.h"

#include "array.h"
#include "string_list.h"
#include "strings.h"
#include "system.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct mk_minimal_matrix {
    char **segments; /* owned copies of the distinct graphemes, in input order */
    size_t segment_count;
    const char **columns; /* chosen column names, borrowed from the system */
    size_t column_count;
    char **cells; /* segment_count x column_count, row-major, owned */
    bool exact;
    size_t *members; /* group members as segment indexes, groups back to back */
    size_t *group_starts; /* group_count + 1 offsets into `members` */
    size_t group_count;
};

/* Bit sets of 64-bit words. */

static size_t mk_words(size_t bits)
{
    return (bits + 63) / 64;
}

static void mk_bit_set(uint64_t *set, size_t i)
{
    set[i / 64] |= (uint64_t)1 << (i % 64);
}

static bool mk_bit_get(const uint64_t *set, size_t i)
{
    return ((set[i / 64] >> (i % 64)) & 1u) != 0;
}

static size_t mk_bit_count(const uint64_t *set, size_t words)
{
    size_t n = 0;
    size_t i;

    for (i = 0; i < words; i++) {
        uint64_t x = set[i];
        while (x) {
            x &= x - 1;
            n++;
        }
    }
    return n;
}

static bool mk_bits_empty(const uint64_t *set, size_t words)
{
    size_t i;

    for (i = 0; i < words; i++) {
        if (set[i] != 0) {
            return false;
        }
    }
    return true;
}

/* |a & ~b| */
static size_t mk_bit_count_without(const uint64_t *a, const uint64_t *b, size_t words)
{
    size_t n = 0;
    size_t i;

    for (i = 0; i < words; i++) {
        uint64_t x = a[i] & ~b[i];
        while (x) {
            x &= x - 1;
            n++;
        }
    }
    return n;
}

/* Whether a is a subset of b. */
static bool mk_bits_within(const uint64_t *a, const uint64_t *b, size_t words)
{
    size_t i;

    for (i = 0; i < words; i++) {
        if ((a[i] & ~b[i]) != 0) {
            return false;
        }
    }
    return true;
}

static bool mk_bits_meet(const uint64_t *a, const uint64_t *b, size_t words)
{
    size_t i;

    for (i = 0; i < words; i++) {
        if ((a[i] & b[i]) != 0) {
            return true;
        }
    }
    return false;
}

/* Maximal cliques (Bron-Kerbosch, no pivot), recorded with two or more
 * members. Each level keeps its own candidate and excluded sets, and visits
 * the candidates present when the level began, in index order. */

typedef struct mk_cliques {
    size_t n;
    size_t words;
    const uint64_t *same; /* n rows of `words`: the "differs in no column" graph */
    size_t *members;
    size_t member_count;
    size_t member_cap;
    size_t *starts;
    size_t start_count;
    size_t start_cap;
} mk_cliques;

static mk_status mk_record_clique(mk_cliques *ctx, const size_t *clique, size_t size)
{
    size_t *grown;
    size_t i;

    grown = (size_t *)mki_grow_array(ctx->members, &ctx->member_cap, ctx->member_count, size, sizeof(*grown), 16);
    if (grown == NULL) {
        return MK_ERR_OOM;
    }
    ctx->members = grown;
    grown = (size_t *)mki_grow_array(ctx->starts, &ctx->start_cap, ctx->start_count, 1, sizeof(*grown), 8);
    if (grown == NULL) {
        return MK_ERR_OOM;
    }
    ctx->starts = grown;
    ctx->starts[ctx->start_count++] = ctx->member_count;
    for (i = 0; i < size; i++) {
        ctx->members[ctx->member_count++] = clique[i];
    }
    return MK_OK;
}

static mk_status mk_extend(
    mk_cliques *ctx,
    size_t *clique,
    size_t size,
    const uint64_t *candidates,
    const uint64_t *excluded
)
{
    size_t w = ctx->words;
    uint64_t *buffer;
    uint64_t *cand;
    uint64_t *excl;
    uint64_t *snapshot;
    uint64_t *next_cand;
    uint64_t *next_excl;
    mk_status status = MK_OK;
    size_t v;
    size_t i;

    if (mk_bits_empty(candidates, w) && mk_bits_empty(excluded, w)) {
        return size > 1 ? mk_record_clique(ctx, clique, size) : MK_OK;
    }
    buffer = (uint64_t *)malloc((5 * w + 1) * sizeof(*buffer));
    if (buffer == NULL) {
        return MK_ERR_OOM;
    }
    cand = buffer;
    excl = cand + w;
    snapshot = excl + w;
    next_cand = snapshot + w;
    next_excl = next_cand + w;
    memcpy(cand, candidates, w * sizeof(*cand));
    memcpy(excl, excluded, w * sizeof(*excl));
    memcpy(snapshot, candidates, w * sizeof(*snapshot));
    for (v = 0; status == MK_OK && v < ctx->n; v++) {
        const uint64_t *row = ctx->same + v * w;

        if (!mk_bit_get(snapshot, v)) {
            continue;
        }
        for (i = 0; i < w; i++) {
            next_cand[i] = cand[i] & row[i];
            next_excl[i] = excl[i] & row[i];
        }
        clique[size] = v;
        status = mk_extend(ctx, clique, size + 1, next_cand, next_excl);
        cand[v / 64] &= ~((uint64_t)1 << (v % 64));
        mk_bit_set(excl, v);
    }
    free(buffer);
    return status;
}

/* Groups compare as sequences of indexes: by the first index that differs,
 * and a group that is a prefix of another comes first. */
static int mk_group_cmp(const size_t *a, size_t a_len, const size_t *b, size_t b_len)
{
    size_t i;

    for (i = 0; i < a_len && i < b_len; i++) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return a_len < b_len ? -1 : (a_len > b_len ? 1 : 0);
}

static int mk_index_cmp(const void *x, const void *y)
{
    size_t a = *(const size_t *)x;
    size_t b = *(const size_t *)y;
    return a < b ? -1 : (a > b ? 1 : 0);
}

/* Fills the matrix's groups from the graph. */
static mk_status mk_find_groups(mk_minimal_matrix *m, const uint64_t *same, size_t n)
{
    mk_cliques ctx;
    uint64_t *all = NULL;
    uint64_t *none = NULL;
    size_t *clique = NULL;
    size_t *order = NULL;
    size_t g;
    size_t i;
    mk_status status = MK_OK;

    memset(&ctx, 0, sizeof(ctx));
    ctx.n = n;
    ctx.words = mk_words(n);
    ctx.same = same;
    all = (uint64_t *)calloc(ctx.words + 1, sizeof(*all));
    none = (uint64_t *)calloc(ctx.words + 1, sizeof(*none));
    clique = (size_t *)malloc((n + 1) * sizeof(*clique));
    if (all == NULL || none == NULL || clique == NULL) {
        status = MK_ERR_OOM;
    }
    for (i = 0; status == MK_OK && i < n; i++) {
        mk_bit_set(all, i);
    }
    if (status == MK_OK) {
        status = mk_extend(&ctx, clique, 0, all, none);
    }
    if (status == MK_OK && ctx.start_count > 0) {
        size_t *next;

        /* Sort each group, then the groups (insertion sort over group
         * indexes; there are few). */
        for (g = 0; g < ctx.start_count; g++) {
            size_t end = g + 1 < ctx.start_count ? ctx.starts[g + 1] : ctx.member_count;
            qsort(ctx.members + ctx.starts[g], end - ctx.starts[g], sizeof(size_t), mk_index_cmp);
        }
        order = (size_t *)malloc(ctx.start_count * sizeof(*order));
        m->members = (size_t *)malloc(ctx.member_count * sizeof(*m->members));
        m->group_starts = (size_t *)malloc((ctx.start_count + 1) * sizeof(*m->group_starts));
        if (order == NULL || m->members == NULL || m->group_starts == NULL) {
            status = MK_ERR_OOM;
        }
        for (g = 0; status == MK_OK && g < ctx.start_count; g++) {
            size_t j = g;
            size_t g_end = g + 1 < ctx.start_count ? ctx.starts[g + 1] : ctx.member_count;

            while (j > 0) {
                size_t p = order[j - 1];
                size_t p_end = p + 1 < ctx.start_count ? ctx.starts[p + 1] : ctx.member_count;

                if (mk_group_cmp(ctx.members + ctx.starts[p], p_end - ctx.starts[p], ctx.members + ctx.starts[g], g_end - ctx.starts[g]) <= 0) {
                    break;
                }
                order[j] = p;
                j--;
            }
            order[j] = g;
        }
        next = m->members;
        for (g = 0; status == MK_OK && g < ctx.start_count; g++) {
            size_t s = ctx.starts[order[g]];
            size_t e = order[g] + 1 < ctx.start_count ? ctx.starts[order[g] + 1] : ctx.member_count;

            m->group_starts[g] = (size_t)(next - m->members);
            memcpy(next, ctx.members + s, (e - s) * sizeof(*next));
            next += e - s;
        }
        if (status == MK_OK) {
            m->group_starts[ctx.start_count] = ctx.member_count;
            m->group_count = ctx.start_count;
        }
    }
    free(order);
    free(all);
    free(none);
    free(clique);
    free(ctx.members);
    free(ctx.starts);
    return status;
}

/* Set cover over the differing pairs. `masks` are the candidate columns'
 * pair sets, `m` of them, each `words` long; every pair is in some mask. */

typedef struct mk_cover {
    const uint64_t *masks;
    size_t m;
    size_t words;
    size_t pairs;
    const uint64_t *full;
} mk_cover;

/* Repeatedly the column covering the most uncovered pairs (the first on a
 * tie); the chosen columns in index order. */
static mk_status mk_greedy(const mk_cover *c, size_t *chosen, size_t *chosen_count)
{
    uint64_t *covered = (uint64_t *)calloc(c->words + 1, sizeof(*covered));
    size_t n = 0;
    size_t i;

    if (covered == NULL) {
        return MK_ERR_OOM;
    }
    while (mk_bit_count(covered, c->words) != c->pairs) {
        size_t best = c->m;
        size_t best_gain = 0;

        for (i = 0; i < c->m; i++) {
            size_t gain = mk_bit_count_without(c->masks + i * c->words, covered, c->words);
            if (gain > best_gain) {
                best = i;
                best_gain = gain;
            }
        }
        if (best == c->m) {
            break;
        }
        chosen[n++] = best;
        for (i = 0; i < c->words; i++) {
            covered[i] |= c->masks[best * c->words + i];
        }
    }
    free(covered);
    qsort(chosen, n, sizeof(*chosen), mk_index_cmp);
    *chosen_count = n;
    return MK_OK;
}

typedef enum mk_search_result { MK_SEARCH_NONE,
                                MK_SEARCH_FOUND,
                                MK_SEARCH_TIMEOUT } mk_search_result;

typedef struct mk_search {
    const mk_cover *cover;
    const uint64_t *suffix; /* (m + 1) rows: the union of masks i.. */
    size_t widest;
    size_t visited;
    size_t budget;
    uint64_t *levels; /* per depth: covered, then missing */
    size_t *chosen;
} mk_search;

/* Depth-first search for a cover of `k` columns, the columns tried in index
 * order, so the first found is the lexicographically first. Every node counts
 * against the budget, across the whole deepening. */
static mk_search_result mk_search_cover(mk_search *s, size_t k, size_t start, size_t depth)
{
    const mk_cover *c = s->cover;
    size_t w = c->words;
    const uint64_t *covered = s->levels + 2 * depth * w;
    uint64_t *missing = s->levels + (2 * depth + 1) * w;
    uint64_t *next = s->levels + 2 * (depth + 1) * w;
    size_t left;
    size_t i;
    size_t j;

    s->visited++;
    if (s->visited > s->budget) {
        return MK_SEARCH_TIMEOUT;
    }
    if (mk_bit_count(covered, w) == c->pairs) {
        return MK_SEARCH_FOUND;
    }
    left = k - depth;
    for (j = 0; j < w; j++) {
        missing[j] = c->full[j] & ~covered[j];
    }
    if (left == 0 || !mk_bits_within(missing, s->suffix + start * w, w)) {
        return MK_SEARCH_NONE;
    }
    if (mk_bit_count(missing, w) > left * s->widest) {
        return MK_SEARCH_NONE;
    }
    for (i = start; i < c->m; i++) {
        mk_search_result r;

        if (!mk_bits_within(missing, s->suffix + i * w, w)) {
            return MK_SEARCH_NONE;
        }
        if (!mk_bits_meet(c->masks + i * w, missing, w)) {
            continue;
        }
        for (j = 0; j < w; j++) {
            next[j] = covered[j] | c->masks[i * w + j];
        }
        s->chosen[depth] = i;
        r = mk_search_cover(s, k, i + 1, depth + 1);
        if (r != MK_SEARCH_NONE) {
            return r;
        }
    }
    return MK_SEARCH_NONE;
}

/* The lexicographically first smallest cover, of at most `upper` columns, by
 * iterative deepening; *found is false if the budget ran out first. */
static mk_status mk_exact(const mk_cover *c, size_t upper, size_t budget, size_t *chosen, size_t *chosen_count, bool *found)
{
    mk_search s;
    uint64_t *suffix = NULL;
    size_t total = mk_bit_count(c->full, c->words);
    size_t lower;
    size_t k;
    size_t i;
    size_t j;

    *found = false;
    memset(&s, 0, sizeof(s));
    suffix = (uint64_t *)calloc((c->m + 1) * c->words + 1, sizeof(*suffix));
    s.levels = (uint64_t *)calloc((2 * (upper + 2)) * c->words + 1, sizeof(*s.levels));
    s.chosen = (size_t *)malloc((upper + 1) * sizeof(*s.chosen));
    if (suffix == NULL || s.levels == NULL || s.chosen == NULL) {
        free(suffix);
        free(s.levels);
        free(s.chosen);
        return MK_ERR_OOM;
    }
    for (i = c->m; i-- > 0;) {
        for (j = 0; j < c->words; j++) {
            suffix[i * c->words + j] = suffix[(i + 1) * c->words + j] | c->masks[i * c->words + j];
        }
    }
    for (i = 0; i < c->m; i++) {
        size_t bits = mk_bit_count(c->masks + i * c->words, c->words);
        if (bits > s.widest) {
            s.widest = bits;
        }
    }
    s.cover = c;
    s.suffix = suffix;
    s.budget = budget;
    /* Every pair is in some mask, so widest is 0 only with no pairs, which
     * the caller never searches; the guard keeps the division defined. */
    lower = s.widest == 0 ? upper + 1 : (total + s.widest - 1) / s.widest;
    for (k = lower; k <= upper; k++) {
        mk_search_result r;

        memset(s.levels, 0, c->words * sizeof(*s.levels));
        r = mk_search_cover(&s, k, 0, 0);
        if (r == MK_SEARCH_TIMEOUT) {
            break;
        }
        if (r == MK_SEARCH_FOUND) {
            memcpy(chosen, s.chosen, k * sizeof(*chosen));
            *chosen_count = k;
            *found = true;
            break;
        }
    }
    free(suffix);
    free(s.levels);
    free(s.chosen);
    return MK_OK;
}

void mk_minimal_matrix_free(mk_minimal_matrix *matrix)
{
    size_t i;

    if (matrix == NULL) {
        return;
    }
    if (matrix->segments != NULL) {
        for (i = 0; i < matrix->segment_count; i++) {
            free(matrix->segments[i]);
        }
    }
    if (matrix->cells != NULL) {
        for (i = 0; i < matrix->segment_count * matrix->column_count; i++) {
            free(matrix->cells[i]);
        }
    }
    free(matrix->segments);
    free(matrix->columns);
    free(matrix->cells);
    free(matrix->members);
    free(matrix->group_starts);
    free(matrix);
}

static bool mk_unknown_text(const char *text)
{
    return mki_streq(text, "?") || mki_streq(text, "*");
}

mk_status mki_minimal_matrix_new_limited(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    size_t exact_limit,
    size_t node_budget,
    mk_minimal_matrix **out,
    size_t *failed_index
)
{
    mk_minimal_matrix *m = NULL;
    size_t *order = NULL; /* input index of each distinct grapheme */
    const char **names = NULL; /* every column name */
    char **texts = NULL; /* n x columns cell texts */
    int *ids = NULL; /* n x columns: per-column value id, -1 unknown */
    uint64_t *same = NULL;
    uint64_t *column_masks = NULL;
    uint64_t *masks = NULL;
    uint64_t *full = NULL;
    size_t *candidates = NULL;
    size_t *chosen = NULL;
    size_t n = 0;
    size_t columns = 0;
    size_t pairs = 0;
    size_t pair_words;
    size_t m_count = 0;
    size_t chosen_count = 0;
    size_t i;
    size_t j;
    size_t c;
    mk_status status = MK_OK;

    if (out != NULL) {
        *out = NULL;
    }
    if (system == NULL || utf8_graphemes == NULL || out == NULL || count == 0) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    for (i = 0; i < count; i++) {
        if (utf8_graphemes[i] == NULL) {
            if (failed_index != NULL) {
                *failed_index = i;
            }
            return MK_ERR_INVALID_ARGUMENT;
        }
    }

    m = (mk_minimal_matrix *)calloc(1, sizeof(*m));
    order = (size_t *)calloc(count, sizeof(*order));
    if (m == NULL || order == NULL) {
        status = MK_ERR_OOM;
        goto cleanup;
    }
    /* Repeated graphemes count once, at their first position. */
    for (i = 0; i < count; i++) {
        bool seen = false;
        for (j = 0; j < n && !seen; j++) {
            seen = strcmp(utf8_graphemes[order[j]], utf8_graphemes[i]) == 0;
        }
        if (!seen) {
            order[n++] = i;
        }
    }

    /* Every cell's text, and per column an id for each distinct known value. */
    for (i = 0; i < n; i++) {
        mk_bundle *bundle = NULL;

        status = mk_bundle_from_grapheme(system, utf8_graphemes[order[i]], &bundle);
        if (status != MK_OK) {
            if (failed_index != NULL) {
                *failed_index = order[i];
            }
            goto cleanup;
        }
        if (texts == NULL) {
            status = mk_bundle_column_count(bundle, &columns);
            names = (const char **)calloc(columns + 1, sizeof(*names));
            texts = (char **)calloc(n * columns + 1, sizeof(*texts));
            ids = (int *)calloc(n * columns + 1, sizeof(*ids));
            if (names == NULL || texts == NULL || ids == NULL) {
                status = MK_ERR_OOM;
            }
            for (c = 0; status == MK_OK && c < columns; c++) {
                status = mk_bundle_column_name(bundle, c, &names[c]);
            }
        }
        for (c = 0; status == MK_OK && c < columns; c++) {
            status = mki_bundle_cell_text(bundle, c, &texts[i * columns + c]);
        }
        mk_bundle_free(bundle);
        if (status != MK_OK) {
            goto cleanup;
        }
    }
    for (c = 0; c < columns; c++) {
        int next_id = 0;

        for (i = 0; i < n; i++) {
            const char *text = texts[i * columns + c];
            int id = -1;

            if (!mk_unknown_text(text)) {
                for (j = 0; j < i && id < 0; j++) {
                    if (ids[j * columns + c] >= 0 && strcmp(texts[j * columns + c], text) == 0) {
                        id = ids[j * columns + c];
                    }
                }
                if (id < 0) {
                    id = next_id++;
                }
            }
            ids[i * columns + c] = id;
        }
    }

    /* The pairs that differ in some column, numbered in (i, j) order; the
     * others are edges of the "differs in no column" graph. */
    same = (uint64_t *)calloc(n * mk_words(n) + 1, sizeof(*same));
    if (same == NULL) {
        status = MK_ERR_OOM;
        goto cleanup;
    }
    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n; j++) {
            bool differ = false;
            for (c = 0; c < columns && !differ; c++) {
                int a = ids[i * columns + c];
                int b = ids[j * columns + c];
                differ = a >= 0 && b >= 0 && a != b;
            }
            if (differ) {
                pairs++;
            } else {
                mk_bit_set(same + i * mk_words(n), j);
                mk_bit_set(same + j * mk_words(n), i);
            }
        }
    }
    status = mk_find_groups(m, same, n);
    if (status != MK_OK) {
        goto cleanup;
    }

    pair_words = mk_words(pairs);
    column_masks = (uint64_t *)calloc(columns * pair_words + 1, sizeof(*column_masks));
    full = (uint64_t *)calloc(pair_words + 1, sizeof(*full));
    candidates = (size_t *)malloc((columns + 1) * sizeof(*candidates));
    if (column_masks == NULL || full == NULL || candidates == NULL) {
        status = MK_ERR_OOM;
        goto cleanup;
    }
    {
        size_t p = 0;
        for (i = 0; i < n; i++) {
            for (j = i + 1; j < n; j++) {
                bool differ = false;
                for (c = 0; c < columns; c++) {
                    int a = ids[i * columns + c];
                    int b = ids[j * columns + c];
                    if (a >= 0 && b >= 0 && a != b) {
                        mk_bit_set(column_masks + c * pair_words, p);
                        differ = true;
                    }
                }
                if (differ) {
                    mk_bit_set(full, p);
                    p++;
                }
            }
        }
    }
    /* A column that tells nothing apart, or repeats an earlier column's
     * pairs, is never in the first smallest set in column order. */
    for (c = 0; c < columns; c++) {
        const uint64_t *mask = column_masks + c * pair_words;
        bool repeat = mk_bits_empty(mask, pair_words);

        for (j = 0; j < m_count && !repeat; j++) {
            repeat = memcmp(column_masks + candidates[j] * pair_words, mask, pair_words * sizeof(*mask)) == 0;
        }
        if (!repeat) {
            candidates[m_count++] = c;
        }
    }
    masks = (uint64_t *)calloc(m_count * pair_words + 1, sizeof(*masks));
    chosen = (size_t *)malloc((m_count + 1) * sizeof(*chosen));
    if (masks == NULL || chosen == NULL) {
        status = MK_ERR_OOM;
        goto cleanup;
    }
    for (j = 0; j < m_count; j++) {
        memcpy(masks + j * pair_words, column_masks + candidates[j] * pair_words, pair_words * sizeof(*masks));
    }

    m->exact = true;
    if (pairs > 0) {
        mk_cover cover;
        bool found = false;

        cover.masks = masks;
        cover.m = m_count;
        cover.words = pair_words;
        cover.pairs = pairs;
        cover.full = full;
        status = mk_greedy(&cover, chosen, &chosen_count);
        if (status == MK_OK && n <= exact_limit) {
            size_t *exact = (size_t *)malloc((chosen_count + 1) * sizeof(*exact));
            size_t exact_count = 0;

            if (exact == NULL) {
                status = MK_ERR_OOM;
            } else {
                status = mk_exact(&cover, chosen_count, node_budget, exact, &exact_count, &found);
                if (status == MK_OK && found) {
                    memcpy(chosen, exact, exact_count * sizeof(*chosen));
                    chosen_count = exact_count;
                }
                free(exact);
            }
        }
        if (status != MK_OK) {
            goto cleanup;
        }
        m->exact = found;
    }

    m->segment_count = n;
    m->column_count = chosen_count;
    m->segments = (char **)calloc(n + 1, sizeof(*m->segments));
    m->columns = (const char **)calloc(chosen_count + 1, sizeof(*m->columns));
    m->cells = (char **)calloc(n * chosen_count + 1, sizeof(*m->cells));
    if (m->segments == NULL || m->columns == NULL || m->cells == NULL) {
        status = MK_ERR_OOM;
        goto cleanup;
    }
    for (j = 0; j < chosen_count; j++) {
        m->columns[j] = names[candidates[chosen[j]]];
    }
    for (i = 0; i < n; i++) {
        m->segments[i] = mki_strdup_internal(utf8_graphemes[order[i]]);
        if (m->segments[i] == NULL) {
            status = MK_ERR_OOM;
            goto cleanup;
        }
        for (j = 0; j < chosen_count; j++) {
            /* Moved out of `texts`, which no longer frees it. */
            size_t from = i * columns + candidates[chosen[j]];
            m->cells[i * chosen_count + j] = texts[from];
            texts[from] = NULL;
        }
    }
    *out = m;
    m = NULL;

cleanup:
    if (texts != NULL) {
        for (i = 0; i < n * columns; i++) {
            free(texts[i]);
        }
    }
    free(texts);
    free(ids);
    free(names);
    free(order);
    free(same);
    free(column_masks);
    free(masks);
    free(full);
    free(candidates);
    free(chosen);
    mk_minimal_matrix_free(m);
    return status;
}

mk_status mk_minimal_matrix_new(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_minimal_matrix **out,
    size_t *failed_index
)
{
    return mki_minimal_matrix_new_limited(
        system, utf8_graphemes, count, MK_MINIMAL_MATRIX_EXACT_LIMIT, MK_MINIMAL_MATRIX_NODE_BUDGET, out, failed_index
    );
}

size_t mk_minimal_matrix_segment_count(const mk_minimal_matrix *matrix)
{
    return matrix == NULL ? 0 : matrix->segment_count;
}

const char *mk_minimal_matrix_segment(const mk_minimal_matrix *matrix, size_t index)
{
    return matrix == NULL || index >= matrix->segment_count ? NULL : matrix->segments[index];
}

size_t mk_minimal_matrix_column_count(const mk_minimal_matrix *matrix)
{
    return matrix == NULL ? 0 : matrix->column_count;
}

const char *mk_minimal_matrix_column(const mk_minimal_matrix *matrix, size_t index)
{
    return matrix == NULL || index >= matrix->column_count ? NULL : matrix->columns[index];
}

const char *mk_minimal_matrix_cell(const mk_minimal_matrix *matrix, size_t segment, size_t column)
{
    if (matrix == NULL || segment >= matrix->segment_count || column >= matrix->column_count) {
        return NULL;
    }
    return matrix->cells[segment * matrix->column_count + column];
}

const char *mk_minimal_matrix_method(const mk_minimal_matrix *matrix)
{
    if (matrix == NULL) {
        return NULL;
    }
    return matrix->exact ? "exact" : "greedy";
}

size_t mk_minimal_matrix_group_count(const mk_minimal_matrix *matrix)
{
    return matrix == NULL ? 0 : matrix->group_count;
}

mk_status mk_minimal_matrix_group(const mk_minimal_matrix *matrix, size_t index, mk_string_list **out)
{
    const char **items;
    size_t start;
    size_t size;
    size_t i;
    mk_status status;

    if (out != NULL) {
        *out = NULL;
    }
    if (matrix == NULL || out == NULL || index >= matrix->group_count) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    start = matrix->group_starts[index];
    size = matrix->group_starts[index + 1] - start;
    items = (const char **)malloc((size + 1) * sizeof(*items));
    if (items == NULL) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < size; i++) {
        items[i] = matrix->segments[matrix->members[start + i]];
    }
    status = mki_string_list_from_borrowed(items, size, out);
    free(items);
    return status;
}
