"""Reading a grapheme as a segment: features, diacritics, clusters and spellings."""

from __future__ import annotations

import math
from pathlib import Path

import merkmal
import pytest
from conftest import requires_checkout, requires_full_data, requires_native

pytestmark = requires_native


@requires_full_data
def test_native_features_and_validity() -> None:
    # `consonantal`, `obstruent` and `non-continuant` are derived by the
    # generator: the inventory NAME never says them, and without them every
    # manner distinction would cost the same.
    assert merkmal.get_features("p") == frozenset(
        {"bilabial", "consonant", "consonantal", "labial", "non-continuant",
         "obstruent", "stop", "voiceless"}
    )
    assert "syllabic=+" in merkmal.get_features("a", system="phoible")
    assert "aspirated" in merkmal.get_features("pʰ")
    assert "affricate" in merkmal.get_features("t͡ʃ")
    assert "spreadGlottis=+" in merkmal.get_features("bʰ", system="phoible")
    assert merkmal.is_segment("t͡ʃ")
    assert not merkmal.is_segment("not-ipa")
    assert not merkmal.is_segment("<?>", system="descriptive")
    with pytest.raises(merkmal.SourceMarkerError):
        merkmal.get_features("<?>", system="descriptive")


def test_native_descriptive_broadened_source_tokens() -> None:
    positive = [
        "ai",
        "au",
        "ei",
        "aːi",
        "iau",
        "ai³³",
        "aːi³³",
        "ɐu³³",
        "əi³¹",
        "ɛï",
        "ɛï³³",
        "ɛï³¹",
        "ɛï³⁵",
        "ɛï⁴⁵",
        "ɛï⁴⁵³",
        "ᵐb",
        "ⁿd",
        "ⁿdʳ",
        "ɡb",
        "gb",
        "kp",
        "kpʷ",
        "kx",
        "gɣ",
        "kɣ",
        "tʂ",
        "tʂʰ",
        "ŋ̀",
        "m̀",
        "ä",
        "ă",
        "ç",
        "ḭ",
        "ṳ",
        "ṵ",
        "ṵː",
        "ṽ",
        "ñ",
        "ń",
        "ỹ",
        "kw",
        "gw",
        "ŋg",
        "kk",
        "ll",
        "tt",
        "nn",
        "pp",
        # Precomposed tone-marked vowels, read like their canonically
        # equivalent NFD spellings; merkmal.normalize() returns the precomposed
        # form.
        "ě",
        "ǎ",
        "ý",
        "ǐ",
        "ǒ",
        "ǔ",
        # The two most frequent NC sequences in the world's languages, which a
        # two-item blocklist rejected while accepting mp, nt and ŋg.
        "mb",
        "nd",
    ]
    for token in positive:
        assert merkmal.is_segment(token, system="descriptive"), token

    negative = [
        "<?>",
        "<<->>",
        "<<[>>",
        "<<]>>",
        "<<~>>",
        "<</>>",
        "<<.>>",
        "→",
        "+",
        "∼",
        "_",
        "S",
        "T",
        "p³³",
    ]
    for token in negative:
        assert not merkmal.is_segment(token, system="descriptive"), token

    # Bare tone tokens are segments. CLTS writes tone as its own segment, which
    # is how the field's CLDF wordlists spell it; the slash forms resolve
    # because normalization takes the BIPA side of "source/BIPA".
    for token in ["³¹", "³⁵", "⁵⁵", "⁰", "˥˩", "¹/¹", "³/¹"]:
        assert merkmal.is_segment(token, system="descriptive"), token
    assert "tonal-autosegment" in merkmal.get_features("³¹", system="descriptive")
    assert "tone-neutral" in merkmal.get_features("⁰", system="descriptive")
    # Neutral tone is not a pitch level: it must not collapse into one.
    assert merkmal.distance("⁰", "³³", system="descriptive") > 0.0

    # A tone run too long to be a contour, and neutral tone mixed with a pitch
    # level, are recognized shapes with rejected content. The library reports
    # that as a parse error rather than an unknown grapheme, and the difference
    # is the point: it says the token *is* tone and is spelled wrong.
    for token in ["¹²³⁴", "⁰³"]:
        assert not merkmal.is_segment(token, system="descriptive"), token
        with pytest.raises(merkmal.NativeError):
            merkmal.get_features(token, system="descriptive")

    features_ai = merkmal.get_features("ai", system="descriptive")
    assert {
        "vowel",
        "diphthong",
        "n1-open",
        "n2-close",
        "move-height-open-close",
    } <= features_ai
    assert "open" not in features_ai
    assert "close" not in features_ai

    features_long = merkmal.get_features("aːi³³", system="descriptive")
    assert {"diphthong", "n1-long", "tone-present"} <= features_long

    features_tone = merkmal.get_features("əi³¹", system="descriptive")
    assert {"diphthong", "n1-mid", "tone-onset-3", "tone-offset-1"} <= features_tone

    features_precomposed = merkmal.get_features("ɛï³³", system="descriptive")
    assert {
        "vowel",
        "diphthong",
        "n1-open-mid",
        "n2-close",
        "n2-centralized",
    } <= features_precomposed

    features_affricate = merkmal.get_features("kɣ", system="descriptive")
    assert {"consonant", "affricate", "velar"} <= features_affricate
    assert "voiceless" not in features_affricate

    features_labialized = merkmal.get_features("kw", system="descriptive")
    assert {"consonant", "complex", "consonant-cluster"} <= features_labialized
    assert {"n1-velar", "n2-labio-velar"} <= features_labialized

    features_geminate = merkmal.get_features("kk", system="descriptive")
    assert {"consonant", "complex", "consonant-cluster", "geminate"} <= features_geminate

    assert {"consonant", "nasalized"} <= merkmal.get_features("ñ", system="descriptive")
    assert {"vowel", "nasalized"} <= merkmal.get_features("ỹ", system="descriptive")
    assert {"vowel", "creaky"} <= merkmal.get_features("ḭ", system="descriptive")
    assert {"vowel", "breathy"} <= merkmal.get_features("ṳ", system="descriptive")
    assert {"vowel", "creaky"} <= merkmal.get_features("ṵ", system="descriptive")
    assert {"vowel", "creaky", "long"} <= merkmal.get_features("ṵː", system="descriptive")

    features_v_tilde = merkmal.get_features("ṽ", system="descriptive")
    assert {"consonant", "nasalized"} <= features_v_tilde
    assert "vowel" not in features_v_tilde
    assert "voiced" not in features_affricate
    assert "sibilant" not in features_affricate

    features_syllabic = merkmal.get_features("ŋ̀", system="descriptive")
    assert {"syllabic", "tone-onset-2", "tone-offset-2"} <= features_syllabic

    for token in negative:
        with pytest.raises(ValueError):
            merkmal.get_features(token, system="descriptive")


