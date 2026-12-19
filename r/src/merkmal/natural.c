/* Natural classes of an inventory. See merkmal.h for the contract.
 *
 * Each segment becomes a fully specified bundle (src/bundle.c), and each
 * specified value of each column is an atom: a binary pole or a label of a
 * node group. An ordered scale contributes threshold atoms instead, "at or
 * below level t" and "above level t" for each cut t, as binary features such
 * as [high] and [low] do; their conjunctions are the ranges of the scale, so
 * the classes keep its order. An atom's extension is the set of inventory
 * segments that have it. The natural classes are the distinct non-empty sets
 * that a conjunction of one or more atoms picks out, found by closing the
 * atom extensions under intersection: every conjunction is an intersection of
 * atom extensions, and every intersection of them is a conjunction.
 *
 * Similarity follows Frisch, Pierrehumbert and Broe (2004): the classes that
 * contain both segments over those that contain both or exactly one. */

#include "merkmal.h"

#include "abi.h"
#include "strings.h"
#include "system.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Closure stops past this many classes rather than exhaust memory. */
#define MK_NATURAL_CLASSES_MAX ((size_t)1 << 20)

typedef struct mk_atom {
    size_t column;
    unsigned bit;
} mk_atom;

struct mk_natural_classes {
    const mk_system *system;
    char **graphemes;
    size_t count;
    size_t words;
    /* class i occupies classes[i * words .. (i + 1) * words) */
    uint64_t *classes;
    size_t class_count;
    /* the atoms of every segment, for describing a class */
    mk_bundle **bundles;
};

typedef struct mk_class_set {
    uint64_t *bits;
    size_t count;
    size_t capacity;
    size_t words;
    size_t *slots; /* hash table of class index + 1, 0 empty */
    size_t slot_count;
} mk_class_set;

static uint64_t mk_hash_bits(const uint64_t *bits, size_t words)
{
    uint64_t h = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < words; i++) {
        h ^= bits[i];
        h *= 1099511628211ULL;
        h ^= h >> 29;
    }
    return h;
}

static bool mk_set_rehash(mk_class_set *set, size_t slot_count)
{
    size_t *slots = calloc(slot_count, sizeof(*slots));
    size_t i;

    if (slots == NULL) {
        return false;
    }
    for (i = 0; i < set->count; i++) {
        size_t s = (size_t)(mk_hash_bits(set->bits + i * set->words, set->words) & (slot_count - 1));
        while (slots[s] != 0) {
            s = (s + 1) & (slot_count - 1);
        }
        slots[s] = i + 1;
    }
    free(set->slots);
    set->slots = slots;
    set->slot_count = slot_count;
    return true;
}

/* Adds `bits` unless present. MK_OK whether or not it was new; `*added` says. */
static mk_status mk_set_add(mk_class_set *set, const uint64_t *bits, bool *added)
{
    size_t s;

    *added = false;
    if ((set->count + 1) * 2 > set->slot_count && !mk_set_rehash(set, set->slot_count * 2)) {
        return MK_ERR_OOM;
    }
    s = (size_t)(mk_hash_bits(bits, set->words) & (set->slot_count - 1));
    while (set->slots[s] != 0) {
        if (memcmp(set->bits + (set->slots[s] - 1) * set->words, bits, set->words * sizeof(*bits)) == 0) {
            return MK_OK;
        }
        s = (s + 1) & (set->slot_count - 1);
    }
    if (set->count == MK_NATURAL_CLASSES_MAX) {
        return MK_ERR_UNSUPPORTED_MODEL;
    }
    if (set->count == set->capacity) {
        size_t capacity = set->capacity * 2;
        uint64_t *grown = realloc(set->bits, capacity * set->words * sizeof(*grown));
        if (grown == NULL) {
            return MK_ERR_OOM;
        }
        set->bits = grown;
        set->capacity = capacity;
    }
    memcpy(set->bits + set->count * set->words, bits, set->words * sizeof(*bits));
    set->slots[s] = ++set->count;
    *added = true;
    return MK_OK;
}

static bool mk_bits_empty(const uint64_t *bits, size_t words)
{
    size_t i;

    for (i = 0; i < words; i++) {
        if (bits[i] != 0) {
            return false;
        }
    }
    return true;
}

