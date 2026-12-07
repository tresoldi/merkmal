/* Normalization. See normalize.h for what the entry points are for. */

#include "normalize.h"

#include "generated/builtin_data.h"
#include "strings.h"
#include "unicode_norm.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

static const char *mk_resolve_slash(const char *s)
{
    const char *last;
    const char *p;

    last = NULL;
    for (p = s; *p != '\0'; p++) {
        if (*p == '/') {
            last = p;
        }
    }
    if (last != NULL && last[1] != '\0') {
        return last + 1;
    }
    return s;
}

/* Both stress marks are two bytes in UTF-8. */
static const char *mk_strip_leading_stress(const char *s)
{
    while (mki_has_prefix(s, "ˈ") || mki_has_prefix(s, "ˌ")) {
        s += 2;
    }
    return s;
}

static const mki_decomposition *mk_find_decomposition(const char *p)
{
    size_t i;

    for (i = 0; i < mki_default_decomposition_count; i++) {
        if (mki_has_prefix(p, mki_default_decompositions[i].composed)) {
            return &mki_default_decompositions[i];
        }
    }
    return NULL;
}

/* Source spellings that are not canonical decompositions and so cannot come
 * from the table: the IPA script g, the six affricate ligatures, ASCII stand-ins
 * for the apostrophe and the length mark, and cedilla-c.
 *
 * "ç" is here for a specific reason. The generator emits a decomposition only
 * when every mark of the letter is one the feature system understands, and
 * cedilla is not among them, so "ç" is excluded from the table and needs a hand
 * mapping. Any other precomposed letter carrying an uninterpretable mark is
 * deliberately left composed, and therefore rejected rather than guessed at. */
static const mki_decomposition mk_source_conventions[] = {
    {"ɡ", "g"},
    {"ʣ", "dz"},
    {"ʤ", "dʒ"},
    {"ʥ", "dʑ"},
    {"ʦ", "ts"},
    {"ʧ", "tʃ"},
    {"ʨ", "tɕ"},
    {"ç", "ç"},
    /* U+1E5B, CLTS v2's retroflex trill, for the same reason as "ç": the dot
     * below is not a mark the generator decomposes letters for. */
    {"ṛ", "ṛ"},
    {"’", "ʼ"},
    {"'", "ʼ"},
    {":", "ː"},
    /* U+0331 MACRON BELOW is not IPA; CLTS reads it as U+0320, retraction,
     * and so does this. */
    {"\xcc\xb1", "\xcc\xa0"},
    /* U+035C, the tie bar below, is dropped, as CLTS drops it: "a͜i" is read
     * as "ai" and "t͜s" as "ts". The tie bar above stays, since compiled rows
     * carry it (P-base's "ɡ͡b") and the resolver gives it its own meaning. */
    {"\xcd\x9c", ""},
    /* CLTS writes some affricates with a superscript release letter, as rows
     * of their own: "tˢ" is the affricate "ts", not a "t" with a sibilant
     * release, which "ˢ" marks after any other consonant ("pˢ"). */
    {"tˢ", "ts"},
    {"dᶻ", "dz"},
    {"pᶠ", "pf"},
    {"bᵛ", "bv"},
    {"kˣ", "kx"},
    {"qᵡ", "qχ"},
    /* U+01DD TURNED E is a source convention for schwa: CLTS v1.4.1 names it
     * "unrounded mid central vowel", the name this inventory gives U+0259, and
     * no bundled model carries it as a row of its own. A lookalike an author
     * reached for, not a distinct sound.
     *
     * U+026B L WITH MIDDLE TILDE is BIPA's grapheme for the velarized lateral,
     * which CLTS v1.4.1 names exactly what "lˠ" resolves to here. PHOIBLE
     * carries `ɫ` as its own inventory row with different feature values, so
     * applying this mapping before lookup and unconditionally would not add a
     * spelling -- it would destroy a contrast PHOIBLE draws.
     *
     * The resolver tries the written form against the inventory before
     * applying anything here, so a convention cannot shadow a grapheme a
     * system actually has. `ɫ` resolves for the categorical systems, which lack
     * it, and stays its own segment in PHOIBLE, which has it. */
    {"ɫ", "lˠ"},
    {"ǝ", "ə"},
    /* U+025A and U+025D are the IPA's precomposed rhotacized central vowels,
     * the usual spelling of American English "butter" and "bird". CLTS v1.4.1
     * names them as it names "ə˞" and "ɜ˞", which every bundled system reads.
     * PHOIBLE carries "ɚ" as a row of its own, and the inventory-first lookup
     * keeps it so. */
    {"ɚ", "ə˞"},
    {"ɝ", "ɜ˞"},
    /* U+02C1 MODIFIER LETTER REVERSED GLOTTAL STOP is how Semitist and much
     * Arabic-dialect literature writes pharyngealization; the IPA letter is
     * U+02E4, which every bundled system reads. */
    {"ˁ", "ˤ"},
    /* U+03B5 GREEK SMALL LETTER EPSILON, a lookalike reached for in place of
     * U+025B, as U+01DD is for schwa. */
    {"ε", "ɛ"},
    /* The lowered dental fricative is the usual spelling of the dental
     * approximant (Spanish "cada"), and CLTS writes that segment "ɹ̪". Read
     * as a base with a diacritic, "ð̞" would be a lowered fricative, a
     * different segment. Inventory-first lookup keeps "ð̞" for any system that
     * lists it as a row of its own. */
    {"ð̞", "ɹ̪"}
};