def test_diagnose_says_where_a_grapheme_went_wrong() -> None:
    """Checking transcriptions is the workflow a validated inventory should be
    best at, and there the diagnosis is the product. "Unknown grapheme" does not
    tell an author whether they mistyped a mark, used a convention this library
    does not read, or wrote a sound it genuinely lacks.
    """
    fine = merkmal.diagnose("pʰ")
    assert fine["ok"] and fine["status"] == "ok"
    assert fine["valid_prefix"] == "pʰ" and fine["offending"] == ""

    # The longest prefix that resolves localizes the problem and is usually the
    # repair: `pʰ` is right, the combining mark after it is not.
    bad = merkmal.diagnose("pʰ̳zz")
    assert not bad["ok"]
    assert bad["valid_prefix"] == "pʰ"
    assert bad["offending"] == "̳"

    # The three refusals stay distinguishable, and the prefix points at the
    # right character in each.
    markup = merkmal.diagnose("<?>")
    assert markup["status"] == "source markup, not a sound"
    malformed = merkmal.diagnose("¹²³⁴")
    assert malformed["status"] == "parse error"
    assert malformed["valid_prefix"] == "¹²³"  # a run of three is a contour
    assert malformed["offending"] == "⁴"       # the fourth digit is the problem
    # U+02AD, the bidental percussive: a real IPA symbol no bundled inventory
    # lists, which is what "unknown grapheme" is for.
    unknown = merkmal.diagnose("ʭ")
    assert unknown["status"] == "unknown grapheme"
    assert unknown["valid_prefix"] == ""       # nothing of it resolves


