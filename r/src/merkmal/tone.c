/* Chao tone. See tone.h.
 *
 * mk_merge_tone_digits and mk_split_tone are public API and inverses of each
 * other: the first moves a tone token onto its nucleus, the second takes it
 * back off. */

#include "tone.h"

#include "ipa.h"
#include "string_list.h"
#include "strings.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

/* One decoder for both Chao notations, and the only one in the library.
 *
 * The superscript digits carry levels 0-5. The IPA tone letters U+02E5-U+02E9
 * are the same notation written differently and run high to low, 5 down to 1;
 * there is no tone letter for level 0.
 *
 * One decoder, so that every caller accepts the same alphabet. If the
 * tokenizer grouped a run the merge step could not read, the merge step would
 * discard it as all-zero and "a˥" would lose its tone. */
int mki_chao_level(const char *p)
{
    if (p == NULL) {
        return -1;
    }
    if (mki_has_prefix(p, "⁰")) {
        return 0;
    }
    if (mki_has_prefix(p, "¹") || mki_has_prefix(p, "˩")) {
        return 1;
    }
    if (mki_has_prefix(p, "²") || mki_has_prefix(p, "˨")) {
        return 2;
    }
    if (mki_has_prefix(p, "³") || mki_has_prefix(p, "˧")) {
        return 3;
    }
    if (mki_has_prefix(p, "⁴") || mki_has_prefix(p, "˦")) {
        return 4;
    }
    if (mki_has_prefix(p, "⁵") || mki_has_prefix(p, "˥")) {
        return 5;
    }
    return -1;
}

bool mki_is_chao_digit(const char *p)
{
    return mki_chao_level(p) >= 0;
}

static bool mk_is_chao_digit_token(const char *s)
{
    const char *p = s;

    if (s == NULL || s[0] == '\0') {
        return false;
    }
    while (*p != '\0') {
        if (!mki_is_chao_digit(p)) {
            return false;
        }
        p += mki_utf8_step(p);
    }
    return true;
}

static bool mk_chao_token_has_nonzero(const char *s)
{
    const char *p = s;

    while (*p != '\0') {
        if (mki_chao_level(p) > 0) {
            return true;
        }
        p += mki_utf8_step(p);
    }
    return false;
}

/* A syllabic consonant is marked with U+0329 below, or with U+030D above a
 * letter with a descender (`ŋ̍`); IPA treats the two as one diacritic. */
static bool mk_segment_is_syllabic(const char *segment)
{
    const char *p = segment;

    while (*p != '\0') {
        if (mki_has_prefix(p, "̩") || mki_has_prefix(p, "̍")) {
            return true;
        }
        if (mki_is_combining_mark(p)) {
            p += mki_utf8_step(p);
            continue;
        }
        if (mki_is_vowel_letter(p)) {
            return true;
        }
        p += mki_utf8_step(p);
    }
    return false;
}