/* The kind of each entry above, in the same order: ENCODING where the two
 * spellings are one symbol written with different code points (a ligature, a
 * lookalike letter, an ASCII stand-in, a precomposed letter), ALIAS where they
 * are two notations of one segment, by a convention CLTS documents. The colon
 * is an ALIAS: it is the conventional spelling of length in many sources, not
 * a lookalike of the length mark. */
static const mk_reading_kind mk_source_convention_kinds[] = {
    MK_READING_ENCODING, /* ɡ */
    MK_READING_ENCODING, /* ʣ */
    MK_READING_ENCODING, /* ʤ */
    MK_READING_ENCODING, /* ʥ */
    MK_READING_ENCODING, /* ʦ */
    MK_READING_ENCODING, /* ʧ */
    MK_READING_ENCODING, /* ʨ */
    MK_READING_ENCODING, /* ç */
    MK_READING_ENCODING, /* ṛ */
    MK_READING_ENCODING, /* ’ */
    MK_READING_ENCODING, /* ' */
    MK_READING_ALIAS, /* : */
    MK_READING_ALIAS, /* macron below */
    MK_READING_ALIAS, /* tie bar below */
    MK_READING_ALIAS, /* tˢ */
    MK_READING_ALIAS, /* dᶻ */
    MK_READING_ALIAS, /* pᶠ */
    MK_READING_ALIAS, /* bᵛ */
    MK_READING_ALIAS, /* kˣ */
    MK_READING_ALIAS, /* qᵡ */
    MK_READING_ALIAS, /* ɫ */
    MK_READING_ENCODING, /* ǝ */
    MK_READING_ENCODING, /* ɚ */
    MK_READING_ENCODING, /* ɝ */
    MK_READING_ENCODING, /* ˁ */
    MK_READING_ENCODING, /* ε */
    MK_READING_ALIAS /* ð̞ */
};

/* Fails to compile when the two tables differ in length. */
typedef char mk_source_convention_kinds_match[sizeof(mk_source_convention_kinds) / sizeof(mk_source_convention_kinds[0]) == sizeof(mk_source_conventions) / sizeof(mk_source_conventions[0]) ? 1 : -1];

bool mki_source_convention(
    size_t index,
    const char **written,
    const char **read,
    mk_reading_kind *kind
)
{
    if (index >= sizeof(mk_source_conventions) / sizeof(mk_source_conventions[0])) {
        return false;
    }
    if (written != NULL) {
        *written = mk_source_conventions[index].composed;
    }
    if (read != NULL) {
        *read = mk_source_conventions[index].decomposed;
    }
    if (kind != NULL) {
        *kind = mk_source_convention_kinds[index];
    }
    return true;
}

/* Decompose a token using the compiled table.
 *
 * `source_conventions` also applies the mappings above. Lookup wants them --
 * a source writing "ʧ" means the same segment as one writing "tʃ" -- while the
 * tokenizer must not, because it reports the token as the caller wrote it.
 *
 * Decomposition is driven by this table rather than by full NFD, so lookup
 * never decomposes a letter into a mark it would then misread. The table
 * covers only letters whose combining marks the feature system can interpret,
 * so an unsupported source letter is still rejected rather than silently
 * reinterpreted. */
/* An apostrophe before the first letter marks glottalization, as Americanist
 * practice writes it ("’w"), not ejection, which an apostrophe after the
 * letter marks; it is read as the prefix "ˀ". */
