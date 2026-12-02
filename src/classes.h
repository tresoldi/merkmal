#ifndef MK_CLASSES_H
#define MK_CLASSES_H

/* The class and articulator labels a categorical feature set implies.
 *
 * Inventory names ("voiceless velar stop consonant") never say "obstruent",
 * "consonantal" or "dorsal", and place scales are defined per articulator, so
 * without these labels a manner difference reduces to one mismatch and two
 * segments at different articulators share no place dimension: /b/ and /g/
 * would be at distance zero.
 *
 * This is the single definition of that derivation, applied identically to
 * compiled-in inventory rows (inventory.c), runtime model rows (model_text.c),
 * and synthesized complex segments (resolver.c). */

#include <stdbool.h>
#include <stddef.h>

/* The most labels mki_class_features can return: eleven class and
 * articulator labels, three glide vowel values and a vowel's voicing. */
#define MKI_MAX_CLASS_FEATURES 16

/* Whether a baseline voicing label ("voiced", "voiceless") is overridden by a
 * voice-shift mark ("devoiced", "revoiced") present in the same feature set. */
bool mki_voice_shift_overrides(
    const char *const *features,
    size_t count,
    const char *label
);

/* Writes to `added` the labels that `features` implies and does not already
 * carry, and returns how many. A set naming neither "consonant" nor "vowel"
 * implies nothing. `added` must have room for
 * MKI_MAX_CLASS_FEATURES pointers; the strings are static. */
size_t mki_class_features(const char *const *features, size_t count, const char **added);

/* Applies voice-shift normalization and appends derived class features in
 * place into `features` (capacity >= count + MKI_MAX_CLASS_FEATURES).
 * Returns the final feature count. */
size_t mki_enrich_categorical_features(
    const char **features,
    size_t count,
    size_t capacity
);

/* Coronal class labels implied by a coronal place ("dental" -> "anterior",
 * "distributed"), used when a place diacritic replaces the base's place. */
typedef struct mki_place_class {
    const char *place;
    const char *anterior;
    const char *distributed;
} mki_place_class;

/* Returns static storage for a coronal place, or NULL if `place` is not a
 * coronal place. */
const mki_place_class *mki_find_place_class(const char *place);

#endif
