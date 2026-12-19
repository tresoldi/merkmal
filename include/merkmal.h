/**
 * @file merkmal.h
 * @brief Public C99 API for merkmal: phonological feature systems, segment
 *        distances, abstract segments, candidate sets, and natural classes.
 *
 * The library is strict ISO C99 (usable directly from C++ through its
 * `extern "C"` guard), has no runtime dependencies, and reports every error
 * through an explicit ::mk_status return code rather than `errno` or process
 * termination.
 *
 * @par Ownership and lifetimes
 * - Objects returned through `T **out` parameters are owned by the caller and
 *   released with their matching destructor: mk_registry_free(),
 *   mk_segment_free(), mk_bundle_free(), mk_candidates_free(),
 *   mk_natural_classes_free(), mk_minimal_matrix_free(),
 *   mk_string_list_free(), mk_reading_clear(), or mk_string_free() for
 *   `char *`.
 * - Every destructor and clear function tolerates `NULL`.
 * - On any non-::MK_OK return, the library leaves nothing for the caller to
 *   free.
 * - Handles returned through `const T **` (such as `const mk_system *`) and
 *   borrowed `const char *` strings remain valid until their owning object
 *   (registry, list, candidate set, natural-classes object, or minimal
 *   matrix) is freed.
 *   Adding a runtime model to a registry does not invalidate existing
 *   `const mk_system *` pointers.
 * - Every ::mk_segment, ::mk_bundle, ::mk_candidates, ::mk_natural_classes,
 *   and ::mk_minimal_matrix borrows its
 *   `const mk_system *` and must be freed before the ::mk_registry that owns
 *   that system.
 *
 * @par Thread safety
 * - Once populated, a ::mk_registry and every `const mk_system *` obtained
 *   from it are immutable and safe for concurrent read-only calls from
 *   multiple threads without external locking.
 * - ::mk_segment, ::mk_candidates, ::mk_natural_classes and
 *   ::mk_minimal_matrix are immutable after creation and safe for concurrent
 *   read-only calls.
 * - Mutating calls (mk_registry_add_model_text() and mk_bundle_set()) require
 *   external synchronization against any concurrent use of the same object.
 * - Stateless functions (normalization, tokenization, mk_feature_distance(),
 *   mk_sound_distance(), mk_sha256_hex(), build-identity getters) are
 *   thread-safe.
 *
 * @par Caller-allocated structs
 * Every struct the caller allocates and the library reads or fills
 * (::mk_score_options, ::mk_segment_comparison, ::mk_bundle_comparison,
 * ::mk_candidate_comparison, ::mk_diagnosis, ::mk_reading,
 * ::mk_natural_class_similarity) starts with `size_t struct_size`. Prepare one
 * with its `_init` function (such as mk_score_options_init()), which zeroes it
 * and sets `struct_size` to the size the caller was compiled with. Fields are
 * only ever appended, and the library reads and writes only the fields that
 * fit in `struct_size`, so a program built against an older header keeps
 * working with a newer library and the reverse. A `struct_size` of zero, or
 * smaller than the first released layout, returns ::MK_ERR_INVALID_ARGUMENT
 * and leaves the struct untouched. ::mk_feature_view is the exception: a
 * borrowed view passed by value, which will not grow. See
 * `docs/guide/c-api.md`, Structs the caller allocates.
 */

#ifndef MERKMAL_H
#define MERKMAL_H

#include <stdbool.h>
#include <stddef.h>

#if defined(_WIN32) && defined(MERKMAL_SHARED)
#if defined(MERKMAL_BUILDING_LIBRARY)
#define MK_API __declspec(dllexport)
#else
#define MK_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define MK_API __attribute__((visibility("default")))
#else
#define MK_API
#endif

#if defined(_MSC_VER) && !defined(__cplusplus)
#define MK_INLINE __inline
#else
#define MK_INLINE inline
#endif

/* Zeroes `*(p)` and sets its `struct_size`: the body of every `_init`
 * function below. Byte by byte, so that it needs no other header and is valid
 * C and C++. */