def test_affricates_survive_inside_a_cluster() -> None:
    """`ntʃ` is n + tʃ, not n + t + ʃ.

    The tokenizer and the recognizer both read `tʃ` as one segment; the cluster
    component parser was the one path still splitting by letter.
    """
    components = {
        f.split("-", 1)[0]
        for f in merkmal.get_features("ntʃ")
        if len(f) > 1 and f[0] == "n" and f[1].isdigit()
    }
    assert components == {"n1", "n2"}
    assert {"n2-affricate", "n2-post-alveolar"} <= merkmal.get_features("ntʃ")

    # The lookahead is one unit deep and consults only the inventory and the
    # complex synthesizer. /mb/ and /nd/ are explicit pre-nasalized-stop
    # inventory entries, rather than evidence that the tokenizer inferred a
    # two-segment analysis from the spelling.
    for token in ["mb", "nd"]:
        assert "pre-nasalized" in merkmal.get_features(token)


def test_doubled_spelling_is_its_long_counterpart() -> None:
    """A doubled segment against a single one is scored as its long counterpart.

    Doubling is how Uralic, Austronesian and much African data write length, so
    `aa` is `aː` (distance 0, where 0.13.0 put it where a plain `a` is), and
    `aa` against `a` is `aː` against `a`.
    """
    for system in ("distinctive", "descriptive"):
        d = merkmal.distance
        assert d("aa", "aː", system=system) == 0.0
        assert d("pp", "pː", system=system) == 0.0
        assert d("aa", "a", system=system) == d("aː", "a", system=system)
        assert d("aa", "e", system=system) == d("aː", "e", system=system)
        assert d("aa", "aː", system=system) == d("aː", "aa", system=system)

    # A cluster that is not a geminate still pays the penalty.
    assert merkmal.distance("ai", "aː") > merkmal.distance("aa", "aː")


def test_marks_in_either_order_read_alike() -> None:
    """A listed row that carries a mark is the base of a spelling that begins
    with it, so the order of the marks after it does not matter: `e̞ˑ̟` is
    listed (a mid vowel), and `e̞̟ˑ` is the same segment, not a lowered
    close-mid `e`."""
    for system in ("distinctive", "descriptive"):
        assert merkmal.distance("e̞ˑ̟", "e̞̟ˑ", system=system) == 0.0
        assert merkmal.distance("t̪ʰʲ", "t̪ʲʰ", system=system) == 0.0
        assert not merkmal.is_segment("e̞̞", system=system)


def test_labial_velars_are_one_series() -> None:
    """`ŋm` is the nasal member of the `kp`/`gb` series, not a cluster.

    CLTS (v1.4.1 and v2.3.1) reads `kp` as a cluster; this library departs from that because
    the standard analysis in the Niger-Congo languages that have them is a
    single doubly-articulated segment. `ŋm` was left out of the departure, which
    put it 0.73 from `kp` where `gb` sits at 0.18.
    """
    assert merkmal.get_features("ŋm") == frozenset(
        {"consonant", "bilabial", "velar", "nasal", "voiced"}
        | {"consonantal", "sonorant", "non-continuant", "labial", "dorsal"}
    )
    assert merkmal.distance("gb", "ŋm") < merkmal.distance("kp", "ŋm")
    assert merkmal.distance("kp", "ŋm") < merkmal.distance("kp", "a")
    assert merkmal.distance("kp", "k") < merkmal.distance("kp", "q")
    assert merkmal.distance("kp", "p") < merkmal.distance("kp", "f")
    # Close to both of the things it is articulated as, which is the point.
    assert merkmal.distance("ŋm", "ŋ") < 0.25