static mk_status mk_concat_strings(const char *a, const char *b, char **out)
{
    size_t a_len;
    size_t b_len;
    char *result;

    if (a == NULL || b == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    a_len = strlen(a);
    b_len = strlen(b);
    result = (char *)malloc(a_len + b_len + 1);
    if (result == NULL) {
        return MK_ERR_OOM;
    }
    memcpy(result, a, a_len);
    memcpy(result + a_len, b, b_len);
    result[a_len + b_len] = '\0';
    *out = result;
    return MK_OK;
}

mk_status mk_merge_tone_digits(
    const mk_string_list *segments,
    mk_string_list **out
)
{
    char **items;
    size_t count;
    size_t i;
    /* The latest syllabic item since the last word boundary, or `none`. Kept
     * as items are appended, so that each tone finds its host in constant
     * time rather than by walking back over the word, which would make a
     * long input quadratic. Appending tone digits to an item does not change
     * whether it is syllabic. */
    const size_t none = (size_t)-1;
    size_t last_syllabic = none;

    if (segments == NULL || out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    items = NULL;
    count = 0;

    if (segments->count > 0) {
        items = (char **)calloc(segments->count, sizeof(*items));
        if (items == NULL) {
            return MK_ERR_OOM;
        }
    }

    for (i = 0; i < segments->count; i++) {
        const char *segment = segments->items[i];
        /* The neutral tone `⁰` is not a pitch level and is not bound to a
         * nucleus (`a⁰` is not a grapheme), so it is kept as a token of its
         * own, as it resolves. */
        if (mk_is_chao_digit_token(segment) && mk_chao_token_has_nonzero(segment)) {
            size_t host = last_syllabic == none ? count : last_syllabic;

            /* With no syllabic segment before it in the word, the tone is kept
             * as a token of its own, joined to an unattached tone token just
             * before it, rather than dropped: it still resolves as a tone. */
            if (host == count && count > 0 && mk_is_chao_digit_token(items[count - 1]) &&
                mk_chao_token_has_nonzero(items[count - 1])) {
                host = count - 1;
            }
            if (host < count) {
                char *merged = NULL;
                mk_status status = mk_concat_strings(items[host], segment, &merged);
                if (status != MK_OK) {
                    mki_free_items(items, count);
                    return status;
                }
                free(items[host]);
                items[host] = merged;
                continue;
            }
        }

        items[count] = mki_strdup_internal(segment);
        if (items[count] == NULL) {
            mki_free_items(items, count);
            return MK_ERR_OOM;
        }
        if (mki_streq(segment, "+")) {
            last_syllabic = none;
        } else if (mk_segment_is_syllabic(segment)) {
            last_syllabic = count;
        }
        count++;
    }

    if (mki_string_list_adopt(items, count, out) != MK_OK) {
        mki_free_items(items, count);
        return MK_ERR_OOM;
    }
    return MK_OK;
}

mk_status mk_split_tone(
    const char *segment,
    char **base_out,
    char **tone_out
)
{
    const char *p;
    const char *run_start;
    const char *run_end;
    const char *end;
    const char *base_start;
    size_t base_len;
    size_t runs;

    if (segment == NULL || base_out == NULL || tone_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *base_out = NULL;
    *tone_out = NULL;
    if (segment[0] == '\0') {
        return MK_ERR_UNKNOWN_GRAPHEME;
    }

    /* Find the runs of Chao digits. The tone of a segment is one run, at its
     * end (as mk_merge_tone_digits writes it, `a˥˩`) or at its start (`˥˩a`,
     * which the resolver also reads); the rest is the base. */
    run_start = NULL;
    run_end = NULL;
    runs = 0;
    p = segment;
    while (*p != '\0') {
        if (mki_is_chao_digit(p)) {
            if (run_end != p) {
                runs++;
                run_start = p;
            }
            p += mki_utf8_step(p);
            run_end = p;
            continue;
        }
        p += mki_utf8_step(p);
    }
    end = p;
    if (runs == 0) {
        *base_out = mki_strdup_internal(segment);
        return *base_out == NULL ? MK_ERR_OOM : MK_OK;
    }
    /* A token that is nothing but tone has no base to split off; the caller is
     * holding a standalone tone cluster, which is not a segment. */
    if (runs == 1 && run_start == segment && run_end == end) {
        return MK_ERR_UNKNOWN_GRAPHEME;
    }
    /* Digits inside the segment (`a˥b`, the second vowel's tone in `a˥a`) or
     * at both ends are not one tone of the whole segment. */
    if (runs != 1 || (run_start != segment && run_end != end)) {
        return MK_ERR_PARSE;
    }
    if (run_end == end) {
        base_start = segment;
        base_len = (size_t)(run_start - segment);
    } else {
        base_start = run_end;
        base_len = (size_t)(end - run_end);
    }
    *base_out = (char *)malloc(base_len + 1);
    if (*base_out == NULL) {
        return MK_ERR_OOM;
    }
    memcpy(*base_out, base_start, base_len);
    (*base_out)[base_len] = '\0';
    *tone_out = (char *)malloc((size_t)(run_end - run_start) + 1);
    if (*tone_out == NULL) {
        free(*base_out);
        *base_out = NULL;
        return MK_ERR_OOM;
    }
    memcpy(*tone_out, run_start, (size_t)(run_end - run_start));
    (*tone_out)[run_end - run_start] = '\0';
    return MK_OK;
}