void mk_natural_classes_free(mk_natural_classes *classes)
{
    size_t i;

    if (classes == NULL) {
        return;
    }
    for (i = 0; i < classes->count; i++) {
        free(classes->graphemes[i]);
        mk_bundle_free(classes->bundles[i]);
    }
    free(classes->graphemes);
    free(classes->bundles);
    free(classes->classes);
    free(classes);
}

/* The distinct graphemes and their bundles. */
static mk_status mk_load_segments(
    mk_natural_classes *nc,
    const char *const *utf8_graphemes,
    size_t count,
    size_t *failed_index
)
{
    size_t i;
    size_t j;

    nc->graphemes = calloc(count, sizeof(*nc->graphemes));
    nc->bundles = calloc(count, sizeof(*nc->bundles));
    if (nc->graphemes == NULL || nc->bundles == NULL) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < count; i++) {
        bool seen = false;
        mk_status status;

        if (utf8_graphemes[i] == NULL) {
            if (failed_index != NULL) {
                *failed_index = i;
            }
            return MK_ERR_INVALID_ARGUMENT;
        }
        for (j = 0; j < nc->count; j++) {
            if (mki_streq(nc->graphemes[j], utf8_graphemes[i])) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        status = mk_bundle_from_grapheme(nc->system, utf8_graphemes[i], &nc->bundles[nc->count]);
        if (status != MK_OK) {
            if (failed_index != NULL) {
                *failed_index = i;
            }
            return status;
        }
        nc->graphemes[nc->count] = mki_strdup_internal(utf8_graphemes[i]);
        if (nc->graphemes[nc->count] == NULL) {
            mk_bundle_free(nc->bundles[nc->count]);
            nc->bundles[nc->count] = NULL;
            return MK_ERR_OOM;
        }
        nc->count++;
    }
    return MK_OK;
}

/* The distinct atom extensions, as the seed of the closure. */
static mk_status mk_seed_atoms(const mk_natural_classes *nc, mk_class_set *atoms)
{
    size_t columns = 0;
    size_t column;
    size_t i;
    uint64_t *bits = calloc(nc->words, sizeof(*bits));
    mk_status status = MK_OK;

    if (bits == NULL) {
        return MK_ERR_OOM;
    }
    (void)mk_bundle_column_count(nc->bundles[0], &columns);
    for (column = 0; column < columns && status == MK_OK; column++) {
        size_t levels = mki_bundle_column_levels(nc->bundles[0], column);
        unsigned bit;

        if (levels > 1) {
            size_t cut;

            for (cut = 1; cut < levels && status == MK_OK; cut++) {
                int side;

                for (side = 0; side < 2 && status == MK_OK; side++) {
                    bool any = false;
                    bool added;

                    memset(bits, 0, nc->words * sizeof(*bits));
                    for (i = 0; i < nc->count; i++) {
                        uint64_t mask;
                        uint64_t below = ((uint64_t)1 << cut) - 1;

                        if (mki_bundle_atoms(nc->bundles[i], column, &mask) &&
                            ((side == 0 && (mask & below)) || (side == 1 && (mask & ~below)))) {
                            bits[i / 64] |= (uint64_t)1 << (i % 64);
                            any = true;
                        }
                    }
                    if (any) {
                        status = mk_set_add(atoms, bits, &added);
                    }
                }
            }
            continue;
        }
        for (bit = 0; bit < 64 && status == MK_OK; bit++) {
            bool any = false;
            bool added;

            memset(bits, 0, nc->words * sizeof(*bits));
            for (i = 0; i < nc->count; i++) {
                uint64_t mask;

                if (mki_bundle_atoms(nc->bundles[i], column, &mask) && (mask & ((uint64_t)1 << bit))) {
                    bits[i / 64] |= (uint64_t)1 << (i % 64);
                    any = true;
                }
            }
            if (any) {
                status = mk_set_add(atoms, bits, &added);
            }
        }
    }
    free(bits);
    return status;
}

static mk_status mk_set_init(mk_class_set *set, size_t words)
{
    memset(set, 0, sizeof(*set));
    set->words = words;
    set->capacity = 64;
    set->bits = malloc(set->capacity * words * sizeof(*set->bits));
    if (set->bits == NULL || !mk_set_rehash(set, 128)) {
        free(set->bits);
        set->bits = NULL;
        return MK_ERR_OOM;
    }
    return MK_OK;
}

static void mk_set_clear(mk_class_set *set)
{
    free(set->bits);
    free(set->slots);
    memset(set, 0, sizeof(*set));
}