def test_voicing_shifts_prenasals_contour_marks_and_half_step_midpoints() -> None:
    for system in ("distinctive", "descriptive"):
        # Devoiced voiced stops and revoiced voiceless stops sit strictly between
        # plain voiced and voiceless counterparts.
        assert 0.0 < merkmal.distance("p", "b̥", system=system) < merkmal.distance(
            "p", "b", system=system
        )
        assert 0.0 < merkmal.distance("b", "b̥", system=system) < merkmal.distance(
            "p", "b", system=system
        )
        assert 0.0 < merkmal.distance("t", "t̬", system=system) < merkmal.distance(
            "t", "d", system=system
        )
        assert 0.0 < merkmal.distance("k", "k̬", system=system) < merkmal.distance(
            "k", "g", system=system
        )
        assert merkmal.distance("p", "p̥", system=system) > 0.0
        assert not merkmal.is_segment("b̥̬", system=system)

        # Superscript nasal prefix modifiers and medial movement.
        for prenasal, homorganic in (
            ("ᵐb", "mb"),
            ("ⁿd", "nd"),
            ("ᵑg", "ŋg"),
            ("ᶮɟ", "ɲɟ"),
            ("ᶯɖ", "ɳɖ"),
        ):
            assert merkmal.distance(prenasal, homorganic, system=system) == 0.0
        assert merkmal.is_segment("ᶰɢ", system=system)
        assert merkmal.system_segment_ipa("aᵑga", system=system) == ["a", "ᵑg", "a"]
        # Only prefix marks move: a length mark stays on its vowel, also when
        # the long vowel is derived rather than a row of the table.
        assert merkmal.system_segment_ipa("taːk", system=system) == ["t", "aː", "k"]
        assert merkmal.system_segment_ipa("kaːⁿda", system=system) == ["k", "aː", "ⁿd", "a"]
        assert merkmal.system_segment_ipa("aʰta", system=system) == ["a", "ʰt", "a"]

        # Two-digit Chao contours interpolate exact half-step midpoints without
        # collapsing with three-digit early/late contours.
        assert "tone-mid-1.5" in merkmal.get_features("a¹²", system=system)
        assert "tone-mid-1.5" in merkmal.get_features("a²¹", system=system)
        assert merkmal.distance("¹²", "¹²²", system=system) > 0.0
        assert merkmal.distance("¹²", "¹¹²", system=system) > 0.0
        assert merkmal.distance("²¹", "²²¹", system=system) > 0.0

        # Combining contour tone marks U+1DC4..U+1DC9 resolve as tonal vowels.
        for mark, expected in (
            ("\u1dc4", {"tone-onset-3", "tone-mid-4", "tone-offset-5"}),
            ("\u1dc5", {"tone-onset-1", "tone-mid-2", "tone-offset-3"}),
            ("\u1dc6", {"tone-onset-3", "tone-mid-2", "tone-offset-1"}),
            ("\u1dc7", {"tone-onset-5", "tone-mid-4", "tone-offset-3"}),
            ("\u1dc8", {"tone-onset-2", "tone-mid-4", "tone-offset-2"}),
            ("\u1dc9", {"tone-onset-4", "tone-mid-2", "tone-offset-4"}),
        ):
            assert expected <= merkmal.get_features("a" + mark, system=system)
    assert merkmal.distance("ŋm", "m") < 0.25


def test_source_markup_is_distinguishable_from_an_unsupported_sound() -> None:
    """`<?>` means the source has a gap, not that merkmal lacks the segment.

    The two have different statuses, so a transcription-QC pass does not report
    a source's known gaps as its own failures (33,275 tokens in the Lexibank
    corpus of bench/corpus/lexibank-segments.tsv).
    """
    for token in ["<?>", "<<->>", "<<ú>>", "+", "_", "#"]:
        assert not merkmal.is_segment(token), token
        with pytest.raises(merkmal.SourceMarkerError):
            merkmal.get_features(token)

    # Still a ValueError, so callers catching that are unaffected.
    assert issubclass(merkmal.SourceMarkerError, ValueError)

    # Deliberately narrow. Dataset-specific noise is not swept in on a guess
    # about what its author meant; it stays an unknown grapheme.
    for token in ["→", "∼", "not-ipa"]:
        with pytest.raises(ValueError) as caught:
            merkmal.get_features(token)
        assert not isinstance(caught.value, merkmal.SourceMarkerError), token


@requires_full_data
def test_source_conventions_cover_clts_lookalikes() -> None:
    """U+01DD TURNED E is a source spelling of schwa, and resolves."""
    assert merkmal.normalize("ǝ") == "ə"
    assert merkmal.distance("ǝ", "ə") == 0.0

    # U+026B maps to "lˠ" for systems that lack it, and does not shadow the
    # row PHOIBLE has. Both at once is the point: the resolver tries the written
    # form against the inventory before applying any convention, so a rule
    # cannot replace a segment a system actually distinguishes.
    assert merkmal.normalize("ɫ") == "lˠ"
    assert merkmal.is_segment("ɫ", system="descriptive")
    assert merkmal.distance("ɫ", "lˠ", system="descriptive") == 0.0
    assert merkmal.distance("ɫ", "lˠ", system="phoible") > 0.0