#define MK_STRUCT_INIT_(p)                                           \
    do {                                                             \
        unsigned char *mk_bytes_ = (unsigned char *)(p);             \
        size_t mk_index_;                                            \
        for (mk_index_ = 0; mk_index_ < sizeof(*(p)); mk_index_++) { \
            mk_bytes_[mk_index_] = 0;                                \
        }                                                            \
        (p)->struct_size = sizeof(*(p));                             \
    } while (0)

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup mk_types Core types, status codes, and build identity
 * @brief Fundamental opaque handles, value types, error codes, and version
 *        metadata.
 * @{
 */

/**
 * @brief A borrowed feature set: the array and strings both belong to the
 *        caller and must outlive the call.
 *
 * `features` may be `NULL` only when `count` is 0. Feature order carries no
 * meaning.
 */
typedef struct mk_feature_view {
    const char *const *features; /**< Array of NUL-terminated UTF-8 feature names. */
    size_t count; /**< Number of elements in @ref features. */
} mk_feature_view;

/** @brief Opaque registry holding built-in and caller-added feature systems. */
typedef struct mk_registry mk_registry;
/** @brief Opaque feature system handle borrowed from an ::mk_registry. */
typedef struct mk_system mk_system;
/** @brief Opaque owned list of NUL-terminated UTF-8 strings. */
typedef struct mk_string_list mk_string_list;

/**
 * @brief Status code returned by every fallible public function.
 *
 * New statuses are appended, never inserted, so existing values keep their
 * numbers. mk_status_string() names each value.
 */
typedef enum mk_status {
    MK_OK = 0, /**< Success. */
    MK_ERR_INVALID_ARGUMENT, /**< NULL required pointer, bad preset, or out-of-range value. */
    MK_ERR_UNKNOWN_SYSTEM, /**< No system with the requested name exists in the registry. */
    MK_ERR_UNKNOWN_GRAPHEME, /**< The system cannot resolve the grapheme. */
    MK_ERR_UNSUPPORTED_MODEL, /**< Operation, model type, or geometry not supported by this system. */
    MK_ERR_PARSE, /**< Malformed input (runtime model text, tone sequence, or bundle cell). */
    MK_ERR_OOM, /**< Memory allocation failed. */
    /**
     * The token is CLDF/CLTS markup, not a transcription of a sound: CLTS's
     * `<?>`, CLDF's `<<...>>`, or a `+`, `_` or `#` boundary marker. The
     * source has a gap here; ::MK_ERR_UNKNOWN_GRAPHEME would say the library
     * lacks the sound. See `docs/guide/c-api.md`, Status Codes.
     */
    MK_ERR_SOURCE_MARKER,
    /**
     * A registry already holds a system by that name, including a compiled-in
     * one. Nothing was installed. See `docs/guide/c-api.md`, Registry.
     */
    MK_ERR_DUPLICATE_SYSTEM,
    /**
     * A feature has no path in the geometry tree, so no tree distance is
     * defined for it. See mk_feature_distance().
     */
    MK_ERR_NO_TREE_PATH,
    /**
     * A feature label the geometry does not know (passed to mk_sound_distance()),
     * or a column name a bundle does not have. Not skipped: a skipped typo
     * would score like an absent label.
     */
    MK_ERR_UNKNOWN_FEATURE
} mk_status;

/**
 * @brief Return the stable English label for a status code.
 *
 * @param[in] status Status code to describe.
 * @return Static NUL-terminated string (never freed). Out-of-range values
 *         return `"unknown status"`. Total.
 */
MK_API const char *mk_status_string(mk_status status);

/** @name Compile-time version macros
 *  Version of the header compiled against. Query mk_version_string() for the
 *  version of the linked library at run time.
 *  @{
 */
#define MK_VERSION_MAJOR 0
#define MK_VERSION_MINOR 23
#define MK_VERSION_PATCH 0
#define MK_VERSION_STRING "0.23.0"
/** @} */

/**
 * @brief Return the linked library's version as `"MAJOR.MINOR.PATCH"`.
 * @return Static storage; never freed. Cannot fail.
 */
MK_API const char *mk_version_string(void);

/**
 * @brief Return the compiled-in data profile (`"full"` or `"cc-by"`).
 * @return Static storage; never freed. See `NOTICE`.
 */
MK_API const char *mk_data_profile(void);

/**
 * @brief Return the Unicode version of the compiled-in normalization tables
 *        (e.g. `"16.0.0"`).
 * @return Static storage; never freed.
 */
MK_API const char *mk_unicode_version(void);

/**
 * @brief Return the default system name used by bindings when a caller names
 *        none (currently `"descriptive"`).
 * @return Static storage; never freed.
 */
MK_API const char *mk_default_system(void);

/** @} */ /* end of mk_types */

/**
 * @defgroup mk_registry Registries, runtime models, and system metadata
 * @brief Creating registries, registering custom models, and inspecting system
 *        identity and fingerprints.
 * @{
 */

/**
 * @brief Create a registry populated with all compiled-in feature systems.
 *
 * @param[out] out Receives the new registry on ::MK_OK (free with
 *                 mk_registry_free()); set to `NULL` on failure.
 * @retval MK_OK                   Registry created.
 * @retval MK_ERR_INVALID_ARGUMENT `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_registry_new_builtin(mk_registry **out);

/**
 * @brief Free a registry and every system in it.
 *
 * Invalidates every `const mk_system *` handle and borrowed name obtained from
 * this registry. Free all ::mk_bundle, ::mk_candidates, and
 * ::mk_natural_classes objects referencing its systems first.
 *
 * @param[in] registry Registry to free, or `NULL` (no-op).
 */
MK_API void mk_registry_free(mk_registry *registry);

/**
 * @brief List system names in registration order (compiled-in systems first).
 *
 * @param[in]  registry Registry to query.
 * @param[out] out      Receives an owned string list (free with
 *                      mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `registry` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_registry_list_systems(
    const mk_registry *registry,
    mk_string_list **out
);

/**
 * @brief Look up a system by exact name.
 *
 * @param[in]  registry Registry to search.
 * @param[in]  name     Exact NUL-terminated system name.
 * @param[out] out      Receives a borrowed pointer valid until
 *                      mk_registry_free(), even across later model additions.
 *                      Set to `NULL` on failure.
 * @retval MK_OK                   System found.
 * @retval MK_ERR_INVALID_ARGUMENT `registry`, `name`, or `out` is `NULL`.
 * @retval MK_ERR_UNKNOWN_SYSTEM   No system with that name is registered.
 */
MK_API mk_status mk_registry_get_system(
    const mk_registry *registry,
    const char *name,
    const mk_system **out
);

/**
 * @brief Add a categorical or valued model in the runtime text format.
 *
 * The text is copied and need not outlive the call; nothing past
 * `model_text_length` bytes is read, so it need not be NUL-terminated, and an
 * embedded NUL byte returns ::MK_ERR_PARSE rather than silently truncating the
 * model. A UTF-8 byte order mark at the start of the text is skipped.
 * Validation is strict unless the text specifies
 * `@validation permissive`: every feature must reach a scoring dimension (or,
 * in a valued model, be declared with `@feature FEATURE NODE` on a known
 * geometry node), graphemes must be unique, and unrecognized lines are
 * rejected. On any failure the registry is unchanged. See
 * `docs/guide/runtime-model-format.md`.
 *
 * @param[in,out] registry          Target registry (caller must synchronize writes).
 * @param[in]     model_text        UTF-8 model bytes.
 * @param[in]     model_text_length Length of `model_text` in bytes (for a C
 *                                  string, `strlen(model_text)`).
 * @param[out]    name_out          Optional (`NULL` allowed). On ::MK_OK,
 *                                  receives the system name borrowed from
 *                                  `registry` (valid until mk_registry_free());
 *                                  set to `NULL` on failure.
 * @param[out]    diagnostic_out    Optional (`NULL` allowed). On failure, may
 *                                  receive an owned string naming the offending
 *                                  line and token (free with mk_string_free());
 *                                  set to `NULL` on success.
 * @retval MK_OK                    Model registered.
 * @retval MK_ERR_INVALID_ARGUMENT  `registry` or `model_text` is `NULL`.
 * @retval MK_ERR_DUPLICATE_SYSTEM  A system with that name already exists.
 * @retval MK_ERR_PARSE             Malformed or invalid model text.
 * @retval MK_ERR_UNSUPPORTED_MODEL Unsupported `@type`, `@geometry`, or `@format_version`.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_registry_add_model_text(
    mk_registry *registry,
    const char *model_text,
    size_t model_text_length,
    const char **name_out,
    char **diagnostic_out
);

/**
 * @brief Return a system's registered name.
 *
 * @param[in]  system System handle.
 * @param[out] out    Receives a borrowed string valid until mk_registry_free().
 * @retval MK_OK                   Success.
 * @retval MK_ERR_INVALID_ARGUMENT `system` or `out` is `NULL`.
 */
MK_API mk_status mk_system_name(const mk_system *system, const char **out);

/**
 * @brief Return a system's kind (`"categorical"` or `"valued"`).
 *
 * @param[in]  system System handle.
 * @param[out] out    Receives a static string (never freed).
 * @retval MK_OK                   Success.
 * @retval MK_ERR_INVALID_ARGUMENT `system` or `out` is `NULL`.
 */
MK_API mk_status mk_system_kind(const mk_system *system, const char **out);

/**
 * @brief Compute the canonical system-level semantic fingerprint and its
 *        SHA-256 digest.
 *
 * Identifies the model data, scorer, geometry, diacritic tables, and resolver
 * and tone policies, independently of the library version. Record per-call
 * options (such as a weight preset or missing-value policy) alongside it.
 * See `docs/method/semantic-fingerprint.md`.
 *
 * @param[in]  system      System handle.
 * @param[out] payload_out Optional (`NULL` allowed if `digest_out` is non-NULL).
 *                         Owned canonical payload; free with mk_string_free().
 * @param[out] digest_out  Optional (`NULL` allowed if `payload_out` is non-NULL).
 *                         Owned 64-char lowercase hex SHA-256; free with
 *                         mk_string_free().
 * @retval MK_OK                   Fingerprint computed.
 * @retval MK_ERR_INVALID_ARGUMENT `system` is `NULL`, or both outputs are `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_system_semantic_fingerprint(
    const mk_system *system,
    char **payload_out,
    char **digest_out
);

/**
 * @brief Compute the lowercase hexadecimal SHA-256 digest of a byte buffer.
 *
 * @param[in]  data       Input bytes (`NULL` allowed only when `length` is 0).
 * @param[in]  length     Number of bytes at `data`.
 * @param[out] digest_out Receives an owned 64-hex-char string (free with
 *                        mk_string_free()).
 * @retval MK_OK                   Digest computed.
 * @retval MK_ERR_INVALID_ARGUMENT `digest_out` is `NULL`, or `data` is `NULL`
 *                                 with `length > 0`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_sha256_hex(
    const char *data,
    size_t length,
    char **digest_out
);

/** @} */ /* end of mk_registry */

/**
 * @defgroup mk_inspection Segment resolution, features, vectors, and diagnostics
 * @brief Resolving graphemes, inspecting features and numeric vectors, reading
 *        traces, and diagnosing refusals.
 * @{
 */

/**
 * @brief Check whether a system recognizes a grapheme without allocating a
 *        feature list.
 *
 * Unrecognized input, malformed tone runs, and source markup set `*out` to
 * `false` and return ::MK_OK. A tone-bearing grapheme in a system without tone
 * support returns ::MK_ERR_UNSUPPORTED_MODEL with `*out` set to `false`. Use
 * mk_system_grapheme_features() or mk_system_diagnose() when the refusal
 * reason matters.
 *
 * @param[in]  system        System handle.
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] out           Receives `true` if recognized, `false` otherwise.
 * @retval MK_OK                    Check completed.
 * @retval MK_ERR_INVALID_ARGUMENT  Any argument is `NULL`.
 * @retval MK_ERR_UNSUPPORTED_MODEL Tone-bearing token in a system without tone support.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_system_is_segment(
    const mk_system *system,
    const char *utf8_grapheme,
    bool *out
);

/**
 * @brief Resolve a grapheme to its list of phonological features.
 *
 * @param[in]  system        System handle.
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] out           Receives an owned feature list in no meaningful
 *                           order (free with mk_string_list_free()).
 * @retval MK_OK                    Resolved.
 * @retval MK_ERR_INVALID_ARGUMENT  Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  Not recognized by `system`.
 * @retval MK_ERR_PARSE             Malformed tone sequence.
 * @retval MK_ERR_SOURCE_MARKER     CLDF/CLTS markup rather than a sound.
 * @retval MK_ERR_UNSUPPORTED_MODEL Tone-bearing token in a system without tone support.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_system_grapheme_features(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_string_list **out
);

/**
 * @brief List the graphemes stored in a system's own inventory table.
 *
 * Returned in storage order (UTF-8 byte order for compiled-in systems, file
 * order for runtime models). Synthesized base+diacritic forms are not included.
 *
 * @param[in]  system System handle.
 * @param[out] out    Receives an owned string list (free with
 *                    mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `system` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_system_inventory(const mk_system *system, mk_string_list **out);

/**
 * @brief Return the fixed width (number of columns) of a system's feature
 *        vectors.
 *
 * @param[in]  system System handle.
 * @param[out] out    Receives the column count.
 * @retval MK_OK                   Success.
 * @retval MK_ERR_INVALID_ARGUMENT `system` or `out` is `NULL`.
 */
MK_API mk_status mk_system_vector_width(const mk_system *system, size_t *out);

/**
 * @brief Return the column names of a system's feature vectors, in order.
 *
 * The columns are exactly the dimensions the system's scorer reads, so
 * graphemes with equal vectors are at distance zero:
 * - valued systems: inventory columns;
 * - scalar systems (`distinctive`): declared scalar dimensions, then ordered
 *   scales, then cluster slots (`components`, `c1:...`, `c2:...`, `c3:...`);
 * - leaf-scored systems (`descriptive`): geometry leaves, ordered scales,
 *   node-group labels (`Node=label`), then cluster slots.
 *
 * @param[in]  system System handle.
 * @param[out] out    Receives an owned string list (free with
 *                    mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `system` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_system_vector_labels(const mk_system *system, mk_string_list **out);

/**
 * @brief Write a fixed-width numeric feature vector for a grapheme.
 *
 * Encoding follows `soundvectors` (Rubehn, Nieder, Forkel & List 2024):
 * - `+1.0`: feature present;
 * - `-1.0`: feature applies and is absent;
 * - `0.0`: does not apply (or unspecified in a table that does not separate
 *   the two);
 * - `NaN`: valued system's `?` (unknown).
 *
 * Ordered scales of @f$n@f$ levels map level @f$i@f$ to @f$i/n \in (0, 1]@f$
 * so `0.0` still means inapplicable. In categorical systems, segment columns
 * are followed by `components` and three component blocks (`c1:...`, `c2:...`,
 * `c3:...`).
 *
 * If `capacity` is smaller than mk_system_vector_width() (including
 * `values == NULL` with `capacity == 0`), returns ::MK_ERR_INVALID_ARGUMENT
 * and writes the required width to `*written` (when non-NULL).
 *
 * @param[in]  system        System handle.
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] values        Caller-allocated buffer of at least `capacity`
 *                           `double`s.
 * @param[in]  capacity      Number of `double` entries available in `values`.
 * @param[out] written       Optional (`NULL` allowed). Receives the number of
 *                           entries written on ::MK_OK, or the required width
 *                           when `capacity` is too small.
 * @retval MK_OK                    Vector written.
 * @retval MK_ERR_INVALID_ARGUMENT  Invalid arguments or `capacity` too small.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  Grapheme not recognized.
 * @retval MK_ERR_PARSE             Malformed tone sequence.
 * @retval MK_ERR_SOURCE_MARKER     Source markup token.
 * @retval MK_ERR_UNSUPPORTED_MODEL Tone in a system without tone support.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_system_feature_vector(
    const mk_system *system,
    const char *utf8_grapheme,
    double *values,
    size_t capacity,
    size_t *written
);

/**
 * @brief Diagnostic report explaining why a grapheme was refused.
 *
 * Prefixes longer than 256 bytes are not probed, bounding cost on arbitrary
 * input. There is no "nearest valid grapheme" guess.
 */
typedef struct mk_diagnosis {
    size_t struct_size; /**< `sizeof(mk_diagnosis)`, set by mk_diagnosis_init(). */
    mk_status status; /**< Resolution verdict (::MK_OK if valid). */
    size_t valid_prefix_bytes; /**< Longest UTF-8 prefix (in bytes) that resolves. */
    size_t offending_offset; /**< Byte offset immediately past the valid prefix. */
    char offending[8]; /**< NUL-terminated UTF-8 character at @ref offending_offset, or empty. */
} mk_diagnosis;

/**
 * @brief Prepare an ::mk_diagnosis for mk_system_diagnose(): zero it and set
 *        `struct_size`.
 *
 * @param[out] diagnosis Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_diagnosis_init(mk_diagnosis *diagnosis)
{
    MK_STRUCT_INIT_(diagnosis);
}

/**
 * @brief Diagnose why a grapheme is accepted or refused by a system.
 *
 * A refused grapheme is the normal case and is reported in `out->status` while
 * the function itself returns ::MK_OK.
 *
 * @param[in]  system        System handle.
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] out           Caller-provided struct, prepared with
 *                           mk_diagnosis_init(), to fill.
 * @retval MK_OK                   Diagnosis written to `out`.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`, or `out->struct_size`
 *                                 is too small.
 * @retval MK_ERR_OOM              Allocation failed (`out` may be partially filled).
 */
MK_API mk_status mk_system_diagnose(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_diagnosis *out
);

/**
 * @brief Bitmask flags classifying transformations applied while reading a
 *        grapheme (stored in mk_reading::kinds).
 */
typedef enum mk_reading_kind {
    /** Same symbol with different code points (canonical decomposition, mark
     *  order, ligature, lookalike letter, ASCII stand-in). */
    MK_READING_ENCODING = 1u << 0,
    /** Documented notational alias (`:` for length, Chao digits, macron below
     *  for retraction, `tˢ` for `ts`). */
    MK_READING_ALIAS = 1u << 1,
    /** Library policy decision (marks read as a set, digraph/tied pair as a
     *  complex segment, doubled letter as long, leading apostrophe). */
    MK_READING_POLICY = 1u << 2,
    /** Information set aside (dropped stress mark, slash alternate, or labels
     *  that no dimension of the system compares). */
    MK_READING_PROJECTION = 1u << 3
} mk_reading_kind;

/**
 * @brief Trace of how a grapheme was read: resolution path, normalized
 *        spelling, and ordered transformation steps.
 *
 * Prepare with mk_reading_init() and always release with mk_reading_clear().
 */
typedef struct mk_reading {
    size_t struct_size; /**< `sizeof(mk_reading)`, set by mk_reading_init(). */
    mk_status status; /**< Resolution verdict (::MK_OK if resolved). */
    unsigned kinds; /**< Bitwise OR of ::mk_reading_kind flags. */
    const char *path; /**< Static path label (`"inventory"`, `"tie-stripped"`,
                            *   `"affricate-retracted"`, `"vowel-cluster"`,
                            *   `"diacritics"`, `"complex"`, `"consonant-cluster"`,
                            *   `"tone"`, or `"none"`). */
    char *read_as; /**< Owned spelling looked up (NULL on normalization failure). */
    mk_string_list *steps; /**< Owned ordered `"kind: description"` steps. */
} mk_reading;

/**
 * @brief Prepare an ::mk_reading for mk_system_reading(): zero it and set
 *        `struct_size`.
 *
 * @param[out] reading Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_reading_init(mk_reading *reading)
{
    MK_STRUCT_INIT_(reading);
}

/**
 * @brief Trace how a system reads a grapheme.
 *
 * Always release `out` with mk_reading_clear(). A refused grapheme is reported
 * in `out->status` with ::MK_OK returned.
 *
 * @param[in]  system        System handle.
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] out           Caller-provided struct, prepared with
 *                           mk_reading_init(), filled by the call.
 * @retval MK_OK                   Reading populated in `out`.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`, or `out->struct_size`
 *                                 is too small.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_system_reading(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_reading *out
);

/**
 * @brief Free allocations owned by an ::mk_reading and zero the struct,
 *        keeping its `struct_size` so that it can be filled again.
 *
 * @param[in,out] reading Reading struct to clear, or `NULL` (no-op).
 */
MK_API void mk_reading_clear(mk_reading *reading);

/**
 * @brief Return the lowercase label for a ::mk_reading_kind flag.
 *
 * @param[in] kind Single reading-kind flag.
 * @return Static string: `"encoding"`, `"alias"`, `"policy"`, `"projection"`,
 *         or `"unknown"`. Total.
 */
MK_API const char *mk_reading_kind_string(mk_reading_kind kind);

/** @} */ /* end of mk_inspection */

/**
 * @defgroup mk_scoring Segment distances, scoring options, and geometry
 * @brief Computing segment distances, coverage, detailed comparisons, weight
 *        presets, and standalone geometry distances.
 * @{
 */

/**
 * @brief Whether two segments were comparable, and if not, why.
 */
typedef enum mk_comparability {
    /** Both occupy the same tier and share at least one scored dimension. */
    MK_CMP_OK = 0,
    /** One is a tone and the other a segment; distance is the geometry's
     *  `cross_tier_cost` and coverage is `0.0`. */
    MK_CMP_CROSS_TIER,
    /** Same tier, but no dimension is compared; a distance of `0.0` here means
     *  nothing was compared, not identity. */
    MK_CMP_NO_SHARED_DIMENSION
} mk_comparability;

/**
 * @brief Return the lowercase label for a comparability code.
 *
 * @param[in] comparability Comparability value.
 * @return Static string (`"ok"`, `"cross-tier"`, `"no-shared-dimension"`, or
 *         `"unknown"`). Total.
 */
MK_API const char *mk_comparability_string(mk_comparability comparability);

/**
 * @brief Policy for a dimension that has a value on one side only.
 *
 * Dimensions absent on both sides are never compared; dimensions present on
 * both sides are always compared. Ordered scales inapplicable to one side are
 * never compared under any policy. The same values serve
 * mk_score_options::missing and its two refinements,
 * mk_score_options::unknown and mk_score_options::inapplicable. See
 * `docs/guide/c-api.md`, Missing values.
 */
typedef enum mk_missing_policy {
    /** In mk_score_options::missing, the system's own rule (categorical:
     *  half or full weight; valued: not compared); in
     *  mk_score_options::unknown and mk_score_options::inapplicable, follow
     *  mk_score_options::missing. */
    MK_MISSING_DEFAULT = 0,
    MK_MISSING_JOINT, /**< Compare only the dimensions both sides specify. */
    MK_MISSING_HALF, /**< Charge half the dimension's weight. */
    MK_MISSING_FULL /**< Charge the full dimension's weight. */
} mk_missing_policy;

/**
 * @brief Return the lowercase label for a missing-value policy.
 *
 * @param[in] policy Policy value.
 * @return Static string (`"default"`, `"joint"`, `"half"`, `"full"`, or
 *         `"unknown"`). Total.
 */
MK_API const char *mk_missing_policy_string(mk_missing_policy policy);

/**
 * @brief Parse a missing-value policy label.
 *
 * Accepts the labels of mk_missing_policy_string(), and two aliases the
 * bindings use: `"system"` for ::MK_MISSING_DEFAULT (the system's own rule,
 * as `missing=` spells it) and `"skip"` for ::MK_MISSING_JOINT (as `unknown=`
 * and `inapplicable=` spell it).
 *
 * @param[in]  label Lowercase policy name.
 * @param[out] out   Receives the parsed policy.
 * @retval MK_OK                   Parsed.
 * @retval MK_ERR_INVALID_ARGUMENT `label` or `out` is `NULL`, or unknown label.
 */
MK_API mk_status mk_missing_policy_from_string(const char *label, mk_missing_policy *out);

/**
 * @brief Scoring options for every segment comparison: mk_segment_compare(),
 *        mk_system_segment_compare(), the distance matrices, candidate sets,
 *        bundles and mk_sound_distance().
 *
 * Prepare with mk_score_options_init(), which selects all defaults; a `NULL`
 * pointer does too. Bundles read only @ref node_weights and refuse any other
 * policy than the default.
 */
typedef struct mk_score_options {
    size_t struct_size; /**< `sizeof(mk_score_options)`, set by mk_score_options_init(). */
    const char *node_weights; /**< Named weight preset, or `NULL` for default. */
    mk_missing_policy missing; /**< One-sided dimension policy. */
    mk_missing_policy unknown; /**< Override when the absent side is unknown (`?`/`.`). */
    mk_missing_policy inapplicable; /**< Override when the absent side is inapplicable (`0`/unset). */
} mk_score_options;

/**
 * @brief Prepare an ::mk_score_options: zero it (all defaults) and set
 *        `struct_size`.
 *
 * @param[out] options Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_score_options_init(mk_score_options *options)
{
    MK_STRUCT_INIT_(options);
}

/**
 * @brief Full breakdown of a segment comparison.
 *
 * For single-segment comparisons, `distance` equals `numerator / denominator`
 * (`0.0` when nothing was compared). When `composite` is `true` (synthesized
 * clusters/diphthongs or cross-tier pairs), `numerator`, `denominator`, and
 * the dimension counts are `0`.
 */
typedef struct mk_segment_comparison {
    size_t struct_size; /**< `sizeof(mk_segment_comparison)`, set by mk_segment_comparison_init(). */
    double distance; /**< Dissimilarity in `[0, 1]`. */
    double numerator; /**< Weighted sum of differences. */
    double denominator; /**< Total weight of compared dimensions. */
    size_t dimensions_declared; /**< Total dimensions the system's scorer reads. */
    size_t dimensions_either; /**< Dimensions specified on at least one side. */
    size_t dimensions_both; /**< Dimensions specified on both sides. */
    size_t dimensions_compared; /**< Dimensions that entered @ref denominator. */
    double joint_specification; /**< `dimensions_both / dimensions_either` (`0.0` if 0/0). */
    double coverage; /**< Share of declared dimensions compared (`[0, 1]`). */
    mk_comparability comparability; /**< Comparability status. */
    bool composite; /**< `true` for multi-part clusters or cross-tier rules. */
} mk_segment_comparison;

/**
 * @brief Prepare an ::mk_segment_comparison: zero it and set `struct_size`.
 *
 * @param[out] comparison Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_segment_comparison_init(mk_segment_comparison *comparison)
{
    MK_STRUCT_INIT_(comparison);
}

/**
 * @brief Opaque segment resolved once against a system: a grapheme's
 *        normalization, lookup or derivation, and features.
 *
 * Comparing handles (mk_segment_compare(), mk_segment_distance(),
 * mk_segment_distance_matrix()) skips the normalization and resolution that
 * every comparison of strings repeats, and scores exactly as comparing the
 * same graphemes as strings does. Immutable after creation and safe for
 * concurrent read-only calls. Borrows its system: free it before the
 * ::mk_registry that owns the system.
 */
typedef struct mk_segment mk_segment;

/**
 * @brief Resolve a grapheme against a system once, for repeated comparisons.
 *
 * @param[in]  system        System handle (must outlive the segment).
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme (copied).
 * @param[out] out           Receives an owned segment (free with
 *                           mk_segment_free()); `NULL` on failure.
 * @retval MK_OK                    Resolved.
 * @retval MK_ERR_INVALID_ARGUMENT  Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  Not recognized by `system`.
 * @retval MK_ERR_PARSE             Malformed tone sequence.
 * @retval MK_ERR_SOURCE_MARKER     CLDF/CLTS markup rather than a sound.
 * @retval MK_ERR_UNSUPPORTED_MODEL Tone-bearing token in a system without tone support.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_segment_new(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_segment **out
);

/**
 * @brief Free a segment. Tolerates `NULL`.
 *
 * @param[in] segment Segment to free, or `NULL` (no-op).
 */
MK_API void mk_segment_free(mk_segment *segment);

/**
 * @brief Return the system a segment was resolved against, or `NULL` for
 *        `NULL`.
 *
 * @param[in] segment Segment handle, or `NULL`.
 * @return Borrowed system handle.
 */
MK_API const mk_system *mk_segment_system(const mk_segment *segment);

/**
 * @brief Return the grapheme as the caller wrote it, or `NULL` for `NULL`.
 *
 * @param[in] segment Segment handle, or `NULL`.
 * @return Borrowed string valid until mk_segment_free().
 */
MK_API const char *mk_segment_grapheme(const mk_segment *segment);

/**
 * @brief Return the spelling the system resolved, or `NULL` for `NULL`: the
 *        inventory row's grapheme, or for a derived segment the normalized
 *        spelling it was derived from.
 *
 * Two handles with the same normalized spelling are the same segment (their
 * distance is `0.0`); the converse does not hold.
 *
 * @param[in] segment Segment handle, or `NULL`.
 * @return Borrowed string valid until mk_segment_free().
 */
MK_API const char *mk_segment_normalized(const mk_segment *segment);

/**
 * @brief Return a segment's features, as mk_system_grapheme_features() lists
 *        them for its grapheme.
 *
 * @param[in]  segment Segment handle.
 * @param[out] out     Receives an owned feature list in no meaningful order
 *                     (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `segment` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_segment_features(const mk_segment *segment, mk_string_list **out);

/**
 * @brief Compare two resolved segments of the same system and return the full
 *        breakdown under `options`.
 *
 * On failure `*out` is zeroed (but for `struct_size`).
 *
 * @param[in]  a       First segment.
 * @param[in]  b       Second segment (same system as `a`).
 * @param[in]  options Scoring options, or `NULL` for defaults.
 * @param[out] out     Receives the comparison; prepared with
 *                     mk_segment_comparison_init().
 * @retval MK_OK                    Comparison computed.
 * @retval MK_ERR_INVALID_ARGUMENT  A required pointer is `NULL`, the segments
 *                                  belong to different systems, a struct size
 *                                  is too small, an unknown preset, or an
 *                                  out-of-range policy.
 * @retval MK_ERR_UNSUPPORTED_MODEL Two different tones of a valued system,
 *                                  which no column tells apart.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_segment_compare(
    const mk_segment *a,
    const mk_segment *b,
    const mk_score_options *options,
    mk_segment_comparison *out
);

/**
 * @brief The dissimilarity of mk_segment_compare() alone.
 *
 * Cheaper than mk_segment_compare(): coverage and the dimension counts are
 * not computed, so two spellings of one segment return `0.0` without scoring.
 *
 * @param[in]  a       First segment.
 * @param[in]  b       Second segment (same system as `a`).
 * @param[in]  options Scoring options, or `NULL` for defaults.
 * @param[out] out     Receives the dissimilarity in `[0, 1]`; `0.0` on failure.
 * @return The statuses of mk_segment_compare().
 */
MK_API mk_status mk_segment_distance(
    const mk_segment *a,
    const mk_segment *b,
    const mk_score_options *options,
    double *out
);

/**
 * @brief Resolve two graphemes and return the full comparison breakdown under
 *        `options`.
 *
 * As mk_segment_new() on each grapheme followed by mk_segment_compare(). On
 * failure `*out` is zeroed (but for `struct_size`).
 *
 * @param[in]  system  System handle.
 * @param[in]  utf8_a  First grapheme.
 * @param[in]  utf8_b  Second grapheme.
 * @param[in]  options Scoring options, or `NULL` for defaults.
 * @param[out] out     Receives the comparison; prepared with
 *                     mk_segment_comparison_init().
 * @retval MK_OK                    Comparison computed.
 * @retval MK_ERR_INVALID_ARGUMENT  Required pointer is `NULL`, a struct size is
 *                                  too small, unknown preset, or out-of-range
 *                                  policy.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  Either grapheme failed to resolve.
 * @retval MK_ERR_PARSE             Malformed tone sequence.
 * @retval MK_ERR_SOURCE_MARKER     Source markup token.
 * @retval MK_ERR_UNSUPPORTED_MODEL Tone in a system without tone support, or
 *                                  two different tones of a valued system.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_system_segment_compare(
    const mk_system *system,
    const char *utf8_a,
    const char *utf8_b,
    const mk_score_options *options,
    mk_segment_comparison *out
);

/**
 * @brief The dissimilarity of mk_system_segment_compare() alone, as
 *        mk_segment_distance() computes it.
 *
 * @param[in]  system  System handle.
 * @param[in]  utf8_a  First grapheme.
 * @param[in]  utf8_b  Second grapheme.
 * @param[in]  options Scoring options, or `NULL` for defaults.
 * @param[out] out     Receives the dissimilarity in `[0, 1]`; `0.0` on failure.
 * @return The statuses of mk_system_segment_compare().
 */
MK_API mk_status mk_system_segment_distance(
    const mk_system *system,
    const char *utf8_a,
    const char *utf8_b,
    const mk_score_options *options,
    double *out
);

/**
 * @brief Score every pair of rows and columns of resolved segments into a
 *        row-major matrix.
 *
 * `distances[i * column_count + j]` is mk_segment_distance() of `rows[i]` and
 * `columns[j]`, and `coverage` (when non-NULL) receives mk_segment_compare()'s
 * coverage the same way. With `columns == NULL` the columns are the rows, and
 * each unordered pair is scored once and mirrored, the comparison being
 * symmetric. A pair the system refuses to score (two different tones of a
 * valued system, ::MK_ERR_UNSUPPORTED_MODEL from mk_segment_compare()) is
 * NaN in both matrices; every other failure fails the call.
 *
 * @param[in]  rows         Array of `row_count` segments.
 * @param[in]  row_count    Number of rows (`0` writes nothing).
 * @param[in]  columns      Array of `column_count` segments, or `NULL` for
 *                          the rows.
 * @param[in]  column_count Number of columns (ignored when `columns` is `NULL`).
 * @param[in]  options      Scoring options, or `NULL` for defaults.
 * @param[out] distances    Caller-allocated `row_count * column_count` doubles.
 * @param[out] coverage     Optional (`NULL` allowed); as `distances`.
 * @retval MK_OK                   Matrix written.
 * @retval MK_ERR_INVALID_ARGUMENT `rows`, `distances` or a segment is `NULL`
 *                                 (with a nonzero count), the segments belong
 *                                 to different systems, or invalid options.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_segment_distance_matrix(
    const mk_segment *const *rows,
    size_t row_count,
    const mk_segment *const *columns,
    size_t column_count,
    const mk_score_options *options,
    double *distances,
    double *coverage
);

/**
 * @brief Resolve `count` graphemes once each and score every pair into a
 *        symmetric row-major `count * count` matrix.
 *
 * As mk_segment_new() on each grapheme followed by
 * mk_segment_distance_matrix() with no columns.
 *
 * @param[in]  system         System handle.
 * @param[in]  utf8_graphemes Array of `count` NUL-terminated UTF-8 graphemes.
 * @param[in]  count          Number of graphemes (`0` writes nothing).
 * @param[in]  options        Scoring options, or `NULL` for defaults.
 * @param[out] distances      Caller-allocated `count * count` doubles.
 * @param[out] coverage       Optional (`NULL` allowed); as `distances`.
 * @param[out] failed_index   Optional (`NULL` allowed). On a grapheme error,
 *                            receives the index of the first failing entry.
 * @return The statuses of mk_segment_new() and mk_segment_distance_matrix().
 */
MK_API mk_status mk_system_distance_matrix(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    const mk_score_options *options,
    double *distances,
    double *coverage,
    size_t *failed_index
);

/**
 * @brief Hop count between two feature names along the geometry tree.
 *
 * Defined only over features on the geometry tree. Either feature being off
 * the tree returns ::MK_ERR_NO_TREE_PATH and leaves `*out` unwritten (even
 * when both strings are identical, so a misspelling is never 0 against itself).
 *
 * @param[in]  feature_a First feature name.
 * @param[in]  feature_b Second feature name.
 * @param[out] out       Receives the hop count.
 * @retval MK_OK                   Distance computed.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`.
 * @retval MK_ERR_NO_TREE_PATH     Either feature is not on the geometry tree.
 */
MK_API mk_status mk_feature_distance(
    const char *feature_a,
    const char *feature_b,
    int *out
);

/**
 * @brief Score two caller-provided feature sets directly against the compiled
 *        geometry, without a system or registry.
 *
 * Labels are privative (`voiceless`, never `-voice`). Unknown labels return
 * ::MK_ERR_UNKNOWN_FEATURE rather than being silently ignored.
 *
 * @param[in]  a       First borrowed feature view.
 * @param[in]  b       Second borrowed feature view.
 * @param[in]  options Scoring options, or `NULL` for defaults.
 * @param[out] out     Receives the dissimilarity in `[0, 1]`.
 * @retval MK_OK                   Distance computed.
 * @retval MK_ERR_INVALID_ARGUMENT `out` is `NULL`, invalid view, invalid
 *                                 options, or unknown preset.
 * @retval MK_ERR_UNKNOWN_FEATURE  A label is unknown to the geometry.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_sound_distance(
    mk_feature_view a,
    mk_feature_view b,
    const mk_score_options *options,
    double *out
);

/**
 * @brief List the compiled-in weight preset names in table order.
 *
 * @param[out] out Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_weight_presets(mk_string_list **out);

/**
 * @brief Check whether `node_weights` names a valid weight preset, or is `NULL`
 *        (default weights).
 *
 * @param[in] node_weights Preset name, or `NULL`.
 * @return `true` if `NULL` or a compiled-in preset name; `false` otherwise
 *         (`""` and `"None"` return `false`). Total.
 */
MK_API bool mk_weight_preset_valid(const char *node_weights);

/** @} */ /* end of mk_scoring */

/**
 * @defgroup mk_tokenization Normalization, IPA tokenization, and Chao tones
 * @brief Unicode normalization, IPA rewrites, orthographic and system-aware
 *        segmentation, and Chao tone helpers.
 * @{
 */

/**
 * @brief Unicode canonical normalization forms for mk_unicode_normalize().
 */
typedef enum mk_normalization_form {
    MK_NFD = 0, /**< Canonical Decomposition (NFD). */
    MK_NFC = 1 /**< Canonical Decomposition followed by Canonical Composition (NFC). */
} mk_normalization_form;

/**
 * @brief Plain Unicode canonical normalization (UAX #15) at the Unicode version
 *        reported by mk_unicode_version(), with no IPA rewrites.
 *
 * Malformed UTF-8 bytes pass through unchanged.
 *
 * @param[in]  utf8_in  NUL-terminated input string.
 * @param[in]  form     ::MK_NFD or ::MK_NFC.
 * @param[out] utf8_out Receives an owned string (free with mk_string_free()).
 * @retval MK_OK                   Normalized.
 * @retval MK_ERR_INVALID_ARGUMENT `utf8_in` or `utf8_out` is `NULL`, or invalid `form`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_unicode_normalize(
    const char *utf8_in,
    mk_normalization_form form,
    char **utf8_out
);

/**
 * @brief Normalize one UTF-8 grapheme to merkmal's NFC form with IPA rewrites
 *        (`g` -> `ɡ`, `ɫ` -> `lˠ`, etc.).
 *
 * Intended for display and spelling comparison, not as a lookup key: pass
 * graphemes as written to system functions so attested spellings (such as
 * PHOIBLE's `ɫ`) are tried before rewrites.
 *
 * @param[in]  utf8_in  NUL-terminated UTF-8 string.
 * @param[out] utf8_out Receives an owned string (free with mk_string_free()).
 * @retval MK_OK                   Normalized.
 * @retval MK_ERR_INVALID_ARGUMENT `utf8_in` or `utf8_out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_normalize_grapheme(
    const char *utf8_in,
    char **utf8_out
);

/**
 * @brief Orthographic IPA tokenization.
 *
 * Starts a new token at each new base code point unless a tie bar joins it to
 * the previous one; stress marks (`ˈ`, `ˌ`) end a token and are dropped.
 *
 * @param[in]  utf8_in NUL-terminated UTF-8 string.
 * @param[out] out     Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   Tokenized.
 * @retval MK_ERR_INVALID_ARGUMENT `utf8_in` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_tokenize_ipa(
    const char *utf8_in,
    mk_string_list **out
);

/**
 * @brief System-aware longest-match IPA tokenization.
 *
 * Joins adjacent tokens when the system recognizes the merged run (e.g. `tʃa`
 * -> `[tʃ, a]`), respects spaces as hard boundaries, and moves consonant
 * prefix modifiers (`ⁿ`, `ʰ`, `ʲ`, `ʷ`, `ˀ`) from a preceding vowel to the
 * following consonant when both halves resolve (e.g. `aⁿda` -> `[a, ⁿd, a]`).
 * Unrecognized tokens pass through intact, so the function is total.
 *
 * @param[in]  system  System handle.
 * @param[in]  utf8_in NUL-terminated UTF-8 string.
 * @param[out] out     Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   Tokenized.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_system_tokenize_ipa(
    const mk_system *system,
    const char *utf8_in,
    mk_string_list **out
);

/**
 * @brief Convert ASCII digits `0`–`5` in a UTF-8 string to superscript Chao
 *        tone digits (`⁰`–`⁵`); all other characters are copied unchanged.
 *
 * Apply only to text known to encode Chao pitch levels in ASCII (not category
 * numbers such as Pinyin or Jyutping).
 *
 * @param[in]  utf8_in  NUL-terminated UTF-8 string.
 * @param[out] utf8_out Receives an owned string (free with mk_string_free()).
 * @retval MK_OK                   Converted.
 * @retval MK_ERR_INVALID_ARGUMENT `utf8_in` or `utf8_out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_ascii_chao_digits(const char *utf8_in, char **utf8_out);

/**
 * @brief Attach standalone Chao tone tokens to the nearest preceding syllabic
 *        segment within the same `+`-delimited word.
 *
 * Unattached tones and the neutral tone `⁰` remain standalone tokens.
 *
 * @param[in]  segments Borrowed input token list.
 * @param[out] out      Receives a new owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   Merged.
 * @retval MK_ERR_INVALID_ARGUMENT `segments` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_merge_tone_digits(
    const mk_string_list *segments,
    mk_string_list **out
);

/**
 * @brief Orthographic tokenization followed by mk_merge_tone_digits().
 *
 * @param[in]  utf8_in NUL-terminated UTF-8 string.
 * @param[out] out     Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   Tokenized and merged.
 * @retval MK_ERR_INVALID_ARGUMENT `utf8_in` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_tokenize_ipa_merged(
    const char *utf8_in,
    mk_string_list **out
);

/**
 * @brief Inverse of mk_merge_tone_digits(): split a segment such as `"a¹³"`
 *        into its base grapheme (`"a"`) and Chao tone run (`"¹³"`).
 *
 * The tone is one run of Chao digits (superscript `⁰`-`⁵` or tone letters
 * `˥`-`˩`) at the end of the segment, as mk_merge_tone_digits() writes it,
 * or at its start (`"˥˩a"` gives `"a"` and `"˥˩"`), the two places where the
 * resolver reads a segment's tone. The split is orthographic: the run is not
 * checked against the tone grammar and the base is not resolved. A segment
 * without Chao digits is its own base, with no tone.
 *
 * @param[in]  segment  NUL-terminated UTF-8 segment.
 * @param[out] base_out Receives an owned base string (free with mk_string_free()).
 * @param[out] tone_out Receives an owned tone string (free with mk_string_free()),
 *                      or `NULL` when `segment` carries no tone.
 * @retval MK_OK                   Split completed.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME Input is empty or consists only of tone digits.
 * @retval MK_ERR_PARSE            The digits are not one run at the start or
 *                                 the end (`"a˥b"`, `"a˥a"`, `"˥a˩"`).
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_split_tone(
    const char *segment,
    char **base_out,
    char **tone_out
);

/** @} */ /* end of mk_tokenization */

/**
 * @defgroup mk_bundles Abstract segments (feature bundles)
 * @brief Partially specified feature bundles with exact Dinkelbach distance
 *        bounds over all completions.
 *
 * A bundle belongs to one `const mk_system *` and has one cell per dimension
 * the system's scorer reads. Cell grammar:
 * - `0`: inapplicable; `?`: unknown, applies; `*`: unknown, may not apply
 * - binary: `+`, `-` (and `n` in P-base), alternatives `a|b`
 * - ordinal: level, range `lo..hi`, alternatives `a|b`
 * - group: label, alternatives `l1|l2`, or exact set `l1&l2`
 * - `|0` adds "may not apply" to any cell.
 *
 * Whole bundles serialize as `column=cell;column=cell...`; omitted columns are
 * `*`. See `docs/method/abstract-segments.md`.
 * @{
 */

/** @brief Opaque abstract segment (feature bundle) borrowing an ::mk_system. */
typedef struct mk_bundle mk_bundle;

/**
 * @brief Result of comparing two abstract segments.
 */
typedef struct mk_bundle_comparison {
    size_t struct_size; /**< `sizeof(mk_bundle_comparison)`, set by mk_bundle_comparison_init(). */
    double distance; /**< Point distance over dimensions known on both sides. */
    double coverage; /**< Share of declared dimensions compared (`[0, 1]`). */
    double minimum; /**< Exact lower bound across all valid completions. */
    double maximum; /**< Exact upper bound across all valid completions. */
    mk_comparability comparability; /**< Comparability status. */
} mk_bundle_comparison;

/**
 * @brief Prepare an ::mk_bundle_comparison: zero it and set `struct_size`.
 *
 * @param[out] comparison Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_bundle_comparison_init(mk_bundle_comparison *comparison)
{
    MK_STRUCT_INIT_(comparison);
}

/**
 * @brief Create a bundle for `system` with every cell set to `*`.
 *
 * @param[in]  system System handle (must outlive the bundle).
 * @param[out] out    Receives an owned bundle (free with mk_bundle_free()).
 * @retval MK_OK                   Bundle created.
 * @retval MK_ERR_INVALID_ARGUMENT `system` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_new(const mk_system *system, mk_bundle **out);

/**
 * @brief Create a fully specified bundle from a grapheme.
 *
 * Synthesized clusters and tones return ::MK_ERR_UNSUPPORTED_MODEL because
 * neither is a single segmental feature set.
 *
 * @param[in]  system        System handle (must outlive the bundle).
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] out           Receives an owned bundle (free with mk_bundle_free()).
 * @retval MK_OK                    Bundle created.
 * @retval MK_ERR_INVALID_ARGUMENT  Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  Grapheme not recognized.
 * @retval MK_ERR_UNSUPPORTED_MODEL Synthesized cluster or tone.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_bundle_from_grapheme(
    const mk_system *system,
    const char *utf8_grapheme,
    mk_bundle **out
);

/**
 * @brief Parse a bundle from its `column=cell;...` text representation.
 *
 * Blanks (space, tab, CR, LF) around a column name, a cell, `=` or `;` are
 * ignored, as is an empty item (`;;`, a trailing `;`), so `" vocoid = - "`
 * reads as `vocoid=-`. A column given twice is ::MK_ERR_PARSE.
 *
 * @param[in]  system         System handle (must outlive the bundle).
 * @param[in]  text           NUL-terminated bundle text.
 * @param[out] out            Receives an owned bundle (free with mk_bundle_free()).
 * @param[out] diagnostic_out Optional (`NULL` allowed). On a parse failure,
 *                            may receive an owned message naming the
 *                            offending item, column or cell, such as
 *                            `unknown column 'foo'` (free with
 *                            mk_string_free()); set to `NULL` on success.
 * @retval MK_OK                   Bundle parsed.
 * @retval MK_ERR_INVALID_ARGUMENT `system`, `text` or `out` is `NULL`.
 * @retval MK_ERR_UNKNOWN_FEATURE  Unknown column name.
 * @retval MK_ERR_PARSE            Malformed cell or syntax, a column given
 *                                 twice, or a value outside the column's
 *                                 domain (`-` on a privative column; see
 *                                 mk_bundle_column_values()).
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_from_text(
    const mk_system *system,
    const char *text,
    mk_bundle **out,
    char **diagnostic_out
);

/**
 * @brief Clone a bundle over the same borrowed system.
 *
 * @param[in]  bundle Source bundle.
 * @param[out] out    Receives an owned copy (free with mk_bundle_free()).
 * @retval MK_OK                   Copied.
 * @retval MK_ERR_INVALID_ARGUMENT `bundle` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_copy(const mk_bundle *bundle, mk_bundle **out);

/**
 * @brief Free a bundle.
 *
 * Free every bundle before the ::mk_registry that owns its system.
 *
 * @param[in] bundle Bundle to free, or `NULL` (no-op).
 */
MK_API void mk_bundle_free(mk_bundle *bundle);

/**
 * @brief Serialize a bundle to canonical text (`column=cell;...` in column order).
 *
 * @param[in]  bundle Bundle to format.
 * @param[out] out    Receives an owned string (free with mk_string_free()).
 * @retval MK_OK                   Formatted.
 * @retval MK_ERR_INVALID_ARGUMENT `bundle` or `out` is `NULL`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_to_text(const mk_bundle *bundle, char **out);

/**
 * @brief Return the number of columns (dimensions) in a bundle.
 *
 * @param[in]  bundle Bundle handle.
 * @param[out] out    Receives the column count.
 * @retval MK_OK                   Success.
 * @retval MK_ERR_INVALID_ARGUMENT `bundle` or `out` is `NULL`.
 */
MK_API mk_status mk_bundle_column_count(const mk_bundle *bundle, size_t *out);

/**
 * @brief Return the name of column `index` in a bundle.
 *
 * @param[in]  bundle Bundle handle.
 * @param[in]  index  Zero-based column index (`< mk_bundle_column_count()`).
 * @param[out] out    Receives a borrowed string valid as long as the registry.
 * @retval MK_OK                   Success.
 * @retval MK_ERR_INVALID_ARGUMENT `bundle` or `out` is `NULL`, or `index` out of range.
 */
MK_API mk_status mk_bundle_column_name(
    const mk_bundle *bundle,
    size_t index,
    const char **out
);

/**
 * @brief Return the ordered domain of values a column can take.
 *
 * "Does not apply" (`0`) is possible on every column and is not listed. A
 * privative column of a categorical system (a label with no opposite, such
 * as `spread_glottis` or `nasal`) lists only `+`: its segments are present
 * (`+`) or absent (`0`), and `-` there is ::MK_ERR_PARSE.
 *
 * @param[in]  bundle Bundle handle.
 * @param[in]  column Exact column name.
 * @param[out] out    Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_FEATURE  Unknown column name.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_column_values(
    const mk_bundle *bundle,
    const char *column,
    mk_string_list **out
);

/**
 * @brief Replace one cell in a bundle.
 *
 * On any failure the bundle is unchanged. Caller must synchronize concurrent
 * mutations.
 *
 * @param[in,out] bundle Bundle to modify.
 * @param[in]     column Exact column name.
 * @param[in]     cell   Cell expression in the bundle cell grammar.
 * @retval MK_OK                   Cell updated.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_FEATURE  Unknown column name.
 * @retval MK_ERR_PARSE            Malformed cell expression.
 */
MK_API mk_status mk_bundle_set(
    mk_bundle *bundle,
    const char *column,
    const char *cell
);

/**
 * @brief Read the canonical text of one cell in a bundle.
 *
 * @param[in]  bundle   Bundle handle.
 * @param[in]  column   Exact column name.
 * @param[out] cell_out Receives an owned string (free with mk_string_free()).
 * @retval MK_OK                   Cell formatted.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_FEATURE  Unknown column name.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_get(
    const mk_bundle *bundle,
    const char *column,
    char **cell_out
);

/**
 * @brief Compare two bundles belonging to the same system object.
 *
 * @param[in]  a       First bundle.
 * @param[in]  b       Second bundle (must share `a`'s system pointer).
 * @param[in]  options Scoring options, or `NULL` for defaults. Only
 *                     mk_score_options::node_weights applies; the policies
 *                     must be ::MK_MISSING_DEFAULT.
 * @param[out] out     Receives the point score, coverage, and exact bounds;
 *                     prepared with mk_bundle_comparison_init().
 * @retval MK_OK                   Comparison computed.
 * @retval MK_ERR_INVALID_ARGUMENT Any required pointer is `NULL`, bundles belong
 *                                 to different systems, a struct size is too
 *                                 small, a policy other than the default, or
 *                                 unknown preset.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_bundle_compare(
    const mk_bundle *a,
    const mk_bundle *b,
    const mk_score_options *options,
    mk_bundle_comparison *out
);

/**
 * @brief Test whether a grapheme is one of a bundle's completions.
 *
 * @param[in]  bundle        Bundle handle.
 * @param[in]  utf8_grapheme NUL-terminated UTF-8 grapheme.
 * @param[out] out           Receives `true` if compatible, `false` otherwise.
 * @retval MK_OK                    Check completed.
 * @retval MK_ERR_INVALID_ARGUMENT  Any argument is `NULL`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  Grapheme not recognized.
 * @retval MK_ERR_UNSUPPORTED_MODEL Synthesized cluster or tone.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_bundle_compatible(
    const mk_bundle *bundle,
    const char *utf8_grapheme,
    bool *out
);

/**
 * @brief List the system's inventory graphemes compatible with a bundle,
 *        ranked by dissimilarity to anchor segments.
 *
 * A grapheme is listed when its fully specified bundle is one of `bundle`'s
 * completions (mk_bundle_compatible()). Tones and CLTS's placeholder
 * consonants (`Ø`, `Ø̥`, ...) are never listed: a tone is not a segment, and
 * a placeholder is many completions, not one.
 *
 * With `anchor_count > 0`, graphemes are ordered by their mean plain
 * dissimilarity (mk_segment_distance(), default options) to the
 * anchors, ties broken by inventory order. With no anchor they are in
 * inventory order (mk_system_inventory()). The anchor is an argument rather
 * than part of the bundle, so a bundle's identity stays its cells: a binding
 * that remembers where a bundle came from (the segment it was edited from, or
 * the members it covers) passes that here. The order is for display and never
 * defines bundle identity.
 *
 * @param[in]  bundle       Bundle handle.
 * @param[in]  utf8_anchors Array of `anchor_count` NUL-terminated UTF-8
 *                          graphemes (`NULL` allowed when `anchor_count` is 0).
 * @param[in]  anchor_count Number of anchors; 0 for inventory order.
 * @param[out] out          Receives an owned string list (free with
 *                          mk_string_list_free()); `NULL` on failure.
 * @retval MK_OK                    List created.
 * @retval MK_ERR_INVALID_ARGUMENT  `bundle` or `out` is `NULL`, or an anchor is
 *                                  `NULL`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  An anchor is not recognized; also the other
 *                                  statuses of mk_segment_new().
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_bundle_compatible_graphemes(
    const mk_bundle *bundle,
    const char *const *utf8_anchors,
    size_t anchor_count,
    mk_string_list **out
);

/**
 * @brief Build the covering bundle of `count` (at least one) graphemes: the
 *        smallest bundle whose completions include every one of them.
 *
 * Each cell is the union of the graphemes' values in that column, with "does
 * not apply" when it does not apply to one of them. A column that is unknown
 * for one of them, or where one carries several labels of a node group at
 * once (which alternatives of single labels cannot write), is `?` (with `|0`
 * when it may not apply). The columns are independent, so the covering bundle
 * of segments that differ in several columns also admits combinations none of
 * them has. See `docs/method/abstract-segments.md`.
 *
 * @param[in]  system         System handle (must outlive the bundle).
 * @param[in]  utf8_graphemes Array of `count` NUL-terminated UTF-8 graphemes.
 * @param[in]  count          Number of graphemes (`>= 1`); repeats are allowed.
 * @param[out] out            Receives an owned bundle (free with mk_bundle_free()).
 * @param[out] failed_index   Optional (`NULL` allowed). On a grapheme error,
 *                            receives the index of the first failing entry.
 * @retval MK_OK                    Bundle created.
 * @retval MK_ERR_INVALID_ARGUMENT  `system`, `utf8_graphemes` or `out` is `NULL`,
 *                                  a grapheme is `NULL`, or `count == 0`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  A grapheme is not recognized (and the other
 *                                  statuses of mk_bundle_from_grapheme()).
 * @retval MK_ERR_UNSUPPORTED_MODEL A grapheme is a synthesized cluster or a tone.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_bundle_covering(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_bundle **out,
    size_t *failed_index
);

/** @} */ /* end of mk_bundles */

/**
 * @defgroup mk_queries Feature queries
 * @brief Segments matching a set of feature values, the values a set of
 *        segments share, and minimal distinguishing matrices.
 *
 * See `docs/guide/feature-queries.md`.
 * @{
 */

/**
 * @brief List the inventory graphemes whose features agree with a query.
 *
 * `query` is bundle text (`column=cell;...`, see mk_bundle_from_text()). A
 * column the query leaves out is `*` (unknown, and may not apply), or with
 * `exact` `0` (does not apply), so that a grapheme matches only when no other
 * column applies to it. The graphemes are those of
 * mk_bundle_compatible_graphemes() with no anchor: in inventory order, with no
 * tone and no placeholder consonant.
 *
 * @param[in]  system         System handle.
 * @param[in]  query          NUL-terminated bundle text; `""` leaves every
 *                            column out.
 * @param[in]  exact          Whether a column left out does not apply.
 * @param[out] out            Receives an owned string list (free with
 *                            mk_string_list_free()); `NULL` on failure.
 * @param[out] diagnostic_out Optional (`NULL` allowed). On a parse failure,
 *                            may receive an owned message naming the
 *                            offending item, column or cell, as
 *                            mk_bundle_from_text() does (free with
 *                            mk_string_free()); set to `NULL` on success.
 * @retval MK_OK                   List created (possibly empty).
 * @retval MK_ERR_INVALID_ARGUMENT `system`, `query` or `out` is `NULL`.
 * @retval MK_ERR_UNKNOWN_FEATURE  The query names a column the system lacks.
 * @retval MK_ERR_PARSE            Malformed query or cell, or a column given
 *                                 twice.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_system_matching(
    const mk_system *system,
    const char *query,
    bool exact,
    mk_string_list **out,
    char **diagnostic_out
);

/**
 * @brief List the feature values `count` (at least one) graphemes all have.
 *
 * The single-valued cells of mk_bundle_covering(), as `column=value` in column
 * order: a column where the graphemes disagree, where one of them has no
 * value (`0`, `?`, `*`), or that holds alternatives, a range or a set of
 * labels is left out. For one grapheme, every cell that applies to it.
 *
 * @param[in]  system         System handle.
 * @param[in]  utf8_graphemes Array of `count` NUL-terminated UTF-8 graphemes.
 * @param[in]  count          Number of graphemes (`>= 1`).
 * @param[out] out            Receives an owned string list (free with
 *                            mk_string_list_free()); `NULL` on failure.
 * @param[out] failed_index   Optional (`NULL` allowed). On a grapheme error,
 *                            receives the index of the first failing entry.
 * @return The statuses of mk_bundle_covering().
 */
MK_API mk_status mk_system_shared_features(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_string_list **out,
    size_t *failed_index
);

/** @brief Up to this many distinct segments, mk_minimal_matrix_new() searches exactly. */
#define MK_MINIMAL_MATRIX_EXACT_LIMIT 40
/** @brief Search nodes the exact search may visit before it falls back to greedy. */
#define MK_MINIMAL_MATRIX_NODE_BUDGET 500000

/**
 * @brief Opaque minimal distinguishing matrix of a set of segments.
 *
 * Immutable after creation and safe for concurrent read-only calls. Its
 * column names are borrowed from the system: free it before the
 * ::mk_registry that owns the system.
 */
typedef struct mk_minimal_matrix mk_minimal_matrix;

/**
 * @brief Find a smallest set of columns on which every distinguishable pair
 *        of `count` (at least one) graphemes differs.
 *
 * Each grapheme is read as its fully specified bundle (mk_bundle_from_grapheme()).
 * Two segments differ in a column when neither cell is unknown (`?`, `*`) and
 * the cells differ: two values (a binary pole, an ordinal level, a node-group
 * label set), or a value against "does not apply". Repeated graphemes (equal
 * strings) count once, at their first position.
 *
 * For up to ::MK_MINIMAL_MATRIX_EXACT_LIMIT distinct segments the search is
 * exact and returns, among the smallest sets, the first in the system's column
 * order (mk_minimal_matrix_method() is `"exact"`). Beyond it, or once the
 * search has visited ::MK_MINIMAL_MATRIX_NODE_BUDGET nodes, the set is the
 * greedy cover (repeatedly the column separating the most pairs not yet
 * separated, the first on a tie), and the method is `"greedy"`.
 *
 * Pairs that differ in no column are left out of the requirement and reported
 * as groups (mk_minimal_matrix_group()): the largest sets of segments that are
 * pairwise indistinguishable (maximal cliques). With an unknown cell,
 * "differs in no column" is not transitive, so a segment can be in two
 * groups, and two segments in no common group differ in some column of the
 * matrix. Members are in input order, and groups are ordered by their
 * members' positions.
 *
 * @param[in]  system         System handle (must outlive the matrix).
 * @param[in]  utf8_graphemes Array of `count` NUL-terminated UTF-8 graphemes.
 * @param[in]  count          Number of graphemes (`>= 1`).
 * @param[out] out            Receives an owned matrix (free with
 *                            mk_minimal_matrix_free()); `NULL` on failure.
 * @param[out] failed_index   Optional (`NULL` allowed). On a grapheme error,
 *                            receives the index of the first failing entry.
 * @retval MK_OK                    Matrix built.
 * @retval MK_ERR_INVALID_ARGUMENT  `system`, `utf8_graphemes` or `out` is `NULL`,
 *                                  a grapheme is `NULL`, or `count == 0`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  A grapheme is not recognized (and the other
 *                                  statuses of mk_bundle_from_grapheme()).
 * @retval MK_ERR_UNSUPPORTED_MODEL A grapheme is a synthesized cluster or a tone.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_minimal_matrix_new(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_minimal_matrix **out,
    size_t *failed_index
);

/**
 * @brief Free a minimal matrix. Tolerates `NULL`.
 *
 * @param[in] matrix Matrix to free, or `NULL` (no-op).
 */
MK_API void mk_minimal_matrix_free(mk_minimal_matrix *matrix);

/**
 * @brief Return the number of distinct segments (rows), or `0` for `NULL`.
 *
 * @param[in] matrix Matrix handle, or `NULL`.
 * @return Segment count.
 */
MK_API size_t mk_minimal_matrix_segment_count(const mk_minimal_matrix *matrix);

/**
 * @brief Return segment (row) `index`, in input order, or `NULL` if out of range.
 *
 * @param[in] matrix Matrix handle, or `NULL`.
 * @param[in] index  Zero-based segment index.
 * @return Borrowed string valid until mk_minimal_matrix_free(), or `NULL`.
 */
MK_API const char *mk_minimal_matrix_segment(const mk_minimal_matrix *matrix, size_t index);

/**
 * @brief Return the number of chosen columns, or `0` for `NULL`.
 *
 * `0` when no two segments differ (one segment, or only indistinguishable ones).
 *
 * @param[in] matrix Matrix handle, or `NULL`.
 * @return Column count.
 */
MK_API size_t mk_minimal_matrix_column_count(const mk_minimal_matrix *matrix);

/**
 * @brief Return chosen column `index`, in the system's column order, or `NULL`
 *        if out of range.
 *
 * @param[in] matrix Matrix handle, or `NULL`.
 * @param[in] index  Zero-based column index.
 * @return Borrowed column name valid as long as the registry, or `NULL`.
 */
MK_API const char *mk_minimal_matrix_column(const mk_minimal_matrix *matrix, size_t index);

/**
 * @brief Return a segment's cell in a chosen column, as mk_bundle_get() writes
 *        it, or `NULL` if either index is out of range.
 *
 * @param[in] matrix  Matrix handle, or `NULL`.
 * @param[in] segment Zero-based segment index.
 * @param[in] column  Zero-based chosen-column index.
 * @return Borrowed string valid until mk_minimal_matrix_free(), or `NULL`.
 */
MK_API const char *mk_minimal_matrix_cell(const mk_minimal_matrix *matrix, size_t segment, size_t column);

/**
 * @brief Return how the columns were found: `"exact"` (proven smallest) or
 *        `"greedy"` (an approximation), or `NULL` for `NULL`.
 *
 * @param[in] matrix Matrix handle, or `NULL`.
 * @return Static string (never freed), or `NULL`.
 */
MK_API const char *mk_minimal_matrix_method(const mk_minimal_matrix *matrix);

/**
 * @brief Return the number of indistinguishable groups, or `0` for `NULL`.
 *
 * @param[in] matrix Matrix handle, or `NULL`.
 * @return Group count.
 */
MK_API size_t mk_minimal_matrix_group_count(const mk_minimal_matrix *matrix);

/**
 * @brief Return the members of indistinguishable group `index`, in input order.
 *
 * @param[in]  matrix Matrix handle.
 * @param[in]  index  Zero-based group index (`< mk_minimal_matrix_group_count()`).
 * @param[out] out    Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `matrix` or `out` is `NULL`, or index out of range.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_minimal_matrix_group(
    const mk_minimal_matrix *matrix,
    size_t index,
    mk_string_list **out
);

/** @} */ /* end of mk_queries */


/**
 * @defgroup mk_candidates Candidate sets
 * @brief Finite sets of candidate segments (e.g. reconstructions or
 *        archiphonemes) with exact min/max/mean distances over the listed
 *        segments.
 * @{
 */

/**
 * @brief Opaque finite set of candidate segments borrowing an ::mk_system.
 *
 * Free every candidate set before the ::mk_registry that owns its system.
 * See `docs/guide/c-api.md`, Candidate sets.
 */
typedef struct mk_candidates mk_candidates;

/**
 * @brief Exact bounds and mean distance over a candidate set (or pair of sets).
 */
typedef struct mk_candidate_comparison {
    size_t struct_size; /**< `sizeof(mk_candidate_comparison)`, set by mk_candidate_comparison_init(). */
    double minimum; /**< Minimum distance across all pairs. */
    double maximum; /**< Maximum distance across all pairs. */
    double mean; /**< Unweighted arithmetic mean across all pairs. */
    size_t argmin_a; /**< Index in `a` reaching @ref minimum (first on tie). */
    size_t argmin_b; /**< Index in `b` reaching @ref minimum (`0` for single segment). */
    size_t argmax_a; /**< Index in `a` reaching @ref maximum (first on tie). */
    size_t argmax_b; /**< Index in `b` reaching @ref maximum (`0` for single segment). */
    size_t pairs; /**< Total number of pairs evaluated. */
} mk_candidate_comparison;

/**
 * @brief Prepare an ::mk_candidate_comparison: zero it and set `struct_size`.
 *
 * @param[out] comparison Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_candidate_comparison_init(mk_candidate_comparison *comparison)
{
    MK_STRUCT_INIT_(comparison);
}

/**
 * @brief Build a candidate set from `count` (at least one) graphemes of `system`.
 *
 * Strings are copied; duplicate candidates are kept once. Free with
 * mk_candidates_free() before freeing `system`'s registry.
 *
 * @param[in]  system         System handle (must outlive the candidate set).
 * @param[in]  utf8_graphemes Array of `count` NUL-terminated UTF-8 graphemes.
 * @param[in]  count          Number of elements in `utf8_graphemes` (`>= 1`).
 * @param[out] out            Receives an owned candidate set.
 * @param[out] failed_index   Optional (`NULL` allowed). On a grapheme error,
 *                            receives the index of the first failing entry.
 * @retval MK_OK                   Candidate set created.
 * @retval MK_ERR_INVALID_ARGUMENT `system`, `utf8_graphemes`, or `out` is `NULL`,
 *                                 or `count == 0`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME A candidate failed to resolve.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_candidates_new(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_candidates **out,
    size_t *failed_index
);

/**
 * @brief Free a candidate set. Tolerates `NULL`.
 *
 * @param[in] candidates Candidate set to free, or `NULL` (no-op).
 */
MK_API void mk_candidates_free(mk_candidates *candidates);

/**
 * @brief Return the number of distinct candidates, or `0` for `NULL`.
 *
 * @param[in] candidates Candidate set handle, or `NULL`.
 * @return Number of distinct candidates.
 */
MK_API size_t mk_candidates_size(const mk_candidates *candidates);

/**
 * @brief Return candidate `index`, or `NULL` if `candidates` is `NULL` or
 *        `index` is out of range.
 *
 * @param[in] candidates Candidate set handle, or `NULL`.
 * @param[in] index      Zero-based candidate index.
 * @return Borrowed string valid until mk_candidates_free(), or `NULL`.
 */
MK_API const char *mk_candidates_get(const mk_candidates *candidates, size_t index);

/**
 * @brief Compare every candidate in `candidates` with `utf8_segment`.
 *
 * Sets `out->argmin_b` and `out->argmax_b` to `0`.
 *
 * @param[in]  candidates   Candidate set handle.
 * @param[in]  utf8_segment NUL-terminated UTF-8 target grapheme.
 * @param[in]  options      Scoring options, or `NULL` for defaults.
 * @param[out] out          Receives the comparison summary; prepared with
 *                          mk_candidate_comparison_init().
 * @retval MK_OK                   Comparison computed.
 * @retval MK_ERR_INVALID_ARGUMENT Invalid arguments, options or struct size.
 * @retval MK_ERR_UNKNOWN_GRAPHEME `utf8_segment` failed to resolve.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_candidates_compare_segment(
    const mk_candidates *candidates,
    const char *utf8_segment,
    const mk_score_options *options,
    mk_candidate_comparison *out
);

/**
 * @brief Compare every candidate of `a` with every candidate of `b`.
 *
 * Both sets must belong to the same system object.
 *
 * @param[in]  a       First candidate set.
 * @param[in]  b       Second candidate set (same system as `a`).
 * @param[in]  options Scoring options, or `NULL` for defaults.
 * @param[out] out     Receives the comparison summary; prepared with
 *                     mk_candidate_comparison_init().
 * @retval MK_OK                   Comparison computed.
 * @retval MK_ERR_INVALID_ARGUMENT Required pointer is `NULL`, sets belong to
 *                                 different systems, or invalid options or
 *                                 struct size.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_candidates_compare(
    const mk_candidates *a,
    const mk_candidates *b,
    const mk_score_options *options,
    mk_candidate_comparison *out
);

/** @} */ /* end of mk_candidates */

/**
 * @defgroup mk_natural_classes Natural classes and inventory-relative similarity
 * @brief Formal-concept natural classes of a segment inventory and
 *        Frisch–Pierrehumbert–Broe (2004) natural-class similarity.
 * @{
 */

/**
 * @brief Opaque natural-class lattice of a finite segment inventory.
 *
 * Each segment is read as a fully specified bundle; natural classes are the
 * distinct non-empty subsets picked out by a conjunction of one or more
 * feature atoms. Free before the ::mk_registry that owns its system.
 * See `docs/guide/c-api.md`, Natural classes.
 */
typedef struct mk_natural_classes mk_natural_classes;

/**
 * @brief Frisch, Pierrehumbert, and Broe (2004) natural-class similarity
 *        between two segments of an inventory.
 */
typedef struct mk_natural_class_similarity {
    size_t struct_size; /**< `sizeof(mk_natural_class_similarity)`, set by mk_natural_class_similarity_init(). */
    double similarity; /**< `shared / (shared + only_a + only_b)` (`1.0` when identical). */
    size_t shared; /**< Natural classes containing both segments. */
    size_t only_a; /**< Natural classes containing `a` but not `b`. */
    size_t only_b; /**< Natural classes containing `b` but not `a`. */
} mk_natural_class_similarity;

/**
 * @brief Prepare an ::mk_natural_class_similarity: zero it and set
 *        `struct_size`.
 *
 * @param[out] similarity Struct to prepare (not `NULL`).
 */
static MK_INLINE void mk_natural_class_similarity_init(mk_natural_class_similarity *similarity)
{
    MK_STRUCT_INIT_(similarity);
}

/**
 * @brief Compute the natural classes of `count` (at least one) graphemes of
 *        `system`.
 *
 * Duplicate graphemes are kept once. Free with mk_natural_classes_free()
 * before freeing `system`'s registry.
 *
 * @param[in]  system         System handle (must outlive the returned object).
 * @param[in]  utf8_graphemes Array of `count` NUL-terminated UTF-8 graphemes.
 * @param[in]  count          Number of elements in `utf8_graphemes` (`>= 1`).
 * @param[out] out            Receives an owned ::mk_natural_classes object.
 * @param[out] failed_index   Optional (`NULL` allowed). On a grapheme error,
 *                            receives the index of the first failing entry.
 * @retval MK_OK                    Natural classes built.
 * @retval MK_ERR_INVALID_ARGUMENT  Invalid arguments or `count == 0`.
 * @retval MK_ERR_UNKNOWN_GRAPHEME  A grapheme failed to resolve.
 * @retval MK_ERR_UNSUPPORTED_MODEL A grapheme is a cluster/tone, or the
 *                                  inventory exceeds @f$2^{20}@f$ classes.
 * @retval MK_ERR_OOM               Allocation failed.
 */
MK_API mk_status mk_natural_classes_new(
    const mk_system *system,
    const char *const *utf8_graphemes,
    size_t count,
    mk_natural_classes **out,
    size_t *failed_index
);

/**
 * @brief Free a natural-classes object. Tolerates `NULL`.
 *
 * @param[in] classes Object to free, or `NULL` (no-op).
 */
MK_API void mk_natural_classes_free(mk_natural_classes *classes);

/**
 * @brief Return the number of distinct inventory segments, or `0` for `NULL`.
 *
 * @param[in] classes Natural-classes handle, or `NULL`.
 * @return Segment count.
 */
MK_API size_t mk_natural_classes_segment_count(const mk_natural_classes *classes);

/**
 * @brief Return inventory segment `index`, or `NULL` if out of range.
 *
 * @param[in] classes Natural-classes handle, or `NULL`.
 * @param[in] index   Zero-based segment index.
 * @return Borrowed string valid until mk_natural_classes_free(), or `NULL`.
 */
MK_API const char *mk_natural_classes_segment(const mk_natural_classes *classes, size_t index);

/**
 * @brief Return the total number of natural classes, or `0` for `NULL`.
 *
 * @param[in] classes Natural-classes handle, or `NULL`.
 * @return Natural-class count.
 */
MK_API size_t mk_natural_classes_count(const mk_natural_classes *classes);

/**
 * @brief Return the member segments of class `class_index`, in inventory order.
 *
 * @param[in]  classes     Natural-classes handle.
 * @param[in]  class_index Zero-based class index (`< mk_natural_classes_count()`).
 * @param[out] out         Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `classes` or `out` is `NULL`, or index out of range.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_natural_classes_members(
    const mk_natural_classes *classes,
    size_t class_index,
    mk_string_list **out
);

/**
 * @brief Return the feature atoms shared by all members of class `class_index`,
 *        formatted as `column=value`.
 *
 * @param[in]  classes     Natural-classes handle.
 * @param[in]  class_index Zero-based class index (`< mk_natural_classes_count()`).
 * @param[out] out         Receives an owned string list (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `classes` or `out` is `NULL`, or index out of range.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_natural_classes_features(
    const mk_natural_classes *classes,
    size_t class_index,
    mk_string_list **out
);

/**
 * @brief Compute the natural-class similarity of two segments in the inventory.
 *
 * @param[in]  classes Natural-classes handle.
 * @param[in]  utf8_a  First segment (must be in the inventory).
 * @param[in]  utf8_b  Second segment (must be in the inventory).
 * @param[out] out     Receives the similarity and class counts; prepared with
 *                     mk_natural_class_similarity_init().
 * @retval MK_OK                   Similarity computed.
 * @retval MK_ERR_INVALID_ARGUMENT Any argument is `NULL`, or `out->struct_size`
 *                                 is too small.
 * @retval MK_ERR_UNKNOWN_GRAPHEME Either segment is not in the inventory.
 */
MK_API mk_status mk_natural_classes_similarity(
    const mk_natural_classes *classes,
    const char *utf8_a,
    const char *utf8_b,
    mk_natural_class_similarity *out
);

/** @} */ /* end of mk_natural_classes */

/**
 * @defgroup mk_memory String lists and memory management
 * @brief Owned string lists and string deallocation.
 * @{
 */

/**
 * @brief Create an owned string list copying `count` caller-provided strings.
 *
 * @param[in]  items Array of `count` NUL-terminated UTF-8 strings (`NULL`
 *                   allowed only when `count` is 0).
 * @param[in]  count Number of strings to copy.
 * @param[out] out   Receives an owned list (free with mk_string_list_free()).
 * @retval MK_OK                   List created.
 * @retval MK_ERR_INVALID_ARGUMENT `out` is `NULL`, or `items` is `NULL` with `count > 0`.
 * @retval MK_ERR_OOM              Allocation failed.
 */
MK_API mk_status mk_string_list_new(
    const char *const *items,
    size_t count,
    mk_string_list **out
);

/**
 * @brief Return the number of items in a string list, or `0` for `NULL`.
 *
 * @param[in] list String list handle, or `NULL`.
 * @return Item count.
 */
MK_API size_t mk_string_list_size(const mk_string_list *list);

/**
 * @brief Return borrowed item `index`, or `NULL` if `list` is `NULL` or
 *        `index` is out of range.
 *
 * @param[in] list  String list handle, or `NULL`.
 * @param[in] index Zero-based item index.
 * @return Borrowed string valid until mk_string_list_free(), or `NULL`.
 */
MK_API const char *mk_string_list_get(const mk_string_list *list, size_t index);

/**
 * @brief Free a string list and all of its strings. Tolerates `NULL`.
 *
 * @param[in] list String list to free, or `NULL` (no-op).
 */
MK_API void mk_string_list_free(mk_string_list *list);

/**
 * @brief Free a single string allocated by the library. Tolerates `NULL`.
 *
 * @param[in] s Owned string to free, or `NULL` (no-op).
 */
MK_API void mk_string_free(char *s);

/** @} */ /* end of mk_memory */

#ifdef __cplusplus
}
#endif

#endif