mk_status mk_natural_classes_new(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_natural_classes **out,
    size_t *failed_index
)
{
    mk_natural_classes *nc;
    mk_class_set atoms;
    mk_class_set classes;
    uint64_t *meet = NULL;
    size_t k;
    size_t a;
    size_t w;
    mk_status status;

    if (out != NULL) {
        *out = NULL;
    }
    if (system == NULL || utf8_graphemes == NULL || count == 0 || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    nc = calloc(1, sizeof(*nc));
    if (nc == NULL) {
        return MK_ERR_OOM;
    }
    nc->system = system;
    status = mk_load_segments(nc, utf8_graphemes, count, failed_index);
    if (status != MK_OK) {
        mk_natural_classes_free(nc);
        return status;
    }
    nc->words = (nc->count + 63) / 64;
    if (mk_set_init(&atoms, nc->words) != MK_OK) {
        mk_natural_classes_free(nc);
        return MK_ERR_OOM;
    }
    if (mk_set_init(&classes, nc->words) != MK_OK) {
        mk_set_clear(&atoms);
        mk_natural_classes_free(nc);
        return MK_ERR_OOM;
    }
    status = mk_seed_atoms(nc, &atoms);
    for (a = 0; a < atoms.count && status == MK_OK; a++) {
        bool added;
        status = mk_set_add(&classes, atoms.bits + a * nc->words, &added);
    }
    meet = malloc(nc->words * sizeof(*meet));
    if (meet == NULL && status == MK_OK) {
        status = MK_ERR_OOM;
    }
    /* Breadth-first closure: classes found later are intersected in turn, so
     * every conjunction is reached. */
    for (k = 0; k < classes.count && status == MK_OK; k++) {
        for (a = 0; a < atoms.count && status == MK_OK; a++) {
            bool added;

            for (w = 0; w < nc->words; w++) {
                meet[w] = classes.bits[k * nc->words + w] & atoms.bits[a * nc->words + w];
            }
            if (!mk_bits_empty(meet, nc->words)) {
                status = mk_set_add(&classes, meet, &added);
            }
        }
    }
    free(meet);
    mk_set_clear(&atoms);
    if (status != MK_OK) {
        mk_set_clear(&classes);
        mk_natural_classes_free(nc);
        return status;
    }
    nc->classes = classes.bits;
    nc->class_count = classes.count;
    free(classes.slots);
    *out = nc;
    return MK_OK;
}

size_t mk_natural_classes_segment_count(const mk_natural_classes *classes)
{
    return classes != NULL ? classes->count : 0;
}

const char *mk_natural_classes_segment(const mk_natural_classes *classes, size_t index)
{
    return classes != NULL && index < classes->count ? classes->graphemes[index] : NULL;
}

size_t mk_natural_classes_count(const mk_natural_classes *classes)
{
    return classes != NULL ? classes->class_count : 0;
}

static bool mk_member(const mk_natural_classes *nc, size_t class_index, size_t segment)
{
    return (nc->classes[class_index * nc->words + segment / 64] >> (segment % 64)) & 1u;
}

static int mk_segment_index(const mk_natural_classes *nc, const char *grapheme)
{
    size_t i;

    for (i = 0; i < nc->count; i++) {
        if (mki_streq(nc->graphemes[i], grapheme)) {
            return (int)i;
        }
    }
    return -1;
}

mk_status mk_natural_classes_members(const mk_natural_classes *classes, size_t class_index, mk_string_list **out)
{
    const char **items;
    size_t n = 0;
    size_t i;
    mk_status status;

    if (out != NULL) {
        *out = NULL;
    }
    if (classes == NULL || out == NULL || class_index >= classes->class_count) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    items = malloc(classes->count * sizeof(*items));
    if (items == NULL) {
        return MK_ERR_OOM;
    }
    for (i = 0; i < classes->count; i++) {
        if (mk_member(classes, class_index, i)) {
            items[n++] = classes->graphemes[i];
        }
    }
    status = mk_string_list_new(items, n, out);
    free(items);
    return status;
}

static unsigned mk_lowest_bit(uint64_t x)
{
    unsigned i = 0;

    while (i < 63 && !(x & ((uint64_t)1 << i))) {
        i++;
    }
    return i;
}

static unsigned mk_highest_bit(uint64_t x)
{
    unsigned i = 63;

    while (i > 0 && !(x & ((uint64_t)1 << i))) {
        i--;
    }
    return i;
}

/* Bits first..last inclusive. */
static uint64_t mk_bits_between(unsigned first, unsigned last)
{
    uint64_t upto = last >= 63 ? ~(uint64_t)0 : (((uint64_t)1 << (last + 1)) - 1);

    return upto & ~(((uint64_t)1 << first) - 1);
}

static mk_status mk_push_atom(
    const mk_natural_classes *classes,
    size_t column,
    uint64_t mask,
    char ***texts,
    size_t *n,
    size_t *cap
)
{
    mk_status status;

    if (*n == *cap) {
        size_t grown_cap = *cap ? *cap * 2 : 16;
        char **grown = realloc(*texts, grown_cap * sizeof(*grown));
        if (grown == NULL) {
            return MK_ERR_OOM;
        }
        *texts = grown;
        *cap = grown_cap;
    }
    status = mki_bundle_atom_text(classes->bundles[0], column, mask, &(*texts)[*n]);
    if (status == MK_OK) {
        (*n)++;
    }
    return status;
}

mk_status mk_natural_classes_features(const mk_natural_classes *classes, size_t class_index, mk_string_list **out)
{
    size_t columns = 0;
    size_t column;
    char **texts = NULL;
    size_t n = 0;
    size_t cap = 0;
    size_t i;
    mk_status status = MK_OK;

    if (out != NULL) {
        *out = NULL;
    }
    if (classes == NULL || out == NULL || class_index >= classes->class_count) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    (void)mk_bundle_column_count(classes->bundles[0], &columns);
    for (column = 0; column < columns && status == MK_OK; column++) {
        uint64_t common = ~(uint64_t)0;
        uint64_t span = 0;
        bool specified = true;

        for (i = 0; i < classes->count; i++) {
            uint64_t mask;

            if (!mk_member(classes, class_index, i)) {
                continue;
            }
            if (mki_bundle_atoms(classes->bundles[i], column, &mask)) {
                common &= mask;
                span |= mask;
            } else {
                common = 0;
                specified = false;
            }
        }
        if (mki_bundle_column_levels(classes->bundles[0], column) > 1) {
            /* The members' range of the scale, unless it is the whole range
             * the inventory uses, which says nothing about the class. */
            uint64_t used = 0;
            uint64_t interval;

            for (i = 0; i < classes->count; i++) {
                uint64_t mask;
                if (mki_bundle_atoms(classes->bundles[i], column, &mask)) {
                    used |= mask;
                }
            }
            if (!specified || span == 0) {
                continue;
            }
            interval = mk_bits_between(mk_lowest_bit(span), mk_highest_bit(span));
            if (mk_lowest_bit(span) == mk_lowest_bit(used) && mk_highest_bit(span) == mk_highest_bit(used)) {
                continue;
            }
            status = mk_push_atom(classes, column, interval, &texts, &n, &cap);
            continue;
        }
        for (i = 0; i < 64 && common != 0 && status == MK_OK; i++) {
            if (common & ((uint64_t)1 << i)) {
                status = mk_push_atom(classes, column, (uint64_t)1 << i, &texts, &n, &cap);
            }
        }
    }
    if (status == MK_OK) {
        status = mk_string_list_new((const char *const *)texts, n, out);
    }
    for (i = 0; i < n; i++) {
        free(texts[i]);
    }
    free(texts);
    return status;
}

mk_status mk_natural_classes_similarity(
    const mk_natural_classes *classes,
    const char *utf8_a,
    const char *utf8_b,
    mk_natural_class_similarity *out
)
{
    int ia;
    int ib;
    size_t k;

    if (!MKI_STRUCT_OK(out)) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    MKI_STRUCT_CLEAR(out);
    if (classes == NULL || utf8_a == NULL || utf8_b == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    ia = mk_segment_index(classes, utf8_a);
    ib = mk_segment_index(classes, utf8_b);
    if (ia < 0 || ib < 0) {
        return MK_ERR_UNKNOWN_GRAPHEME;
    }
    for (k = 0; k < classes->class_count; k++) {
        bool in_a = mk_member(classes, k, (size_t)ia);
        bool in_b = mk_member(classes, k, (size_t)ib);

        if (in_a && in_b) {
            out->shared++;
        } else if (in_a) {
            out->only_a++;
        } else if (in_b) {
            out->only_b++;
        }
    }
    if (out->shared + out->only_a + out->only_b > 0) {
        out->similarity = (double)out->shared / (double)(out->shared + out->only_a + out->only_b);
    }
    return MK_OK;
}