@requires_full_data
def test_phoible_keeps_inapplicable_and_unknown_apart() -> None:
    """`0` (does not apply) and `?` (unknown) are kept apart, not both `.`."""
    labels = merkmal.vector_labels(system="phoible")
    states = {cell.split("=")[1] for cell in merkmal.get_features("p", system="phoible")}
    assert "." not in states and "0" in states
    vector = merkmal.feature_vector("p", system="phoible")
    assert vector[labels.index("anterior")] == 0.0
    # A diphthong's per-phase contours (`+,-`) are unknown as a single value.
    assert any(math.isnan(v) for v in merkmal.feature_vector("ai", system="phoible"))
    assert "?" in {cell.split("=")[1] for cell in merkmal.get_features("ai", system="phoible")}


def test_precomposed_and_decomposed_spellings_agree() -> None:
    """normalize() returns NFC, so a mismatch here turns working input into
    failing input for anyone doing the documented preprocessing step."""
    import unicodedata

    for grapheme in ("ǎ", "ě", "ǐ", "ǒ", "ǔ", "ý", "á", "à", "ā"):
        assert merkmal.is_segment(grapheme), grapheme
        assert merkmal.is_segment(unicodedata.normalize("NFD", grapheme)), grapheme
        assert merkmal.is_segment(merkmal.normalize(grapheme)), grapheme


def test_contradictory_and_malformed_composition_is_rejected() -> None:
    # Breve plus length mark asserts both ultra-short and long.
    for grapheme in ("ăː", "aˑː", "aːːː"):
        assert not merkmal.is_segment(grapheme), grapheme
        with pytest.raises(merkmal.NativeError):
            merkmal.get_features(grapheme)


def test_a_cluster_with_a_marked_part_keeps_its_components() -> None:
    """A diacritic or tone on one part must not reduce a cluster to that mark."""
    for system in ("distinctive", "descriptive"):
        for a, b in [
            ("ntʰ", "mpʰ"), ("ntʰ", "ŋkʰ"), ("stʰ", "skʰ"), ("stʰ", "ʃpʰ"),
            ("sːt", "rːk"), ("ái", "áu"), ("ái", "úo"), ("pʷpʷ", "mʷmʷ"),
            ("a¹i", "u¹o"),
        ]:
            assert merkmal.distance(a, b, system=system) > 0.0, (system, a, b)
        # The marked cluster scores as its unmarked shape does.
        assert merkmal.distance("ái", "áu", system=system) == merkmal.distance(
            "ai", "au", system=system
        )
        # One tone per syllable, wherever and however often it is written;
        # two different tones are not one syllable's tone.
        assert merkmal.distance("a¹i", "ai¹", system=system) == 0.0
        assert merkmal.distance("a¹i¹", "ai¹", system=system) == 0.0
        assert merkmal.distance("áá", "aá", system=system) == 0.0
        assert not merkmal.is_segment("a¹i⁵", system=system)
        assert not merkmal.is_segment("áà", system=system)
        # A prefix modifier belongs to the base after it.
        assert merkmal.distance("ⁿph", "ⁿth", system=system) > 0.0


def test_cluster_synthesis_defects() -> None:
    # A two-item blocklist rejected the two most frequent NC sequences in the
    # world's languages while accepting mp, nt and ŋg.
    for token in ("mb", "nd", "mp", "nt", "ŋg"):
        assert merkmal.is_segment(token), token
        assert "pre-nasalized" in merkmal.get_features(token), token

    # Prenasalisation needs a following non-nasal obstruent: geminates and the
    # labial-velar nasal are not prenasalised segments.
    for token in ("mm", "nn", "ŋm"):
        assert "pre-nasalized" not in merkmal.get_features(token), token
    assert "geminate" in merkmal.get_features("mm")
    # A doubled vowel is one vowel written twice, not a glide from /a/ to /a/.
    assert "geminate" in merkmal.get_features("aa")