static const char *const mk_leading_apostrophes[] = {"’", "'", "ʼ"};

static mk_status mk_decompose(
    const char *utf8_in,
    int source_conventions,
    char **utf8_out,
    mki_read_trace *trace
)
{
    const char *p = utf8_in;
    char *tmp = NULL;
    size_t len = 0;
    size_t cap = 0;
    mk_status status;
    size_t a;

    *utf8_out = NULL;
    for (a = 0; source_conventions && a < sizeof(mk_leading_apostrophes) / sizeof(mk_leading_apostrophes[0]); a++) {
        size_t n = strlen(mk_leading_apostrophes[a]);

        if (mki_has_prefix(p, mk_leading_apostrophes[a]) && p[n] != '\0') {
            status = mki_append_text(&tmp, &len, &cap, "ˀ");
            if (status != MK_OK) {
                return status;
            }
            if (trace != NULL) {
                trace->leading_apostrophe = true;
            }
            p += n;
            break;
        }
    }
    while (*p != '\0') {
        const mki_decomposition *rule = mk_find_decomposition(p);
        size_t i;

        /* Decompose first, so that a precomposed letter and its canonically
         * equivalent sequence resolve identically. Otherwise "ǎ" would be
         * rejected while the NFD spelling of the same character is accepted,
         * and mk_normalize_grapheme (which returns NFC) would turn accepted
         * input into rejected input. */
        if (rule != NULL && trace != NULL) {
            trace->canonical = true;
        }
        if (rule == NULL && source_conventions) {
            for (i = 0; i < sizeof(mk_source_conventions) / sizeof(mk_source_conventions[0]); i++) {
                if (mki_has_prefix(p, mk_source_conventions[i].composed)) {
                    rule = &mk_source_conventions[i];
                    if (trace != NULL) {
                        if (trace->convention_count < MKI_READ_TRACE_MAX) {
                            trace->conventions[trace->convention_count] = i;
                        }
                        trace->convention_count++;
                    }
                    break;
                }
            }
        }
        if (rule != NULL) {
            status = mki_append_text(&tmp, &len, &cap, rule->decomposed);
            p += strlen(rule->composed);
        } else {
            char one[5];
            size_t n = mki_utf8_step(p);
            memcpy(one, p, n);
            one[n] = '\0';
            status = mki_append_text(&tmp, &len, &cap, one);
            p += n;
        }
        if (status != MK_OK) {
            free(tmp);
            return status;
        }
    }

    if (tmp == NULL) {
        tmp = mki_strdup_internal("");
        if (tmp == NULL) {
            return MK_ERR_OOM;
        }
    }
    /* The marks in canonical order, as the generator stores compiled keys
     * (full NFD). Without this, "ɤ̞̟̃" would miss the row "ɤ̞̟̃", the same
     * sequence up to canonical equivalence, and be synthesized from its
     * diacritics into a different vowel. */
    {
        char *ordered = NULL;

        status = mki_unicode_reorder(tmp, &ordered);
        if (status != MK_OK) {
            free(tmp);
            return status;
        }
        if (trace != NULL && strcmp(tmp, ordered) != 0) {
            trace->canonical = true;
        }
        free(tmp);
        tmp = ordered;
    }
    *utf8_out = tmp;
    return MK_OK;
}

