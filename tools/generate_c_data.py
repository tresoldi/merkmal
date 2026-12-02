#!/usr/bin/env python3
"""Generate the built-in C data tables from the data files.

Writes src/generated/builtin_data.c from data/models/, data/geometries/ and
data/diacritics/; `--profile cc-by` writes src/generated/cc-by/builtin_data.c
instead. The output is committed and checked by tools/check_generated_data.py.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import re
import unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


CATEGORICAL_SYSTEMS = [
    "descriptive",
    "distinctive",
]

VALUED_SYSTEMS = [
    "pbase-hc",
    "pbase-jfh",
    "pbase-spe",
    "pbase-uftc",
    "phoible",
]

FEATURE_ALIASES = {
    "plosive": "stop",
}

# Name words that stand for more than one feature. CLTS v2 writes a whistled
# sibilant's airstream as "whistled-sibilant" where a plain one says
# "sibilant"; merkmal reads it as a sibilant that is also whistled (the
# geometry's `whistled` leaf), so that ʃ̫ differs from ʃ by whistling alone.
FEATURE_EXPANSIONS = {
    "whistled-sibilant": ("sibilant", "whistled"),
}

NON_PULMONIC_FEATURES = frozenset({"click", "nasal-click", "implosive"})

IPA_INPUT_MAP = {
    "ɡ": "g",
    "'": "ʼ",
    "’": "ʼ",
}

LIGATURE_EXPANSIONS = {
    "ʣ": "dz",
    "ʤ": "dʒ",
    "ʥ": "dʑ",
    "ʦ": "ts",
    "ʧ": "tʃ",
    "ʨ": "tɕ",
}

ASCII_TO_IPA = {
    ":": "ː",
}

STRESS_MARKS = frozenset({"ˈ", "ˌ"})

BUILTIN_DATA_H = ROOT / "src" / "generated" / "builtin_data.h"

# Data profiles: which built-in systems a build carries, chosen by the license
# each system's provenance manifest declares rather than by name, so that a
# relicensed or added system lands in the right profile without an edit here.
# `full` carries everything. `cc-by` carries only tables under terms with no
# share-alike or non-commercial clause, for users who cannot accept those.
PROFILE_LICENSES = {
    "full": None,
    "cc-by": frozenset({"CC-BY-4.0", "MIT"}),
}
PROFILE_OUTPUTS = {
    "full": ROOT / "src" / "generated" / "builtin_data.c",
    "cc-by": ROOT / "src" / "generated" / "cc-by" / "builtin_data.c",
}


def system_license(name: str) -> str:
    manifest = json.loads((ROOT / "data" / "models" / name / "provenance.json").read_text(encoding="utf-8"))
    return str(manifest["license_spdx"])


def profile_systems(profile: str, names: list[str]) -> list[str]:
    allowed = PROFILE_LICENSES[profile]
    return [name for name in names if allowed is None or system_license(name) in allowed]


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def model_metadata(name: str) -> tuple[str, str]:
    """Identity of every data input which generated one built-in model.

    File names delimit their bytes so two differently partitioned input sets
    cannot hash alike. Provenance is intentionally excluded: correcting a
    citation must not change a segment-distance result.
    """
    directory = ROOT / "data" / "models" / name
    digest = hashlib.sha256()
    for path in sorted(directory.iterdir()):
        if not path.is_file() or path.name == "provenance.json":
            continue
        digest.update(path.name.encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    raw = json.loads((directory / "model.json").read_text(encoding="utf-8"))
    return str(raw["version"]), digest.hexdigest()


def parse_header_structs() -> dict[str, list[str]]:
    """Field names of every struct in builtin_data.h, in declaration order.

    The header is the shape; this file only fills it in. Reading the fields
    rather than restating them is what lets c_struct below refuse an
    initializer that has drifted from the type it is initializing.
    """
    text = BUILTIN_DATA_H.read_text(encoding="utf-8")
    # Comments would otherwise contribute stray identifiers to the field list.
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    structs: dict[str, list[str]] = {}
    for match in re.finditer(
        r"typedef\s+struct\s+(\w+)\s*\{(.*?)\}\s*\1\s*;", text, re.DOTALL
    ):
        name, body = match.group(1), match.group(2)
        fields: list[str] = []
        for member in body.split(";"):
            member = member.strip()
            if not member:
                continue
            # The declarator's identifier: last word, minus any array bound.
            field = re.sub(r"\[.*$", "", member.split()[-1]).lstrip("*")
            if field:
                fields.append(field)
        structs[name] = fields
    return structs


HEADER_STRUCTS = parse_header_structs()


def c_struct(struct: str, values: dict[str, str]) -> str:
    """One designated initializer, checked against the header's field list.

    Designated rather than positional, because a positional initializer
    depends on field order: mki_builtin_system's `entry_graphemes` and
    `entry_feature_at` are both `const unsigned int *` and adjacent, so
    transposing them in the struct or in the emitter would compile without
    warning and return the wrong row.

    Designated initializers have the opposite weakness:
    -Wmissing-field-initializers does not fire for them, so a field added to
    the header would be zero-filled without warning. The emitter is therefore
    checked against the header here, and a mismatch in either direction stops
    the generator, since the compiler cannot detect it.
    """
    fields = HEADER_STRUCTS.get(struct)
    if fields is None:
        raise SystemExit(f"{BUILTIN_DATA_H}: no struct {struct}")
    unknown = sorted(set(values) - set(fields))
    if unknown:
        raise SystemExit(
            f"{struct}: {', '.join(unknown)} is not a field of the struct in "
            f"{BUILTIN_DATA_H.name}"
        )
    missing = [field for field in fields if field not in values]
    if missing:
        raise SystemExit(
            f"{struct}: {', '.join(missing)} left unset. The header declares it, "
            f"so this generator has to say what goes in it; a designated "
            f"initializer would zero-fill it without a warning."
        )
    body = ", ".join(f".{field} = {values[field]}" for field in fields)
    return f"{{{body}}}"


def read_header_constant(name: str) -> int:
    """Read a #define from builtin_data.h rather than restating its value.

    A restated copy could be changed alone. For MKI_MAX_ENTRY_FEATURES, a
    larger value here than in the header would emit rows wider than the
    pointer array the resolver reserves in every mki_resolution, a stack
    overflow that no test would detect.
    """
    match = re.search(
        rf"^#define\s+{re.escape(name)}\s+(\d+)\s*$",
        BUILTIN_DATA_H.read_text(encoding="utf-8"),
        re.MULTILINE,
    )
    if match is None:
        raise SystemExit(f"{BUILTIN_DATA_H}: no #define for {name}")
    return int(match.group(1))


# The resolver reserves this many pointer slots inside every mki_resolution, so
# raising it costs stack on every lookup. The header is the one place it is set.
MAX_ENTRY_FEATURES = read_header_constant("MKI_MAX_ENTRY_FEATURES")


def c_string(value: str) -> str:
    escaped = (
        value.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
        .replace("\r", "\\r")
        .replace("\t", "\\t")
    )
    return f'"{escaped}"'


# Bytes per pool chunk. C99 only requires a compiler to support string literals
# of 4095 characters, and adjacent literals concatenate into one, so the pool is
# cut into chunks below that limit rather than emitted as a single array. A
# power of two keeps the offset split to a shift and a mask.
POOL_CHUNK_BITS = 11
POOL_CHUNK = 1 << POOL_CHUNK_BITS


class StringPool:
    """Every distinct grapheme and feature label, stored once.

    The tables hold byte offsets into this pool rather than a `const char *`
    per slot: a pointer per slot would cost eight bytes and a relocation each
    on a 64-bit target, for far more slots than there are distinct strings,
    while the pool needs one relocation per chunk and none per string.

    A string never straddles a chunk: when one will not fit in what is left,
    the chunk is padded with NULs and the string starts the next. That keeps
    the offset arithmetic to `chunk[offset >> BITS] + (offset & MASK)`, with no
    search and no per-string bookkeeping.
    """

    def __init__(self) -> None:
        self.offsets: dict[str, int] = {}
        self.chunks: list[bytearray] = [bytearray()]

    def add(self, value: str) -> int:
        known = self.offsets.get(value)
        if known is not None:
            return known
        # Byte offsets, because C indexes the array in bytes and these strings
        # are UTF-8. Character offsets would place every non-ASCII grapheme at
        # the wrong index.
        encoded = value.encode("utf-8") + b"\0"
        if len(encoded) > POOL_CHUNK:
            raise SystemExit(
                f"pool entry {value!r} is {len(encoded)} bytes, over the "
                f"{POOL_CHUNK}-byte chunk size"
            )
        if len(self.chunks[-1]) + len(encoded) > POOL_CHUNK:
            self.chunks[-1].extend(b"\0" * (POOL_CHUNK - len(self.chunks[-1])))
            self.chunks.append(bytearray())
        offset = (len(self.chunks) - 1) * POOL_CHUNK + len(self.chunks[-1])
        self.chunks[-1].extend(encoded)
        self.offsets[value] = offset
        return offset

    def emit(self, symbol: str) -> str:
        by_offset = sorted(self.offsets.items(), key=lambda item: item[1])
        lines: list[str] = []
        for index in range(len(self.chunks)):
            base = index * POOL_CHUNK
            end = base + POOL_CHUNK
            lines.append(f"static const char {symbol}_{index}[] =")
            wrote = False
            for value, offset in by_offset:
                if base <= offset < end:
                    # The terminator is its own literal so that a value ending
                    # in a digit cannot turn "\0" into a longer octal escape.
                    lines.append(f'    {c_string(value)} "\\0"')
                    wrote = True
            if not wrote:
                lines.append('    ""')
            lines.append(";")
            lines.append("")
        lines.append(f"static const char *const {symbol}_chunks[] = {{")
        for index in range(len(self.chunks)):
            lines.append(f"    {symbol}_{index},")
        lines.append("};")
        lines.append("")
        return "\n".join(lines)


def emit_uint_array(symbol: str, ctype: str, values: list[int], per_line: int = 16) -> str:
    lines = [f"static const {ctype} {symbol}[] = {{"]
    for start in range(0, len(values), per_line):
        chunk = ", ".join(str(v) for v in values[start:start + per_line])
        lines.append(f"    {chunk},")
    if not values:
        lines.append("    0,")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def c_ident(value: str) -> str:
    ident = re.sub(r"[^0-9A-Za-z_]", "_", value)
    ident = re.sub(r"_+", "_", ident).strip("_")
    if not ident or ident[0].isdigit():
        ident = f"_{ident}"
    return ident.lower()


def read_tsv(path: Path) -> tuple[list[str], list[list[str]]]:
    with path.open(encoding="utf-8", newline="") as handle:
        reader = csv.reader(handle, delimiter="\t")
        header = next(reader)
        rows = list(reader)
    return header, rows


def resolve_slash(grapheme: str) -> str:
    if "/" in grapheme:
        post = grapheme.rsplit("/", 1)[1]
        if post:
            return post
    return grapheme


def normalize_input_grapheme(grapheme: str) -> str:
    grapheme = resolve_slash(grapheme)
    while grapheme[:1] in STRESS_MARKS:
        grapheme = grapheme[1:]
    normalized = unicodedata.normalize("NFD", grapheme)
    out: list[str] = []
    for char in normalized:
        if char in LIGATURE_EXPANSIONS:
            out.append(LIGATURE_EXPANSIONS[char])
        elif char in ASCII_TO_IPA:
            out.append(ASCII_TO_IPA[char])
        else:
            out.append(IPA_INPUT_MAP.get(char, char))
    return "".join(out)


def parse_sound_name(
    name: str,
    feature_categories: dict[str, str],
    filter_categories: bool,
) -> frozenset[str]:
    features: set[str] = set()
    for word in name.split():
        value = word.lower().strip().replace("_", "-")
        value = FEATURE_ALIASES.get(value, value)
        for part in FEATURE_EXPANSIONS.get(value, (value,)):
            if part and (not filter_categories or part in feature_categories):
                features.add(part)
    return frozenset(features)


# Major-class and coronal features derived from manner and place. The
# inventory NAME strings ("voiceless velar stop consonant") never say
# "obstruent", "continuant", "anterior" or "consonantal", so without these
# derivations the geometry leaves for those features would never be reached,
# and every manner distinction would reduce to a single Manner group mismatch
# (/p/~/f/, /p/~/r/ and /k/~/ʔ/ would cost the same). The derivations are the
# ones data/models/distinctive/model.json states in its scalar_dimensions.
# src/classes.c applies the same derivation to feature sets built at run time;
# the two must stay equal (python/tests check it on every compiled row).
SONORANT_MANNERS = frozenset({"nasal", "lateral", "approximant", "trill", "tap", "vowel"})
OBSTRUENT_MANNERS = frozenset({"stop", "fricative", "affricate", "click", "implosive"})
CONTINUANT_MANNERS = frozenset({"fricative", "approximant", "trill", "vowel"})
NON_CONTINUANT_MANNERS = frozenset({"stop", "affricate", "nasal", "implosive", "click"})

ANTERIOR_PLACES = frozenset({"linguolabial", "dental", "alveolar"})
NON_ANTERIOR_PLACES = frozenset({"post-alveolar", "retroflex", "alveolo-palatal"})
DISTRIBUTED_PLACES = frozenset({"dental", "post-alveolar", "alveolo-palatal", "linguolabial"})
NON_DISTRIBUTED_PLACES = frozenset({"alveolar", "retroflex"})

# Articulator features. Each place scale is defined only for its own
# articulator, so without these a labial and a dorsal share no place dimension
# and /b/ and /g/ would be at distance zero. These are the privative
# articulator nodes of feature geometry; they carry the difference between
# articulators, which the ordered scales, measuring gradience within one
# articulator, cannot.
ARTICULATORS = {
    "labial": frozenset(
        {"bilabial", "labio-dental", "labial", "labio-palatal", "labio-velar"}
    ),
    "coronal": frozenset(
        {"linguolabial", "dental", "alveolar", "post-alveolar", "retroflex",
         "alveolo-palatal"}
    ),
    "dorsal": frozenset(
        {"palatal", "palatal-velar", "velar", "uvular", "labio-palatal", "labio-velar"}
    ),
    "guttural": frozenset({"pharyngeal", "epiglottal", "glottal"}),
}

# Vocoids ([-consonantal]): vowels and the approximants at these four places
# (the glides). Without this class, /w/ would be as far from /u/ as a glottal
# stop is from /a/, although w~u and j~i alternations are frequent in sound
# change.
GLIDE_PLACES = frozenset({"palatal", "labio-palatal", "labio-velar", "velar"})

# The vowel of each glide: its height, backness and rounding. CLTS describes a
# glide as an approximant consonant with no vowel values, so the vowel scales
# could not see that j and i agree, and j was further from i (and from i̯) than
# i is from a. A lateral approximant (ʎ, ʟ) is not a glide and takes none.
GLIDE_VOWELS = {
    "palatal": ("close", "front", "unrounded"),
    "labio-palatal": ("close", "front", "rounded"),
    "labio-velar": ("close", "back", "rounded"),
    "velar": ("close", "back", "unrounded"),
}
VOICING = frozenset({"voiced", "voiceless", "devoiced", "revoiced"})


def normalize_voice_shift(features: frozenset[str]) -> frozenset[str]:
    """Resolve conflicting baseline voicing when a voice-shift mark is present.

    CLTS spells `d̪̥` as "devoiced voiced dental stop consonant" and `k̬` as
    "revoiced voiced velar stop consonant". Leaving both `voiced` and `devoiced`
    on `d̪̥` makes it agree with `d̪` on `voice` and disagree with `t̪` on both
    `voice` and `voice_shift`, putting `d̪̥` further from `t̪` than plain `d̪`
    is. Clearing the overridden baseline pole places shifted segments between
    full voicing and full voicelessness while preserving redundant shifts such
    as `p̥` (`voiceless` + `devoiced`) and devoiced vowels (`e̞̥`).
    """
    result = set(features)
    if "devoiced" in result:
        result.discard("voiced")
    if "revoiced" in result:
        result.discard("voiced")
        result.discard("voiceless")
    return frozenset(result)


def derive_class_features(features: frozenset[str]) -> frozenset[str]:
    added: set[str] = set()

    if "vowel" in features or ("approximant" in features and features & GLIDE_PLACES):
        added.add("vocoid")
    else:
        added.add("consonantal")

    # A glide takes the values of its vowel (GLIDE_VOWELS), and a vowel is
    # voiced unless its voicing is marked: CLTS names voicing only for
    # consonants, so a vowel had no value against a glide's "voiced".
    if "approximant" in features and "lateral" not in features:
        for place, values in GLIDE_VOWELS.items():
            if place in features:
                added.update(values)
                break
    if "vowel" in features and not features & VOICING:
        added.add("voiced")
    # A vowel is a tongue-body articulation, dorsal as in classic feature
    # geometry (Sagey 1986). Without it a glide, dorsal from its place, kept an
    # articulator difference from its own vowel. Vowels share it, so it moves no
    # vowel-to-vowel distance; it puts vowels nearer dorsal consonants.
    if "vowel" in features:
        added.add("dorsal")

    # A lateral fricative, affricate or click is an obstruent (ɬ, ɮ, tɬ, ǁ), so
    # the obstruent manners are tested first; a nasal makes a segment sonorant.
    if features & OBSTRUENT_MANNERS and "nasal" not in features:
        added.add("obstruent")
    elif features & SONORANT_MANNERS:
        added.add("sonorant")

    if features & CONTINUANT_MANNERS:
        added.add("continuant")
    elif features & NON_CONTINUANT_MANNERS:
        added.add("non-continuant")

    if features & ANTERIOR_PLACES:
        added.add("anterior")
    elif features & NON_ANTERIOR_PLACES:
        added.add("non-anterior")

    if features & DISTRIBUTED_PLACES:
        added.add("distributed")
    elif features & NON_DISTRIBUTED_PLACES:
        added.add("non-distributed")

    for articulator, places in ARTICULATORS.items():
        if features & places:
            added.add(articulator)

    return features | added


def check_ordinal_consistency(
    grapheme: str, features: frozenset[str], geometry: dict[str, object]
) -> None:
    """Stop the generator if a segment has two levels on one ordered scale.

    The diacritic composer can otherwise produce a contradiction such as a
    vowel that is both `ultra-short` and `long` (breve plus length mark).
    """
    for scale in geometry.get("ordinal_scales", []):
        present = sorted(features & frozenset(str(x) for x in scale["levels"]))
        if len(present) > 1:
            raise SystemExit(
                f"{grapheme!r} carries {present} on the ordered scale "
                f"{scale['name']!r}; a segment has one value on a scale"
            )


def enrich_click_features(features: frozenset[str]) -> frozenset[str]:
    if not (features & NON_PULMONIC_FEATURES):
        return features
    added = {"non-pulmonic"}
    if "click" in features or "nasal-click" in features:
        # A click has two closures. The name gives the anterior one, which is
        # its place; the rear closure defines the airstream and gets its own
        # feature. Not plain "velar": the rear closure would then compete as a
        # place, and /ǃ/, both alveolar and velar, would be equidistant from
        # /k/ and /t/.
        added.add("dorsal-closure")
    return features | added


def geometry_node_depth(tree: dict[str, object], name: str, depth: int = 1) -> int | None:
    if tree.get("name") == name:
        return depth
    for child in tree.get("children", []):
        if "children" in child:
            found = geometry_node_depth(child, name, depth + 1)
            if found is not None:
                return found
    return None


def geometry_leaves(
    tree: dict[str, object], depth: int = 1
) -> list[tuple[str, str, str, int, str, float | None]]:
    result: list[tuple[str, str, str, int, str, float | None]] = []
    parent = str(tree["name"])
    for child in tree.get("children", []):
        if "children" in child:
            result.extend(geometry_leaves(child, depth + 1))
        else:
            # A leaf may override the default 1/depth weight. Depth is a
            # stipulation about how much a difference costs, and not always an
            # apt one: major class sits at the root but should not outweigh
            # every other segmental property combined.
            weight = child.get("weight")
            result.append(
                (
                    str(child["name"]),
                    str(child.get("positive", "")),
                    str(child.get("negative", "")),
                    depth,
                    parent,
                    None if weight is None else float(weight),
                )
            )
    return result


def geometry_feature_paths(
    tree: dict[str, object],
    ancestors: tuple[str, ...] = (),
    seen: set[str] | None = None,
) -> list[tuple[str, list[str]]]:
    if seen is None:
        seen = set()
    current = (*ancestors, str(tree["name"]))
    result: list[tuple[str, list[str]]] = []
    for child in tree.get("children", []):
        if "children" in child:
            result.extend(geometry_feature_paths(child, current, seen))
        else:
            leaf_name = str(child["name"])
            for value in (leaf_name, str(child.get("positive", "")), str(child.get("negative", ""))):
                if value and value not in seen:
                    seen.add(value)
                    result.append((value, [*current, leaf_name, value]))
    return result


def geometry_node_depths(tree: dict[str, object], depth: int = 1) -> list[tuple[str, int]]:
    result = [(str(tree["name"]), depth)]
    for child in tree.get("children", []):
        if "children" in child:
            result.extend(geometry_node_depths(child, depth + 1))
    return result


def geometry_node_parents(tree: dict[str, object], parent: str = "") -> list[tuple[str, str]]:
    result = [(str(tree["name"]), parent)]
    for child in tree.get("children", []):
        if "children" in child:
            result.extend(geometry_node_parents(child, str(tree["name"])))
    return result


def load_geometry() -> dict[str, object]:
    return json.loads((ROOT / "data" / "geometries" / "clements-hume.json").read_text(encoding="utf-8"))


def load_diacritics() -> dict[str, object]:
    return json.loads((ROOT / "data" / "diacritics" / "ipa-clts.json").read_text(encoding="utf-8"))


def load_categorical(name: str, geometry: dict[str, object]) -> tuple[str, list[tuple[str, list[str]]], list[tuple[str, str]], list[float], list[dict[str, object]]]:
    model_dir = ROOT / "data" / "models" / name
    raw = json.loads((model_dir / "model.json").read_text(encoding="utf-8"))
    _, inventory_rows = read_tsv(model_dir / "inventory.tsv")
    feature_categories: dict[str, str] = {}
    features_path = model_dir / "features.tsv"
    if features_path.exists():
        _, feature_rows = read_tsv(features_path)
        feature_categories = {
            row[0]: row[1]
            for row in feature_rows
            if len(row) >= 2
        }
    entries: dict[str, list[str]] = {}
    filter_categories = raw.get("feature_extraction", "") == "filtered"
    for row in inventory_rows:
        if len(row) < 2:
            continue
        grapheme, sound_name = row[0], row[1]
        features = parse_sound_name(
            sound_name,
            feature_categories=feature_categories,
            filter_categories=filter_categories,
        )
        if features:
            enriched = derive_class_features(
                enrich_click_features(normalize_voice_shift(features))
            )
            check_ordinal_consistency(grapheme, enriched, geometry)
            entries[normalize_input_grapheme(grapheme)] = sorted(enriched)
    scalar_dimensions = []
    tree = geometry["tree"]
    leaves = {
        name: (parent, 1.0 / depth if explicit is None else float(explicit))
        for name, _pos, _neg, depth, parent, explicit in geometry_leaves(tree)
    }
    for dim in raw.get("scalar_dimensions", []):
        # A dimension that measures what a geometry leaf measures names that
        # leaf and takes its weight, so that the scalar and geometry scorers
        # price the same difference alike. A dimension with no counterpart in
        # the geometry declares its weight. Nothing is inferred from names or
        # depths: a dimension with neither is an error.
        leaf = dim.get("geometry_leaf")
        if leaf is not None:
            if leaf not in leaves:
                raise SystemExit(f"{name}: dimension {dim['name']!r} names unknown leaf {leaf!r}")
            parent, weight = leaves[leaf]
            if parent != dim["geometry_node"]:
                raise SystemExit(
                    f"{name}: dimension {dim['name']!r} is under {dim['geometry_node']!r}, "
                    f"but its leaf {leaf!r} is under {parent!r}"
                )
        elif "weight" in dim:
            weight = float(dim["weight"])
        else:
            raise SystemExit(
                f"{name}: dimension {dim['name']!r} declares neither geometry_leaf nor weight"
            )
        scalar_dimensions.append(
            {
                "name": dim["name"],
                "geometry_node": dim["geometry_node"],
                "positive": list(dim.get("positive", [])),
                "negative": list(dim.get("negative", [])),
                "weight": weight,
            }
        )
    return "MKI_SYSTEM_CATEGORICAL", sorted(entries.items()), [], [], scalar_dimensions


def load_valued(name: str, geometry: dict[str, object]) -> tuple[str, list[tuple[str, list[str]]], list[tuple[str, str]], list[float], list[dict[str, object]]]:
    model_dir = ROOT / "data" / "models" / name
    raw = json.loads((model_dir / "model.json").read_text(encoding="utf-8"))
    header, inventory_rows = read_tsv(model_dir / "inventory.tsv")

    table: dict[str, dict[str, str]] = {}
    feature_names = header[1:]
    for row in inventory_rows:
        if not row:
            continue
        grapheme = normalize_input_grapheme(row[0])
        values: dict[str, str] = {}
        for index, feature in enumerate(feature_names):
            raw_value = row[index + 1].strip().strip('"') if index + 1 < len(row) else "."
            values[feature] = raw_value if raw_value in {"+", "-", "0", "?", "n", ".", "o", "x"} else "."
        existing = table.get(grapheme)
        if existing is None:
            table[grapheme] = values
        elif existing != values:
            table[grapheme] = {
                key: existing[key] if existing[key] == values[key] else "?"
                for key in existing
            }

    entries = {
        grapheme: sorted(f"{feature}={state}" for feature, state in values.items())
        for grapheme, values in table.items()
    }
    geometry_map = sorted(raw.get("geometry_map", {}).items())
    weights: list[float] = []
    tree = geometry["tree"]
    for _, node_name in geometry_map:
        depth = geometry_node_depth(tree, node_name) or 2
        weights.append(1.0 / depth)
    return "MKI_SYSTEM_VALUED", sorted(entries.items()), geometry_map, weights, []


# A mark's effect is learned only from this many rows or more.
MIN_EFFECT_PAIRS = 3


def learn_valued_effects(
    entries: list[tuple[str, list[str]]], diacritics: dict[str, object]
) -> list[tuple[str, list[tuple[str, str]]]]:
    """What each mark does in a valued system, learned from its own rows.

    A row spelled as a listed row plus one mark (`tʰ` beside `t`, `ⁿd` beside
    `d`) shows what the source does with that mark. For each feature, the mark
    sets the state that the marked row takes, where it differs from the base,
    in at least half of the pairs. A single hand-written rule per mark, the
    approach this replaces, disagreed with PHOIBLE's own rows for 60-100% of
    the pairs on six common marks; and a mark the system has no feature for
    was silently ignored, so `pʰ` was `p`. A mark with fewer than
    MIN_EFFECT_PAIRS pairs, or whose learned effect reproduces fewer than half
    of them, has no entry, and the resolver refuses it.
    """
    suffix = {
        chr(int(code, 16)): str(name)
        for table in ("combining", "suffix")
        for code, name in dict(diacritics.get(table, {})).items()
    }
    prefix = {chr(int(code, 16)): str(name) for code, name in dict(diacritics.get("prefix", {})).items()}
    table = {grapheme: dict(label.split("=", 1) for label in labels) for grapheme, labels in entries}
    pairs: dict[str, list[tuple[dict[str, str], dict[str, str]]]] = {}
    for grapheme, values in table.items():
        if len(grapheme) < 2:
            continue
        if grapheme[-1] in suffix and grapheme[:-1] in table:
            pairs.setdefault(suffix[grapheme[-1]], []).append((table[grapheme[:-1]], values))
        if grapheme[0] in prefix and grapheme[1:] in table:
            pairs.setdefault(prefix[grapheme[0]], []).append((table[grapheme[1:]], values))
    effects: list[tuple[str, list[tuple[str, str]]]] = []
    for modifier in sorted(pairs):
        found = pairs[modifier]
        if len(found) < MIN_EFFECT_PAIRS:
            continue
        settings: list[tuple[str, str]] = []
        for feature in sorted(found[0][0]):
            changed: dict[str, int] = {}
            for base, marked in found:
                if marked.get(feature) != base.get(feature):
                    state = marked.get(feature, ".")
                    changed[state] = changed.get(state, 0) + 1
            if changed:
                state, count = max(sorted(changed.items()), key=lambda item: item[1])
                if 2 * count >= len(found):
                    settings.append((feature, state))
        # The effect must reproduce the source: if it gives the listed row for
        # fewer than half of the pairs, the source does not treat the mark
        # consistently (PHOIBLE's lowered and advanced vowels), and the mark is
        # refused rather than read through a rule the table contradicts.
        reproduced = sum(1 for base, marked in found if {**base, **dict(settings)} == marked)
        if 2 * reproduced >= len(found):
            effects.append((modifier, settings))
    return effects


def emit_valued_effects(prefix: str, effects: list[tuple[str, list[tuple[str, str]]]]) -> str:
    lines: list[str] = []
    for index, (_, settings) in enumerate(effects):
        if settings:
            lines.append(f"static const char *const {prefix}_effect_{index}_features[] = {{")
            for feature, _ in settings:
                lines.append(f"    {c_string(feature)},")
            lines.append("};")
            lines.append("")
    lines.append(f"static const mki_valued_effect {prefix}_valued_effects[] = {{")
    for index, (modifier, settings) in enumerate(effects):
        lines.append(
            "    " + c_struct("mki_valued_effect", {
                "modifier": c_string(modifier),
                "features": f"{prefix}_effect_{index}_features" if settings else "NULL",
                "states": c_string("".join(state for _, state in settings)),
                "feature_count": str(len(settings)),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def emit_feature_node_map(symbol: str, entries: list[tuple[str, str]]) -> str:
    lines: list[str] = []
    if not entries:
        return ""
    lines.append(f"static const mki_feature_node_map {symbol}[] = {{")
    for feature, node in entries:
        lines.append(
            "    " + c_struct("mki_feature_node_map", {
                "feature": c_string(feature),
                "node": c_string(node),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        f"#define {symbol.upper()}_COUNT (sizeof({symbol}) / sizeof({symbol}[0]))"
    )
    lines.append("")
    return "\n".join(lines)


def emit_weights(symbol: str, weights: list[float]) -> str:
    lines: list[str] = []
    if not weights:
        return ""
    lines.append(f"static const double {symbol}[] = {{")
    for weight in weights:
        lines.append(f"    {weight:.17g},")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def emit_scalar_dimensions(symbol: str, dimensions: list[dict[str, object]]) -> str:
    lines: list[str] = []
    dim_symbols: list[tuple[str, str]] = []

    if not dimensions:
        return ""

    for index, dim in enumerate(dimensions):
        pos_values = list(dim["positive"])
        neg_values = list(dim["negative"])
        pos_symbol = f"{symbol}_{index}_positive" if pos_values else "NULL"
        neg_symbol = f"{symbol}_{index}_negative" if neg_values else "NULL"
        dim_symbols.append((pos_symbol, neg_symbol))
        if pos_values:
            lines.append(f"static const char *const {pos_symbol}[] = {{")
            for feature in pos_values:
                lines.append(f"    {c_string(str(feature))},")
            lines.append("};")
            lines.append("")
        if neg_values:
            lines.append(f"static const char *const {neg_symbol}[] = {{")
            for feature in neg_values:
                lines.append(f"    {c_string(str(feature))},")
            lines.append("};")
            lines.append("")

    lines.append(f"static const mki_scalar_dimension {symbol}[] = {{")
    for index, dim in enumerate(dimensions):
        pos_symbol, neg_symbol = dim_symbols[index]
        lines.append(
            "    " + c_struct("mki_scalar_dimension", {
                "name": c_string(str(dim["name"])),
                "geometry_node": c_string(str(dim["geometry_node"])),
                "positive": pos_symbol,
                "positive_count": str(len(dim["positive"])),
                "negative": neg_symbol,
                "negative_count": str(len(dim["negative"])),
                "weight": f"{float(dim['weight']):.17g}",
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(f"#define {symbol.upper()}_COUNT (sizeof({symbol}) / sizeof({symbol}[0]))")
    lines.append("")
    return "\n".join(lines)


def emit_system(
    name: str,
    kind: str,
    entries: list[tuple[str, list[str]]],
    geometry_map: list[tuple[str, str]],
    weights: list[float],
    scalar_dimensions: list[dict[str, object]],
    pool: StringPool,
    feature_ids: dict[str, int],
) -> str:
    prefix = c_ident(name)
    lines: list[str] = []

    grapheme_offsets: list[int] = []
    feature_at: list[int] = []
    feature_n: list[int] = []
    ids: list[int] = []

    # Rows with the same feature set share one run of ids: different graphemes
    # often describe the same segment identically.
    runs: dict[tuple[int, ...], int] = {}

    # Sorted so that mki_inventory_find can binary-search instead of walking
    # every row. The key is the UTF-8 bytes, because that is what strcmp
    # compares; sorting by Python str would order by code point and put a
    # two-byte grapheme in a place the C search would not look.
    ordered = sorted(entries, key=lambda entry: entry[0].encode("utf-8"))
    seen: set[str] = set()
    for grapheme, _ in ordered:
        if grapheme in seen:
            raise SystemExit(
                f"{name}: grapheme {grapheme!r} appears twice, and the binary "
                f"search could return either row; resolve the duplicate in the "
                f"source data."
            )
        seen.add(grapheme)

    for grapheme, features in ordered:
        if len(features) > MAX_ENTRY_FEATURES:
            raise SystemExit(
                f"{name}: grapheme {grapheme!r} carries {len(features)} features, "
                f"over the MKI_MAX_ENTRY_FEATURES limit of {MAX_ENTRY_FEATURES}. "
                f"Raise it in src/generated/builtin_data.h, which is where this "
                f"generator reads it from, and mind the stack it costs per lookup."
            )
        grapheme_offsets.append(pool.add(grapheme))
        run = tuple(feature_ids[feature] for feature in features)
        at = runs.get(run)
        if at is None:
            at = len(ids)
            runs[run] = at
            ids.extend(run)
        feature_at.append(at)
        feature_n.append(len(features))

    lines.append(emit_uint_array(f"{prefix}_entry_graphemes", "unsigned int", grapheme_offsets))
    lines.append(emit_uint_array(f"{prefix}_entry_feature_at", "unsigned int", feature_at))
    lines.append(emit_uint_array(f"{prefix}_entry_feature_n", "unsigned char", feature_n, 32))
    lines.append(emit_uint_array(f"{prefix}_feature_ids", "unsigned short", ids, 24))
    lines.append(
        f"#define {prefix.upper()}_ENTRY_COUNT "
        f"(sizeof({prefix}_entry_graphemes) / sizeof({prefix}_entry_graphemes[0]))"
    )
    lines.append("")
    lines.append(emit_feature_node_map(f"{prefix}_geometry_map", geometry_map))
    lines.append(emit_weights(f"{prefix}_dimension_weights", weights))
    lines.append(emit_scalar_dimensions(f"{prefix}_scalar_dimensions", scalar_dimensions))
    return "\n".join(lines)


def emit_tier_policy(geometry: dict[str, object]) -> str:
    """What a tone costs against a segment, as a compiled-in constant.

    Emitted from the geometry file rather than written in C, so that changing
    it is a versioned change of data, and another geometry can carry its own
    value without affecting this one.
    """
    policy = geometry.get("tier_policy", {})
    cost = float(policy.get("cross_tier_cost", 1.0))
    return (
        "const double mki_clements_hume_cross_tier_cost = "
        f"{cost:.17g};"
    )


def emit_cluster_policy(geometry: dict[str, object]) -> str:
    """How a multi-part spelling composes, as compiled-in constants.

    As for emit_tier_policy: these values affect every diphthong, triphthong
    and geminate distance, so they are data in the geometry file, where a
    change can be reviewed as data. The rules that apply them (which part is
    the nucleus, when the length penalty is waived) are in C, because they
    read both segments. The defaults apply to a geometry that declares no
    cluster_policy.
    """
    policy = geometry.get("cluster_policy", {})
    fields = (
        ("nucleus_share", 0.7),
        ("offglide_share", 0.3),
        ("length_penalty", 0.15),
        ("component_share", 0.8),
        ("segment_share", 0.2),
    )
    return "\n".join(
        f"const double mki_clements_hume_cluster_{name} = "
        f"{float(policy.get(name, default)):.17g};"
        for name, default in fields
    )


def emit_geometry(geometry: dict[str, object]) -> str:
    tree = geometry["tree"]
    ftn = sorted(geometry.get("feature_to_node", {}).items())
    leaves = geometry_leaves(tree)
    node_depths = sorted(geometry_node_depths(tree))
    node_parents = sorted(geometry_node_parents(tree))
    feature_paths = geometry_feature_paths(tree)
    presets = geometry.get("weight_presets", {})
    lines: list[str] = []

    lines.append("const mki_geometry_leaf mki_clements_hume_leaves[] = {")
    for name, positive, negative, depth, parent, weight in leaves:
        # A leaf's cost is its declared weight, or the reciprocal of its depth
        # where it declares none. Resolved here so the emitted field is the
        # weight it claims to be, rather than a depth the runtime has to invert.
        effective = 1.0 / float(depth) if weight is None else float(weight)
        lines.append(
            "    " + c_struct("mki_geometry_leaf", {
                "name": c_string(name),
                "positive": c_string(positive),
                "negative": c_string(negative),
                "weight": f"{effective:.17g}",
                "parent": c_string(parent),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_leaf_count =\n"
        "    sizeof(mki_clements_hume_leaves) / sizeof(mki_clements_hume_leaves[0]);"
    )
    lines.append("")

    lines.append("const mki_feature_node_map mki_clements_hume_feature_to_node[] = {")
    for feature, node in ftn:
        lines.append(
            "    " + c_struct("mki_feature_node_map", {
                "feature": c_string(feature),
                "node": c_string(node),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_feature_to_node_count =\n"
        "    sizeof(mki_clements_hume_feature_to_node) / sizeof(mki_clements_hume_feature_to_node[0]);"
    )
    lines.append("")

    lines.append("const mki_node_depth mki_clements_hume_node_depths[] = {")
    for node, depth in node_depths:
        lines.append(
            "    " + c_struct("mki_node_depth", {
                "node": c_string(node),
                "depth": f"{float(depth):.1f}",
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_node_depth_count =\n"
        "    sizeof(mki_clements_hume_node_depths) / sizeof(mki_clements_hume_node_depths[0]);"
    )
    lines.append("")

    lines.append("const mki_node_parent mki_clements_hume_node_parents[] = {")
    for node, parent in node_parents:
        lines.append(
            "    " + c_struct("mki_node_parent", {
                "node": c_string(node),
                "parent": c_string(parent),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_node_parent_count =\n"
        "    sizeof(mki_clements_hume_node_parents) / sizeof(mki_clements_hume_node_parents[0]);"
    )
    lines.append("")

    preset_entries: list[tuple[str, str | None, int, int]] = []
    for index, (preset_name, value) in enumerate(sorted(presets.items())):
        if value == "__flat__":
            preset_entries.append((preset_name, None, 0, 1))
            continue
        weight_symbol = f"mk_clements_hume_weight_preset_{index}"
        assert isinstance(value, dict)
        weights = sorted(value.items())
        lines.append(f"static const mki_node_weight {weight_symbol}[] = {{")
        for node, weight in weights:
            lines.append(
                "    " + c_struct("mki_node_weight", {
                    "node": c_string(str(node)),
                    "weight": f"{float(weight):.17g}",
                }) + ","
            )
        lines.append("};")
        lines.append("")
        preset_entries.append((preset_name, weight_symbol, len(weights), 0))

    lines.append("const mki_node_weight_preset mki_clements_hume_weight_presets[] = {")
    for preset_name, weight_symbol, weight_count, flat in preset_entries:
        weights_expr = weight_symbol if weight_symbol is not None else "NULL"
        lines.append(
            "    " + c_struct("mki_node_weight_preset", {
                "name": c_string(preset_name),
                "weights": weights_expr,
                "weight_count": str(weight_count),
                "flat": str(flat),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_weight_preset_count =\n"
        "    sizeof(mki_clements_hume_weight_presets) / sizeof(mki_clements_hume_weight_presets[0]);"
    )
    lines.append("")

    for index, (_, path) in enumerate(feature_paths):
        lines.append(f"static const char *const mk_clements_hume_feature_path_{index}[] = {{")
        for part in path:
            lines.append(f"    {c_string(part)},")
        lines.append("};")
        lines.append("")

    lines.append("const mki_feature_path mki_clements_hume_feature_paths[] = {")
    for index, (feature, path) in enumerate(feature_paths):
        lines.append(
            "    " + c_struct("mki_feature_path", {
                "feature": c_string(feature),
                "path": f"mk_clements_hume_feature_path_{index}",
                "path_count": str(len(path)),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_feature_path_count =\n"
        "    sizeof(mki_clements_hume_feature_paths) / sizeof(mki_clements_hume_feature_paths[0]);"
    )
    lines.append("")
    return "\n".join(lines)


def emit_decompositions(diacritics: dict[str, object]) -> str:
    """Precomposed letters whose decomposition merkmal can interpret.

    Lookup decomposes these, so that a precomposed letter such as `ǎ` resolves
    as its canonically equivalent NFD form does. This matters because
    `mk_normalize_grapheme` returns NFC. Only letters in U+00C0..U+20FF
    whose base is a letter and whose marks are all known combining or tone
    diacritics are included.
    """
    known_marks = {mark_from_hex(cp) for cp in diacritics.get("combining", {})}
    known_marks |= {mark_from_hex(cp) for cp in diacritics.get("tone_marks", {})}

    pairs: list[tuple[str, str]] = []
    for codepoint in range(0x00C0, 0x2100):
        char = chr(codepoint)
        if unicodedata.category(char) not in {"Ll", "Lu"}:
            continue
        decomposed = unicodedata.normalize("NFD", char)
        if decomposed == char or len(decomposed) < 2:
            continue
        base, marks = decomposed[0], decomposed[1:]
        if unicodedata.category(base) not in {"Ll", "Lu"}:
            continue
        # Only letters whose marks mean something here. Decomposing anything
        # else would turn an unsupported letter into a base plus a mark the
        # feature system would then misread.
        if not all(mark in known_marks for mark in marks):
            continue
        pairs.append((char, decomposed))

    lines = ["const mki_decomposition mki_default_decompositions[] = {"]
    for composed, decomposed in pairs:
        lines.append(
            "    " + c_struct("mki_decomposition", {
                "composed": c_string(composed),
                "decomposed": c_string(decomposed),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_default_decomposition_count =\n"
        "    sizeof(mki_default_decompositions) / sizeof(mki_default_decompositions[0]);"
    )
    lines.append("")
    return "\n".join(lines)


def emit_place_classes() -> str:
    """The coronal class features each place implies, for runtime synthesis.

    The generator derives `anterior` and `distributed` from place when it builds
    an inventory row. A place diacritic applied at lookup time -- `ɹ̪`, `n̪̊` --
    moves the segment to another place, and the derived labels have to move with
    it, or the result would be dental and `non-distributed` at once. Emitting
    the generator's own sets keeps the two derivations from drifting apart.
    """
    places = sorted(ANTERIOR_PLACES | NON_ANTERIOR_PLACES)
    lines = ["const mki_place_class mki_default_place_classes[] = {"]
    for place in places:
        anterior = "anterior" if place in ANTERIOR_PLACES else "non-anterior"
        if place in DISTRIBUTED_PLACES:
            distributed = "distributed"
        elif place in NON_DISTRIBUTED_PLACES:
            distributed = "non-distributed"
        else:
            raise SystemExit(f"place {place!r} has no distributed value")
        lines.append(
            "    " + c_struct("mki_place_class", {
                "place": c_string(place),
                "anterior": c_string(anterior),
                "distributed": c_string(distributed),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_default_place_class_count =\n"
        "    sizeof(mki_default_place_classes) / sizeof(mki_default_place_classes[0]);"
    )
    lines.append("")
    return "\n".join(lines)


def emit_metadata_features(geometry: dict[str, object]) -> str:
    """Labels a model may carry that are not scored.

    They are known to the geometry, so strict validation accepts them, but they
    cannot be all a grapheme has: a model built only from metadata would answer
    zero for every comparison, which is what strict validation exists to catch.
    """
    features = sorted(geometry.get("metadata_features", {}))
    lines = ["const char *const mki_default_metadata_features[] = {"]
    for feature in features:
        lines.append(f"    {c_string(feature)},")
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_default_metadata_feature_count =\n"
        "    sizeof(mki_default_metadata_features) / sizeof(mki_default_metadata_features[0]);"
    )
    lines.append("")
    return "\n".join(lines)


def emit_ordinal_scales(geometry: dict[str, object]) -> str:
    scales = list(geometry.get("ordinal_scales", []))
    lines: list[str] = []

    for index, scale in enumerate(scales):
        symbol = f"mk_clements_hume_ordinal_levels_{index}"
        lines.append(f"static const char *const {symbol}[] = {{")
        for level in scale["levels"]:
            lines.append(f"    {c_string(str(level))},")
        lines.append("};")
        lines.append("")

    lines.append("const mki_ordinal_scale mki_clements_hume_ordinal_scales[] = {")
    for index, scale in enumerate(scales):
        default = scale.get("default_level")
        default_expr = "MKI_ORDINAL_UNDEFINED" if default is None else str(int(default))
        lines.append(
            "    " + c_struct("mki_ordinal_scale", {
                "name": c_string(str(scale["name"])),
                "node": c_string(str(scale["node"])),
                "levels": f"mk_clements_hume_ordinal_levels_{index}",
                "level_count": str(len(scale["levels"])),
                "default_level": str(default_expr),
                "weight": f"{float(scale['weight']):.17g}",
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_clements_hume_ordinal_scale_count =\n"
        "    sizeof(mki_clements_hume_ordinal_scales) / sizeof(mki_clements_hume_ordinal_scales[0]);"
    )
    lines.append("")
    return "\n".join(lines)


def mark_from_hex(value: str) -> str:
    return chr(int(value, 16))


def emit_diacritic_map(symbol: str, data: dict[str, object]) -> str:
    lines: list[str] = []

    lines.append(f"const mki_diacritic_map {symbol}[] = {{")
    for cp, feature in sorted(data.items()):
        lines.append(
            "    " + c_struct("mki_diacritic_map", {
                "mark": c_string(mark_from_hex(cp)),
                "feature": c_string(str(feature)),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        f"const size_t {symbol[:-1]}_count =\n"
        f"    sizeof({symbol}) / sizeof({symbol}[0]);"
    )
    lines.append("")
    return "\n".join(lines)


def emit_diacritics(diacritics: dict[str, object]) -> str:
    lines: list[str] = []
    tone_marks = diacritics.get("tone_marks", {})
    tone_levels = diacritics.get("tone_levels", {})

    lines.append(emit_diacritic_map("mki_default_combining_diacritics", dict(diacritics.get("combining", {}))))
    lines.append(emit_diacritic_map("mki_default_suffix_diacritics", dict(diacritics.get("suffix", {}))))
    lines.append(emit_diacritic_map("mki_default_prefix_diacritics", dict(diacritics.get("prefix", {}))))

    tone_entries: list[tuple[str, str | None, int]] = []
    for index, (cp, levels) in enumerate(sorted(dict(tone_marks).items())):
        onset, mid, offset = [str(part) for part in levels]
        # "tone-present" is what separates a mid-level tone from tonelessness;
        # every tone mark asserts it, including the all-mid macron.
        features = [
            "tone-present",
            *tone_levels["onset"][onset],
            *tone_levels["mid"][mid],
            *tone_levels["offset"][offset],
        ]
        if features:
            symbol = f"mk_default_tone_mark_{index}_features"
            lines.append(f"static const char *const {symbol}[] = {{")
            for feature in features:
                lines.append(f"    {c_string(str(feature))},")
            lines.append("};")
            lines.append("")
        else:
            symbol = None
        tone_entries.append((cp, symbol, len(features)))

    lines.append("const mki_tone_mark mki_default_tone_marks[] = {")
    for cp, symbol, count in tone_entries:
        features_expr = symbol if symbol is not None else "NULL"
        lines.append(
            "    " + c_struct("mki_tone_mark", {
                "mark": c_string(mark_from_hex(cp)),
                "features": features_expr,
                "feature_count": str(count),
            }) + ","
        )
    lines.append("};")
    lines.append("")
    lines.append(
        "const size_t mki_default_tone_mark_count =\n"
        "    sizeof(mki_default_tone_marks) / sizeof(mki_default_tone_marks[0]);"
    )
    lines.append("")

    return "\n".join(lines)


def generate(output: Path, profile: str = "full") -> None:
    geometry = load_geometry()
    diacritics = load_diacritics()
    systems = []
    for name in profile_systems(profile, CATEGORICAL_SYSTEMS):
        systems.append((name, *load_categorical(name, geometry)))
    for name in profile_systems(profile, VALUED_SYSTEMS):
        systems.append((name, *load_valued(name, geometry)))
    if not systems:
        raise SystemExit(f"profile {profile!r} selects no system")

    # One id space for feature labels across every system. Sorted so that the
    # emitted file is a function of the input data and nothing else.
    labels = sorted({
        feature
        for _, _, entries, _, _, _ in systems
        for _, features in entries
        for feature in features
    })
    feature_ids = {label: index for index, label in enumerate(labels)}
    if len(labels) > 0xFFFF:
        raise SystemExit(
            f"{len(labels)} distinct feature labels exceeds the 16-bit id space; "
            f"widen mk_feature_ids and the generated arrays to unsigned int."
        )

    pool = StringPool()
    label_offsets = [pool.add(label) for label in labels]

    system_chunks = [
        emit_system(name, kind, entries, geometry_map, weights, scalar_dimensions, pool, feature_ids)
        for name, kind, entries, geometry_map, weights, scalar_dimensions in systems
    ]
    valued_effects = {
        name: learn_valued_effects(entries, diacritics)
        for name, kind, entries, _, _, _ in systems
        if kind == "MKI_SYSTEM_VALUED"
    }
    system_chunks += [
        emit_valued_effects(c_ident(name), effects) for name, effects in valued_effects.items()
    ]

    chunks = [
        "#include \"builtin_data.h\"" if profile == "full" else "#include \"../builtin_data.h\"",
        "",
        f"/* This file is generated by tools/generate_c_data.py --profile {profile}. */",
        "",
        f"const char *const mki_data_profile = {c_string(profile)};",
        "",
    ]
    # The pool is emitted before its users but filled while emitting them, so
    # the system chunks are built first and appended below.
    chunks.append(pool.emit("mk_pool"))
    chunks.append(emit_uint_array("mk_feature_offsets", "unsigned int", label_offsets))
    chunks.append("const char *mki_pool_string(unsigned int offset)")
    chunks.append("{")
    chunks.append(f"    return mk_pool_chunks[offset >> {POOL_CHUNK_BITS}] + "
                  f"(offset & {POOL_CHUNK - 1}u);")
    chunks.append("}")
    chunks.append("")
    chunks.append("const char *mki_feature_name(unsigned short id)")
    chunks.append("{")
    chunks.append("    return mki_pool_string(mk_feature_offsets[id]);")
    chunks.append("}")
    chunks.append("")
    chunks.append(
        "const size_t mki_feature_name_count =\n"
        "    sizeof(mk_feature_offsets) / sizeof(mk_feature_offsets[0]);"
    )
    chunks.append("")
    chunks.append(emit_geometry(geometry))
    chunks.append(
        "const char *const mki_fingerprint_geometry_sha256 = "
        + c_string(sha256_file(ROOT / "data" / "geometries" / "clements-hume.json")) + ";"
    )
    chunks.append(
        "const char *const mki_fingerprint_diacritics_sha256 = "
        + c_string(sha256_file(ROOT / "data" / "diacritics" / "ipa-clts.json")) + ";"
    )
    chunks.append("")
    chunks.append(emit_ordinal_scales(geometry))
    chunks.append(emit_metadata_features(geometry))
    chunks.append(emit_tier_policy(geometry))
    chunks.append(emit_cluster_policy(geometry))
    chunks.append(emit_diacritics(diacritics))
    chunks.append(emit_decompositions(diacritics))
    chunks.append(emit_place_classes())
    chunks.extend(system_chunks)

    chunks.append("const mki_builtin_system mki_builtin_systems[] = {")
    for name, kind, _, geometry_map, weights, scalar_dimensions in systems:
        prefix = c_ident(name)
        map_expr = f"{prefix}_geometry_map" if geometry_map else "NULL"
        map_count = f"{prefix.upper()}_GEOMETRY_MAP_COUNT" if geometry_map else "0"
        weights_expr = f"{prefix}_dimension_weights" if weights else "NULL"
        scalar_expr = f"{prefix}_scalar_dimensions" if scalar_dimensions else "NULL"
        scalar_count = f"{prefix.upper()}_SCALAR_DIMENSIONS_COUNT" if scalar_dimensions else "0"
        version, model_sha256 = model_metadata(name)
        chunks.append(
            "    " + c_struct("mki_builtin_system", {
                "name": c_string(name),
                "version": c_string(version),
                "model_sha256": c_string(model_sha256),
                "kind": kind,
                "entries": "NULL",
                "entry_count": f"{prefix.upper()}_ENTRY_COUNT",
                "entry_graphemes": f"{prefix}_entry_graphemes",
                "entry_feature_at": f"{prefix}_entry_feature_at",
                "entry_feature_n": f"{prefix}_entry_feature_n",
                "feature_ids": f"{prefix}_feature_ids",
                "geometry_map": map_expr,
                "geometry_map_count": map_count,
                "dimension_weights": weights_expr,
                "scalar_dimensions": scalar_expr,
                "scalar_dimension_count": scalar_count,
                "valued_effects": f"{prefix}_valued_effects" if name in valued_effects else "NULL",
                "valued_effect_count": str(len(valued_effects.get(name, []))),
            }) + ","
        )
    chunks.append("};")
    chunks.append("")
    chunks.append(
        "const size_t mki_builtin_system_count =\n"
        "    sizeof(mki_builtin_systems) / sizeof(mki_builtin_systems[0]);"
    )
    chunks.append("")

    output.write_text("\n".join(chunks), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--profile",
        choices=sorted(PROFILE_LICENSES),
        default="full",
        help="which built-in systems to carry, by license (default: full)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="output path (default: the committed file for the profile)",
    )
    args = parser.parse_args()
    output = args.output if args.output is not None else PROFILE_OUTPUTS[args.profile]
    output.parent.mkdir(parents=True, exist_ok=True)
    generate(output, args.profile)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