def _one_letter_vowels(system: str) -> list[str]:
    """Every vowel the system's inventory spells with a single code point."""
    inventory = Path(__file__).resolve().parents[2] / "data" / "models" / system / "inventory.tsv"
    vowels = []
    for line in inventory.read_text(encoding="utf-8").splitlines()[1:]:
        grapheme, _, name = line.partition("\t")
        if len(grapheme) == 1 and name.endswith(" vowel"):
            vowels.append(grapheme)
    return vowels


@requires_checkout
@pytest.mark.parametrize("system", ["descriptive", "distinctive"])
def test_every_vowel_letter_can_be_part_of_a_vowel_cluster(system: str) -> None:
    # German ɔʏ̯ and ʏɐ read as ɔɪ̯ and ɪɐ do. The property is a class, not a
    # list of graphemes, so test the class: any
    # one-letter vowel the inventory has must work as either element of a
    # two-vowel cluster and as a non-syllabic offglide.
    vowels = _one_letter_vowels(system)
    assert {"ʏ", "ʮ", "ʯ", "ɿ", "ʅ"} <= set(vowels)
    missing = [
        token
        for first in vowels
        for second in vowels
        for token in (first + second, first + second + "̯")
        if not merkmal.is_segment(token, system=system)
    ]
    assert missing == []


def test_german_front_rounded_diphthongs() -> None:
    for token in ("ɔʏ", "ɔʏ̯", "ʏɐ"):
        assert merkmal.is_segment(token), token
        assert "diphthong" in merkmal.get_features(token), token
    # A closing diphthong with a rounded offglide sits next to its unrounded twin.
    assert merkmal.distance("ɔʏ̯", "ɔɪ̯") < merkmal.distance("ɔʏ̯", "aɪ̯")


@pytest.mark.parametrize("system", merkmal.list_systems())
def test_precomposed_rhotic_vowels_read_as_their_diacritic_spelling(system: str) -> None:
    for letter, spelled in (("ɚ", "ə˞"), ("ɝ", "ɜ˞")):
        assert merkmal.is_segment(letter, system=system), letter
        assert merkmal.get_features(letter, system=system) == merkmal.get_features(
            spelled, system=system
        )
    # The tokenizer reports what the caller wrote.
    assert merkmal.segment_ipa("bɝd") == ["b", "ɝ", "d"]


@requires_checkout
@pytest.mark.parametrize("system", ["descriptive", "distinctive"])
def test_a_place_diacritic_replaces_the_base_place(system: str) -> None:
    # A place diacritic replaces the base's place rather than adding a second
    # point on the coronal scale, so stacks the inventory does not list read
    # as dental too.
    for token in ("ɹ̪", "d̪̤", "n̪̊", "n̪̊ʰ", "t̪ʲʰ", "t̪ˠʰ", "ɾ̪"):
        features = merkmal.get_features(token, system=system)
        assert "dental" in features, token
        assert "alveolar" not in features, token
        assert {"anterior", "distributed"} <= features, token
        assert "non-distributed" not in features, token

    # Synthesis must agree with the inventory wherever both can answer. Ring
    # above and ring below are the same diacritic, and no row spells dental
    # plus ring above, so each such spelling of a row goes through synthesis.
    inventory = Path(__file__).resolve().parents[2] / "data" / "models" / system / "inventory.tsv"
    checked = 0
    for line in inventory.read_text(encoding="utf-8").splitlines()[1:]:
        row = line.partition("\t")[0]
        if "̪̥" not in row:
            continue
        respelled = row.replace("̪̥", "̪̊")
        assert merkmal.get_features(respelled, system=system) == merkmal.get_features(
            row, system=system
        ), row
        checked += 1
    assert checked >= 5

    # A base with no coronal place keeps the additive reading: p̪ is labiodental.
    assert "labio-dental" in merkmal.get_features("p̪", system=system)


@pytest.mark.parametrize("token", ["s̪̩̯", "ts̪̻̺", "a̟̠", "e̝̞", "ɔ̹̜", "e̘̙"])
def test_contradictory_diacritics_are_refused(token: str) -> None:
    # Opposite values of one property are a contradiction, not a combination.
    assert not merkmal.is_segment(token, system="distinctive")


@pytest.mark.parametrize("system", ["descriptive", "distinctive"])
def test_a_tie_bar_reaches_the_complex_segment_synthesizer(system: str) -> None:
    # The inventory lookup stripped tie bars and the synthesizer did not, so
    # `tʂ` read and `t͡ʂ` did not.
    for tied in ("t͡ʂ", "d͡ʐ", "k͡p", "ɡ͡b", "t͡ʂʰ"):
        untied = tied.replace("͡", "")
        assert merkmal.get_features(tied, system=system) == merkmal.get_features(
            untied, system=system
        ), tied