mk_status mki_normalize_input_grapheme(
    const char *utf8_in,
    char **utf8_out
)
{
    if (utf8_in == NULL || utf8_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *utf8_out = NULL;
    return mk_decompose(
        mk_strip_leading_stress(mk_resolve_slash(utf8_in)),
        1,
        utf8_out,
        NULL
    );
}

mk_status mki_normalize_input_grapheme_literal(
    const char *utf8_in,
    char **utf8_out
)
{
    if (utf8_in == NULL || utf8_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *utf8_out = NULL;
    return mk_decompose(
        mk_strip_leading_stress(mk_resolve_slash(utf8_in)),
        0,
        utf8_out,
        NULL
    );
}

mk_status mki_normalize_traced(
    const char *utf8_in,
    bool source_conventions,
    char **utf8_out,
    mki_read_trace *trace
)
{
    const char *unslashed;
    const char *unstressed;

    if (utf8_in == NULL || utf8_out == NULL || trace == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *utf8_out = NULL;
    memset(trace, 0, sizeof(*trace));
    unslashed = mk_resolve_slash(utf8_in);
    unstressed = mk_strip_leading_stress(unslashed);
    trace->slash = unslashed != utf8_in;
    trace->stress = unstressed != unslashed;
    return mk_decompose(unstressed, source_conventions ? 1 : 0, utf8_out, trace);
}

mk_status mk_normalize_grapheme(
    const char *utf8_in,
    char **utf8_out
)
{
    const char *p;
    char *tmp;
    char *out;
    char *composed = NULL;
    size_t len;
    size_t cap;
    mk_status status;

    if (utf8_in == NULL || utf8_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *utf8_out = NULL;

    status = mki_normalize_input_grapheme(utf8_in, &tmp);
    if (status != MK_OK) {
        return status;
    }

    /* The script g is the IPA letter; the source conventions above folded it
     * to ASCII for lookup, and the caller gets it back. */
    out = NULL;
    len = 0;
    cap = 0;
    for (p = tmp; *p != '\0';) {
        if (*p == 'g') {
            status = mki_append_text(&out, &len, &cap, "ɡ");
            p++;
        } else {
            char one[5];
            size_t n = mki_utf8_step(p);
            memcpy(one, p, n);
            one[n] = '\0';
            status = mki_append_text(&out, &len, &cap, one);
            p += n;
        }
        if (status != MK_OK) {
            free(tmp);
            free(out);
            return status;
        }
    }
    free(tmp);

    /* NFC from the compiled tables, in every build. Not an optional system
     * library with a fallback: then the same commit could return `ỹ` composed
     * on one machine and decomposed on another. */
    status = mki_unicode_nfc(out == NULL ? "" : out, &composed);
    free(out);
    if (status != MK_OK) {
        return status;
    }
    *utf8_out = composed;
    return MK_OK;
}

/* ASCII digits 0-5 as superscript Chao digits. Not applied by the tokenizer
 * or the recognizer, because a romanization's ASCII digits number tone
 * categories, not pitch levels (docs/guide/c-api.md); a caller whose corpus
 * writes Chao levels in ASCII applies it explicitly. */
mk_status mk_ascii_chao_digits(const char *utf8_in, char **utf8_out)
{
    static const char *const superscripts[] = {
        "\xe2\x81\xb0", /* ⁰ */
        "\xc2\xb9", /* ¹ */
        "\xc2\xb2", /* ² */
        "\xc2\xb3", /* ³ */
        "\xe2\x81\xb4", /* ⁴ */
        "\xe2\x81\xb5" /* ⁵ */
    };
    char *out = NULL;
    size_t out_len = 0;
    size_t out_cap = 0;
    const char *p;
    mk_status status;

    if (utf8_in == NULL || utf8_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *utf8_out = NULL;
    status = mki_append_text(&out, &out_len, &out_cap, "");
    for (p = utf8_in; status == MK_OK && *p != '\0';) {
        if (*p >= '0' && *p <= '5') {
            status = mki_append_text(&out, &out_len, &out_cap, superscripts[*p - '0']);
            p++;
        } else {
            char one[5];
            size_t n = mki_utf8_step(p);

            memcpy(one, p, n);
            one[n] = '\0';
            status = mki_append_text(&out, &out_len, &out_cap, one);
            p += n;
        }
    }
    if (status != MK_OK) {
        free(out);
        return status;
    }
    *utf8_out = out;
    return MK_OK;
}

mk_status mki_segmentation_nfd(
    const char *utf8_in,
    char **utf8_out
)
{
    char *tmp = NULL;
    mk_status status;

    if (utf8_in == NULL || utf8_out == NULL) {
        return MK_ERR_INVALID_ARGUMENT;
    }
    *utf8_out = NULL;

    /* The same table lookup uses, so the tokenizer and the recognizer agree on
     * which precomposed letters decompose; a separate list here would drift
     * from it. The source conventions are not applied here: a token is
     * reported as the caller wrote it. Full NFD follows, from the compiled
     * Unicode tables. */
    status = mk_decompose(utf8_in, 0, &tmp, NULL);
    if (status != MK_OK) {
        return status;
    }

    {
        char *normalized = NULL;
        status = mki_unicode_nfd(tmp, &normalized);
        free(tmp);
        if (status != MK_OK) {
            return status;
        }
        tmp = normalized;
    }

    if (tmp == NULL) {
        tmp = mki_strdup_internal("");
        if (tmp == NULL) {
            return MK_ERR_OOM;
        }
    }

    *utf8_out = tmp;
    return MK_OK;
}