@pytest.mark.parametrize(
    ("written", "canonical"),
    [("aˁ", "aˤ"), ("xˁ", "xˤ"), ("aːˁ", "aːˤ"), ("ε", "ɛ"), ("εː", "ɛː")],
)
def test_lookalike_spellings_read_as_the_ipa_letter(written: str, canonical: str) -> None:
    assert merkmal.get_features(written) == merkmal.get_features(canonical)


def test_a_mark_repeated_on_one_letter_is_refused() -> None:
    # A mark written twice on one letter adds nothing, so the label is refused
    # rather than read as the label with the mark once. PHOIBLE is not in the
    # cc-by profile.
    systems = [s for s in ("distinctive", "descriptive", "phoible") if s in merkmal.list_systems()]
    for system in systems:
        for grapheme in (
            "tʰʰ",  # tʰʰ
            "tʰʷʰ",  # tʰʷʰ: the repeat need not be adjacent
            "ã̃",  # ã̃
            "ⁿⁿt",  # ⁿⁿt
            "á́",  # á́
        ):
            with pytest.raises(merkmal.ParseError):
                merkmal.get_features(grapheme, system=system)
    # The same mark on two letters marks each of them, and the length mark
    # may be doubled.
    for grapheme in ("t̥ʃ̥", "kʷkʷ", "ʰkʰ", "aːː"):
        assert merkmal.get_features(grapheme, system="distinctive")


def test_mark_order_does_not_change_a_lookup() -> None:
    # Canonically equivalent spellings are one segment. Compiled keys are in
    # canonical order and the lookup reorders the query's marks to match, so
    # "ɤ̞̟̃" with its marks written in another order finds its row instead of
    # being synthesized from the diacritics as a different vowel.
    listed = "ɤ̞̟̃"
    reordered = "ɤ̞̟̃"
    assert merkmal.get_features(reordered) == merkmal.get_features(listed)
    assert merkmal.distance(reordered, listed) == 0.0


def test_glides_are_vocoids_in_the_default_system() -> None:
    # distinctive keeps the vowel/consonant major class, which alignment relies
    # on, and has a glide dimension besides, so /w/ is nearer /u/ than /b/.
    assert merkmal.distance("w", "u") < merkmal.distance("w", "b")
    assert merkmal.distance("j", "i") < merkmal.distance("j", "d")


def test_the_nucleus_is_the_most_sonorous_part() -> None:
    # The nucleus is chosen by sonority, not position, so a rising diphthong is
    # nearer its nucleus than its glide.
    for system in ("distinctive", "descriptive"):
        for cluster, nucleus, glide in (("ia", "a", "i"), ("ua", "a", "u"), ("ai", "a", "i")):
            to_nucleus = merkmal.distance(cluster, nucleus, system=system)
            assert to_nucleus < merkmal.distance(cluster, glide, system=system)


def test_trills_are_not_approximants() -> None:
    # Once continuant read the derived label, which a trill carries, nothing in
    # distinctive separated r from ɹ.
    for trill, approximant in (("r", "ɹ"), ("ʙ", "β̞"), ("ʀ", "ʁ̞")):
        assert merkmal.distance(trill, approximant) > 0.0


@requires_full_data
def test_valued_systems_read_marks_as_their_tables_do() -> None:
    # A mark the system has no learned effect for is refused, not ignored:
    # pbase-jfh read p-aspirated as p, PHOIBLE read t-unreleased as t.
    with pytest.raises(NotImplementedError):
        merkmal.distance("t", "t̚", system="phoible")
    # Learned marks still distinguish: aspiration, ejection, labialization.
    for system in ("phoible", "pbase-spe"):
        for base, marked in (("p", "pʰ"), ("k", "kʼ"), ("t", "tʷ")):
            assert merkmal.distance(base, marked, system=system) > 0.0
    # PHOIBLE's tone rows carry tone=+ and nothing else, so two of them cannot
    # be told apart and are not compared; a tone row against a segment is
    # cross-tier.
    with pytest.raises(NotImplementedError):
        merkmal.distance("˥", "˩", system="phoible")
    assert merkmal.distance_with_coverage("˥", "a", system="phoible").comparability == (
        "cross-tier"
    )
    # PHOIBLE spells prenasalized stops with a full nasal letter; the
    # modifier-letter spelling reads as that row, with the homorganic nasal.
    assert merkmal.distance("ⁿd", "nd", system="phoible") == 0.0
    assert merkmal.distance("ⁿb", "mb", system="phoible") == 0.0
    assert merkmal.distance("ⁿg", "ŋg", system="phoible") == 0.0
    # Length is under Length in every system, so ignore-length drops it.
    for system in ("phoible", "pbase-spe"):
        assert merkmal.distance("a", "aː", system=system, node_weights="ignore-length") == 0.0


@requires_full_data
def test_pbase_cell_codes_are_read_as_pbase_defines_them() -> None:
    # UFT's x and o (a node present or absent) are a contrast, not one
    # midpoint.
    vowel = merkmal.get_features("a", system="pbase-uftc")
    consonant = merkmal.get_features("p", system="pbase-uftc")
    assert "vocalic=+" in vowel and "vocalic=-" in consonant
    # n (does not apply) is 0, which is not compared, rather than a value
    # halfway between + and -.
    assert "lateral=0" in merkmal.get_features("p", system="pbase-spe")


def test_the_palatal_fricative_is_not_a_sibilant() -> None:
    # CLTS (v1.4.1 and v2.3.1) names ç "voiceless palatal sibilant fricative", but not its
    # voiced partner ʝ, so the voicing pair cost twice the velar one.
    for system in ("distinctive", "descriptive"):
        assert "sibilant" not in merkmal.get_features("ç", system=system)
        assert math.isclose(
            merkmal.distance("ç", "ʝ", system=system), merkmal.distance("x", "ɣ", system=system)
        )


@requires_full_data
def test_is_segment_stays_total_on_valued_unsupported_marks() -> None:
    # Valued systems refuse tone and diacritics whose effect they cannot learn
    # with MK_ERR_UNSUPPORTED_MODEL; is_segment must return False rather than
    # raising NotImplementedError.
    assert not merkmal.is_segment("pˀ", system="pbase-spe")
    assert not merkmal.is_segment("kˀ", system="pbase-spe")
    assert not merkmal.is_segment("a⁵⁵", system="phoible")
    assert not merkmal.is_segment("³¹", system="phoible")
    assert merkmal.is_segment("tʰ", system="phoible")


@pytest.mark.parametrize("system", ["distinctive", "descriptive"])
def test_vowels_are_voiced_unless_devoiced(system: str) -> None:
    features = set(merkmal.get_features("a", system=system))
    assert "voiced" in features
    devoiced = set(merkmal.get_features("ḁ", system=system))
    assert "voiced" not in devoiced


def test_lateral_approximants_are_consonantal() -> None:
    # A glide is a non-lateral approximant at a glide place; ʎ and ʟ are
    # laterals, consonantal as l is.
    for token in ("ʎ", "ʟ", "ʎ̻ː"):
        features = merkmal.get_features(token, system="descriptive")
        assert "consonantal" in features and "vocoid" not in features, token
    assert "vocoid" in merkmal.get_features("j", system="descriptive")


def test_notations_read_as_clts_reads_them() -> None:
    # The macron below is retraction, the tie bar below is dropped, and a
    # superscript release letter after the first letter writes an affricate,
    # as CLTS 2.3.1 reads them; after any other consonant, ˢ is a sibilant
    # release.
    for written, canonical in (("a̱", "a̠"), ("ɔ̱ː", "ɔ̠ː"), ("a͜i", "ai"), ("t͜s", "ts"),
                               ("tˢ", "ts"), ("dᶻ", "dz"), ("pᶠʰ", "pfʰ"), ("bᵛ", "bv")):
        assert merkmal.get_features(written) == merkmal.get_features(canonical), written
    assert "with-sibilant-release" in merkmal.get_features("pˢ")


def test_a_leading_apostrophe_is_glottalization() -> None:
    # After the letter an apostrophe is ejection; before it, glottalization.
    assert merkmal.get_features("’w") == merkmal.get_features("ˀw")
    assert "ejective" in merkmal.get_features("t’")
