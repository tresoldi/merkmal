#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include <stdio.h>
#include <string.h>

#include "merkmal.h"

/* The registry every module-level call uses when the caller names none. It is
 * built once and never mutated, which is what makes sharing it safe: adding a
 * model requires an explicit Registry, so no call can change what another
 * caller sees.
 *
 * It is a file static, and the module declares m_size = -1 accordingly. The
 * wheel is built abi3, which is about binary compatibility across CPython
 * versions and not about subinterpreters; this module does not support those. */
static mk_registry *default_registry = NULL;
static PyObject *mk_py_error = NULL;
static PyObject *mk_py_source_marker = NULL;
static PyObject *mk_py_parse_error = NULL;
static const char *registry_capsule_name = "merkmal.registry";

typedef struct py_utf8 {
    PyObject *bytes;
    const char *value;
} py_utf8;

static void py_utf8_clear(py_utf8 *arg)
{
    Py_XDECREF(arg->bytes);
    arg->bytes = NULL;
    arg->value = NULL;
}

static int py_utf8_from_unicode(PyObject *obj, const char *name, py_utf8 *out)
{
    out->bytes = NULL;
    out->value = NULL;
    if (!PyUnicode_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be str", name);
        return -1;
    }
    out->bytes = PyUnicode_AsEncodedString(obj, "utf-8", "strict");
    if (out->bytes == NULL) {
        return -1;
    }
    /* PyBytes_AsStringAndSize, not PyBytes_AsString: the library reads these as
     * C strings, so "p\x00junk" would reach it as "p" and be answered as if
     * that were the input. Taking the length lets an embedded NUL be refused
     * here, where the caller can still see what they passed. */
    {
        char *value = NULL;
        Py_ssize_t length = 0;

        if (PyBytes_AsStringAndSize(out->bytes, &value, &length) < 0) {
            py_utf8_clear(out);
            return -1;
        }
        if (memchr(value, '\0', (size_t)length) != NULL) {
            PyErr_Format(PyExc_ValueError, "%s must not contain a NUL character", name);
            py_utf8_clear(out);
            return -1;
        }
        out->value = value;
    }
    return 0;
}

/* Holds the PyBytes behind every borrowed UTF-8 pointer a call takes, so one
 * py_utf8_args_clear at the single exit releases them all; a py_utf8_clear per
 * argument at every early return would be a separate chance to leak each one.
 *
 * Eight slots; the widest call takes seven strings: compare(a, b, system,
 * node_weights, missing, unknown, inapplicable). py_utf8_take checks the bound and raises SystemError
 * rather than overflowing, so a function that needs more is a loud runtime
 * failure rather than a corruption. Raise this if one ever does. */
#define PY_UTF8_SLOTS 8

typedef struct py_utf8_args {
    py_utf8 slots[PY_UTF8_SLOTS];
    size_t count;
} py_utf8_args;

static void py_utf8_args_clear(py_utf8_args *bag)
{
    size_t i;

    for (i = 0; i < bag->count; i++) {
        py_utf8_clear(&bag->slots[i]);
    }
    bag->count = 0;
}

static int py_utf8_take(py_utf8_args *bag, PyObject *obj, const char *name, const char **out)
{
    if (bag->count >= PY_UTF8_SLOTS) {
        PyErr_SetString(PyExc_SystemError, "merkmal: too many string arguments");
        return -1;
    }
    if (py_utf8_from_unicode(obj, name, &bag->slots[bag->count]) < 0) {
        return -1;
    }
    *out = bag->slots[bag->count].value;
    bag->count++;
    return 0;
}

/* An absent or None argument leaves *out at the default the caller seeded. */
static int py_utf8_take_optional(py_utf8_args *bag, PyObject *obj, const char *name, const char **out)
{
    if (obj == NULL || obj == Py_None) {
        return 0;
    }
    return py_utf8_take(bag, obj, name, out);
}

/* A Python sequence of str as the borrowed `const char **` the C library
 * takes, with the backing bytes objects kept alive until clear. */
typedef struct py_str_array {
    PyObject *sequence;
    py_utf8 *slots;
    const char **items;
    Py_ssize_t count;
} py_str_array;

static void py_str_array_clear(py_str_array *arr)
{
    Py_ssize_t i;

    for (i = 0; i < arr->count; i++) {
        py_utf8_clear(&arr->slots[i]);
    }
    PyMem_Free(arr->slots);
    PyMem_Free(arr->items);
    Py_XDECREF(arr->sequence);
    arr->slots = NULL;
    arr->items = NULL;
    arr->sequence = NULL;
    arr->count = 0;
}

static int py_str_array_init(py_str_array *arr, PyObject *obj, const char *name)
{
    Py_ssize_t i;

    arr->sequence = NULL;
    arr->slots = NULL;
    arr->items = NULL;
    arr->count = 0;

    arr->sequence = PySequence_List(obj);
    if (arr->sequence == NULL) {
        PyErr_Format(PyExc_TypeError, "%s must be an iterable of str", name);
        return -1;
    }
    arr->count = PySequence_Size(arr->sequence);
    if (arr->count < 0) {
        py_str_array_clear(arr);
        return -1;
    }
    /* PyMem_Calloc(0, ...) may return NULL without an error, which would be
     * indistinguishable from failure; an empty sequence is legitimate here. */
    arr->slots = (py_utf8 *)PyMem_Calloc((size_t)arr->count + 1, sizeof(*arr->slots));
    arr->items = (const char **)PyMem_Calloc((size_t)arr->count + 1, sizeof(*arr->items));
    if (arr->slots == NULL || arr->items == NULL) {
        py_str_array_clear(arr);
        PyErr_NoMemory();
        return -1;
    }
    for (i = 0; i < arr->count; i++) {
        PyObject *item = PySequence_GetItem(arr->sequence, i);

        if (item == NULL) {
            py_str_array_clear(arr);
            return -1;
        }
        if (py_utf8_from_unicode(item, name, &arr->slots[i]) < 0) {
            Py_DECREF(item);
            py_str_array_clear(arr);
            return -1;
        }
        Py_DECREF(item);
        arr->items[i] = arr->slots[i].value;
    }
    return 0;
}

/* Always returns NULL, with a Python exception set, so callers can `return
 * status_error(...)` directly. The exception type is this binding's contract;
 * the message comes from the C library, so the two cannot drift.
 *
 * `detail` replaces the status string when the C call produced something more
 * specific -- a model-text diagnostic naming the offending line. It changes the
 * message only. The type is chosen from the status here and nowhere else,
 * never from whether a diagnostic exists, so the exception a caller sees
 * depends on what went wrong rather than on whether the library had something
 * to say. */
static PyObject *status_error_detail(
    mk_status status,
    const char *context,
    const char *detail
)
{
    const char *message = detail != NULL ? detail : mk_status_string(status);

    switch (status) {
    case MK_ERR_UNKNOWN_SYSTEM:
        PyErr_Format(PyExc_KeyError, "%s: %s", context, message);
        break;
    case MK_ERR_UNKNOWN_GRAPHEME:
    case MK_ERR_INVALID_ARGUMENT:
        PyErr_Format(PyExc_ValueError, "%s: %s", context, message);
        break;
    case MK_ERR_UNSUPPORTED_MODEL:
        PyErr_Format(PyExc_NotImplementedError, "%s: %s", context, message);
        break;
    case MK_ERR_UNKNOWN_FEATURE:
    case MK_ERR_NO_TREE_PATH:
        /* A real question with no answer on the tree, not a bad argument. */
        PyErr_Format(PyExc_ValueError, "%s: %s", context, message);
        break;
    case MK_ERR_DUPLICATE_SYSTEM:
        /* A name collision the caller can act on -- rename, skip, warn -- not a
         * bad pointer, which is what this call's MK_ERR_INVALID_ARGUMENT means. */
        PyErr_Format(PyExc_ValueError, "%s: %s", context, message);
        break;
    case MK_ERR_SOURCE_MARKER:
        /* A subclass of ValueError, so a caller catching ValueError also
         * catches it, and a caller that wants to skip the source's own gaps
         * without swallowing real failures can catch this instead. */
        PyErr_Format(mk_py_source_marker, "%s: %s", context, message);
        break;
    case MK_ERR_PARSE:
        /* Malformed input: a grapheme such as `a¹²³⁴`, or a model text that does
         * not parse. ParseError is both a ValueError, which grapheme calls are
         * documented to raise, and a NativeError, which add_model_text is. */
        PyErr_Format(mk_py_parse_error, "%s: %s", context, message);
        break;
    case MK_ERR_OOM:
        PyErr_NoMemory();
        break;
    case MK_OK:
        /* A bug in this file: nothing should report success as a failure. */
        PyErr_Format(mk_py_error, "%s: reported success as an error", context);
        break;
    default:
        PyErr_Format(mk_py_error, "%s: %s", context, message);
        break;
    }
    return NULL;
}

static PyObject *status_error(mk_status status, const char *context)
{
    return status_error_detail(status, context, NULL);
}

static void registry_capsule_destructor(PyObject *capsule)
{
    mk_registry *registry = PyCapsule_GetPointer(capsule, registry_capsule_name);

    if (registry != NULL) {
        mk_registry_free(registry);
    }
}

/* The registry a call should use: the capsule the caller passed, or the
 * process default, built on first use. */
static mk_registry *resolve_registry(PyObject *registry_obj, const char *context)
{
    if (registry_obj != NULL && registry_obj != Py_None) {
        mk_registry *registry = PyCapsule_GetPointer(registry_obj, registry_capsule_name);

        if (registry == NULL) {
            PyErr_Format(PyExc_TypeError, "%s: invalid registry handle", context);
            return NULL;
        }
        return registry;
    }
    if (default_registry == NULL) {
        if (mk_registry_new_builtin(&default_registry) != MK_OK) {
            PyErr_SetString(PyExc_MemoryError, "failed to create merkmal registry");
            return NULL;
        }
    }
    return default_registry;
}

/* "a, b, c": a string list joined for a message. Frees the list; NULL with
 * an exception set on failure. */
static PyObject *joined_names(mk_string_list *names)
{
    PyObject *items = PyList_New(0);
    PyObject *separator = NULL;
    PyObject *result = NULL;
    size_t i;

    if (items == NULL) {
        goto done;
    }
    for (i = 0; i < mk_string_list_size(names); i++) {
        PyObject *item = PyUnicode_FromString(mk_string_list_get(names, i));

        if (item == NULL || PyList_Append(items, item) < 0) {
            Py_XDECREF(item);
            goto done;
        }
        Py_DECREF(item);
    }
    separator = PyUnicode_FromString(", ");
    if (separator != NULL) {
        result = PyUnicode_Join(separator, items);
    }

done:
    Py_XDECREF(separator);
    Py_XDECREF(items);
    mk_string_list_free(names);
    return result;
}

/* An unknown system names itself and the systems the registry has. */
static const mk_system *resolve_system(
    mk_registry *registry,
    const char *name,
    const char *context
)
{
    const mk_system *system = NULL;
    mk_status status = mk_registry_get_system(registry, name, &system);

    if (status == MK_ERR_UNKNOWN_SYSTEM) {
        mk_string_list *names = NULL;
        PyObject *valid;

        if (mk_registry_list_systems(registry, &names) != MK_OK) {
            status_error(status, context);
            return NULL;
        }
        valid = joined_names(names);
        if (valid != NULL) {
            PyErr_Format(
                PyExc_KeyError, "%s: unknown system '%s'; valid systems: %U", context, name, valid
            );
            Py_DECREF(valid);
        }
        return NULL;
    }
    if (status != MK_OK) {
        status_error(status, context);
        return NULL;
    }
    return system;
}

/* A weight preset by name, or None for the default weights; an unknown one
 * names itself and the valid presets. The label is held in `bag`. */
static int py_node_weights(py_utf8_args *bag, PyObject *obj, const char *where, const char **out)
{
    mk_string_list *names = NULL;
    PyObject *valid;

    *out = NULL;
    if (py_utf8_take_optional(bag, obj, "node_weights", out) < 0) {
        return -1;
    }
    if (*out == NULL || mk_weight_preset_valid(*out)) {
        return 0;
    }
    if (mk_weight_presets(&names) != MK_OK) {
        PyErr_NoMemory();
        return -1;
    }
    valid = joined_names(names);
    if (valid != NULL) {
        PyErr_Format(
            PyExc_ValueError, "%s: unknown weight preset '%s'; valid presets: %U", where, *out, valid
        );
        Py_DECREF(valid);
    }
    return -1;
}

/* What is wrong with a grapheme a call refused, or NULL when the status is
 * not about one grapheme. */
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

/* Raises for a grapheme the system refused, naming it and, for a call that
 * takes several, which argument it was: `distance: unknown grapheme 'xx%'
 * (second argument)`. The exception type is the status's, as status_error. */
static PyObject *grapheme_error(
    mk_status status,
    const char *context,
    const char *grapheme,
    const char *position
)
{
    const char *problem = grapheme_problem(status);
    PyObject *detail;

    if (problem == NULL || grapheme == NULL) {
        return status_error(status, context);
    }
    detail = position != NULL
        ? PyUnicode_FromFormat("%s '%s' (%s)", problem, grapheme, position)
        : PyUnicode_FromFormat("%s '%s'", problem, grapheme);
    if (detail != NULL) {
        const char *text = PyUnicode_AsUTF8AndSize(detail, NULL);

        if (text != NULL) {
            status_error_detail(status, context, text);
        }
        Py_DECREF(detail);
    }
    return NULL;
}

/* Raises for a failed comparison of two graphemes, naming the one the system
 * cannot read; a failure of the pair itself (two tones a valued system will
 * not compare) keeps the plain message. */
static PyObject *pair_error(
    const mk_system *system,
    mk_status status,
    const char *context,
    const char *a,
    const char *b
)
{
    const char *graphemes[2];
    const char *positions[2] = {"first argument", "second argument"};
    int i;

    graphemes[0] = a;
    graphemes[1] = b;
    if (grapheme_problem(status) != NULL) {
        for (i = 0; i < 2; i++) {
            mk_diagnosis diagnosis;

            mk_diagnosis_init(&diagnosis);
            if (mk_system_diagnose(system, graphemes[i], &diagnosis) == MK_OK && diagnosis.status != MK_OK) {
                return grapheme_error(diagnosis.status, context, graphemes[i], positions[i]);
            }
        }
    }
    return status_error(status, context);
}

static int py_list_set_steal(PyObject *list, Py_ssize_t index, PyObject *item)
{
    if (PyList_SetItem(list, index, item) < 0) {
        Py_DECREF(item);
        return -1;
    }
    return 0;
}

static PyObject *py_string_list_to_list(mk_string_list *strings)
{
    PyObject *result;
    size_t i;

    result = PyList_New((Py_ssize_t)mk_string_list_size(strings));
    if (result == NULL) {
        return NULL;
    }
    for (i = 0; i < mk_string_list_size(strings); i++) {
        PyObject *item = PyUnicode_FromString(mk_string_list_get(strings, i));
        if (item == NULL || py_list_set_steal(result, (Py_ssize_t)i, item) < 0) {
            Py_DECREF(result);
            return NULL;
        }
    }
    return result;
}

/* Copies a C string list into the immutable Python result type get_features
 * returns. The list stays the caller's to free. */
static PyObject *py_string_list_to_frozenset(const mk_string_list *features)
{
    PyObject *result = PyFrozenSet_New(NULL);
    size_t i;

    if (result == NULL) {
        return NULL;
    }
    for (i = 0; i < mk_string_list_size(features); i++) {
        PyObject *item = PyUnicode_FromString(mk_string_list_get(features, i));
        if (item == NULL) {
            Py_DECREF(result);
            return NULL;
        }
        if (PySet_Add(result, item) < 0) {
            Py_DECREF(item);
            Py_DECREF(result);
            return NULL;
        }
        Py_DECREF(item);
    }
    return result;
}

static PyObject *py_list_systems(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"registry", NULL};
    PyObject *registry_obj = Py_None;
    mk_registry *registry;
    mk_string_list *systems = NULL;
    PyObject *result;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O:list_systems", keywords, &registry_obj)) {
        return NULL;
    }
    registry = resolve_registry(registry_obj, "list_systems");
    if (registry == NULL) {
        return NULL;
    }
    status = mk_registry_list_systems(registry, &systems);
    if (status != MK_OK) {
        return status_error(status, "list_systems");
    }
    result = py_string_list_to_list(systems);
    mk_string_list_free(systems);
    return result;
}

static PyObject *py_inventory(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"system", "registry", NULL};
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_string_list *graphemes = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "|OO:inventory", keywords, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "inventory");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "inventory");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_inventory(system, &graphemes);
    if (status != MK_OK) {
        status_error(status, "inventory");
        goto done;
    }
    result = py_string_list_to_list(graphemes);

done:
    mk_string_list_free(graphemes);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_get_features(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"grapheme", "system", "registry", NULL};
    PyObject *grapheme_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *grapheme = NULL;
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_string_list *features = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OO:get_features", keywords,
            &grapheme_obj, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "get_features");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "get_features");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_grapheme_features(system, grapheme, &features);
    if (status != MK_OK) {
        grapheme_error(status, "get_features", grapheme, NULL);
        goto done;
    }
    result = py_string_list_to_frozenset(features);
    mk_string_list_free(features);

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_system_fingerprint(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"system", "registry", NULL};
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    char *payload = NULL;
    char *digest = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "|OO:system_fingerprint", keywords, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "system_fingerprint");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "system_fingerprint");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_semantic_fingerprint(system, &payload, &digest);
    if (status != MK_OK) {
        status_error(status, "system_fingerprint");
        goto done;
    }
    result = Py_BuildValue("(ss)", payload, digest);

done:
    mk_string_free(payload);
    mk_string_free(digest);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_diagnose(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"grapheme", "system", "registry", NULL};
    PyObject *grapheme_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *grapheme = NULL;
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_diagnosis diagnosis;
    PyObject *result = NULL;
    mk_status status;

    mk_diagnosis_init(&diagnosis);
    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OO:diagnose", keywords,
            &grapheme_obj, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "diagnose");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "diagnose");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_diagnose(system, grapheme, &diagnosis);
    if (status != MK_OK) {
        status_error(status, "diagnose");
        goto done;
    }
    /* A dict rather than a tuple: the caller reads these by name, and a
     * positional shape would fix an order the C struct is free to extend. */
    result = Py_BuildValue(
        "{s:s,s:O,s:s#,s:n,s:s}",
        "status", mk_status_string(diagnosis.status),
        "ok", diagnosis.status == MK_OK ? Py_True : Py_False,
        "valid_prefix", grapheme, (Py_ssize_t)diagnosis.valid_prefix_bytes,
        "offset", (Py_ssize_t)diagnosis.offending_offset,
        "offending", diagnosis.offending
    );

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_reading(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"grapheme", "system", "registry", NULL};
    static const mk_reading_kind kinds[] = {
        MK_READING_ENCODING, MK_READING_ALIAS, MK_READING_POLICY, MK_READING_PROJECTION
    };
    PyObject *grapheme_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *grapheme = NULL;
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_reading reading;
    PyObject *steps = NULL;
    PyObject *kind_list = NULL;
    PyObject *result = NULL;
    mk_status status;
    size_t i;

    mk_reading_init(&reading);
    (void)self;
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OO:reading", keywords, &grapheme_obj, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "reading");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "reading");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_reading(system, grapheme, &reading);
    if (status != MK_OK) {
        grapheme_error(status, "reading", grapheme, NULL);
        goto done;
    }
    steps = py_string_list_to_list(reading.steps);
    kind_list = PyList_New(0);
    if (steps == NULL || kind_list == NULL) {
        goto done;
    }
    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        if (reading.kinds & (unsigned)kinds[i]) {
            PyObject *name = PyUnicode_FromString(mk_reading_kind_string(kinds[i]));

            if (name == NULL || PyList_Append(kind_list, name) < 0) {
                Py_XDECREF(name);
                goto done;
            }
            Py_DECREF(name);
        }
    }
    result = Py_BuildValue(
        "{s:s,s:O,s:s,s:z,s:O,s:O}",
        "status", mk_status_string(reading.status),
        "ok", reading.status == MK_OK ? Py_True : Py_False,
        "path", reading.path,
        "read_as", reading.read_as,
        "kinds", kind_list,
        "steps", steps
    );

done:
    Py_XDECREF(steps);
    Py_XDECREF(kind_list);
    mk_reading_clear(&reading);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_vector_labels(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"system", "registry", NULL};
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_string_list *labels = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "|OO:vector_labels", keywords, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "vector_labels");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "vector_labels");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_vector_labels(system, &labels);
    if (status != MK_OK) {
        status_error(status, "vector_labels");
        goto done;
    }
    {
        /* A tuple, because the column order is part of the contract and a
         * mutable sequence invites a caller to reorder it. */
        PyObject *as_list = py_string_list_to_list(labels);

        if (as_list != NULL) {
            result = PyList_AsTuple(as_list);
            Py_DECREF(as_list);
        }
    }
    mk_string_list_free(labels);

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_feature_vector(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"grapheme", "system", "registry", NULL};
    PyObject *grapheme_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *grapheme = NULL;
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    double *values = NULL;
    size_t width = 0;
    size_t written = 0;
    PyObject *result = NULL;
    mk_status status;
    size_t i;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OO:feature_vector", keywords,
            &grapheme_obj, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "feature_vector");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "feature_vector");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_vector_width(system, &width);
    if (status != MK_OK) {
        status_error(status, "feature_vector");
        goto done;
    }
    values = (double *)PyMem_Calloc(width + 1, sizeof(*values));
    if (values == NULL) {
        PyErr_NoMemory();
        goto done;
    }
    status = mk_system_feature_vector(system, grapheme, values, width, &written);
    if (status != MK_OK) {
        grapheme_error(status, "feature_vector", grapheme, NULL);
        goto done;
    }
    result = PyTuple_New((Py_ssize_t)written);
    if (result == NULL) {
        goto done;
    }
    for (i = 0; i < written; i++) {
        PyObject *item = PyFloat_FromDouble(values[i]);

        if (item == NULL) {
            Py_CLEAR(result);
            goto done;
        }
        /* The macro form is not in the limited API this wheel builds against.
         * PyTuple_SetItem steals the reference just as the macro does. */
        if (PyTuple_SetItem(result, (Py_ssize_t)i, item) != 0) {
            Py_CLEAR(result);
            goto done;
        }
    }

done:
    PyMem_Free(values);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_is_segment(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"grapheme", "system", "registry", NULL};
    PyObject *grapheme_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *grapheme = NULL;
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    bool is_segment = false;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OO:is_segment", keywords,
            &grapheme_obj, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "is_segment");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "is_segment");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_is_segment(system, grapheme, &is_segment);
    if (status != MK_OK) {
        grapheme_error(status, "is_segment", grapheme, NULL);
        goto done;
    }
    result = PyBool_FromLong(is_segment ? 1 : 0);

done:
    py_utf8_args_clear(&bag);
    return result;
}

/* A missing-value policy by name; None is the system's own rule. The label
 * is held in `bag` like the other string arguments. */
static int py_missing_policy(py_utf8_args *bag, PyObject *obj, const char *where, mk_missing_policy *out)
{
    const char *label = NULL;

    *out = MK_MISSING_DEFAULT;
    if (py_utf8_take_optional(bag, obj, "missing", &label) < 0) {
        return -1;
    }
    /* The C labels and these differ in two spellings: `missing` names the
     * default "system", and has no "skip" or "default". */
    if (label != NULL &&
        (strcmp(label, "skip") == 0 || strcmp(label, "default") == 0 ||
         mk_missing_policy_from_string(label, out) != MK_OK)) {
        PyErr_Format(
            PyExc_ValueError,
            "%s: unknown missing-value policy '%s' (system, joint, half, full)",
            where, label
        );
        return -1;
    }
    return 0;
}

/* A cell policy by name; None follows `missing`. */
static int py_cell_policy(
    py_utf8_args *bag, PyObject *obj, const char *name, const char *where, mk_missing_policy *out
)
{
    const char *label = NULL;

    *out = MK_MISSING_DEFAULT;
    if (py_utf8_take_optional(bag, obj, name, &label) < 0) {
        return -1;
    }
    /* "skip", "half" or "full": the refinements spell joint "skip", and
     * following `missing` is leaving the argument out. */
    if (label != NULL &&
        (strcmp(label, "joint") == 0 || mk_missing_policy_from_string(label, out) != MK_OK ||
         *out == MK_MISSING_DEFAULT)) {
        PyErr_Format(
            PyExc_ValueError, "%s: invalid %s policy '%s' (skip, half, full)", where, name, label
        );
        return -1;
    }
    return 0;
}

static PyObject *py_compare(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {
        "a", "b", "system", "node_weights", "missing", "registry", "unknown", "inapplicable",
        "context", NULL
    };
    PyObject *a_obj;
    PyObject *b_obj;
    PyObject *system_obj = Py_None;
    PyObject *weights_obj = Py_None;
    PyObject *missing_obj = Py_None;
    PyObject *registry_obj = Py_None;
    PyObject *unknown_obj = Py_None;
    PyObject *inapplicable_obj = Py_None;
    const char *context = "compare";
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *a = NULL;
    const char *b = NULL;
    const char *system_name = mk_default_system();
    mk_score_options options;
    mk_segment_comparison d;
    mk_registry *registry;
    const mk_system *system;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    mk_score_options_init(&options);
    mk_segment_comparison_init(&d);
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "OO|OOOOOOs:compare", keywords,
            &a_obj, &b_obj, &system_obj, &weights_obj, &missing_obj, &registry_obj,
            &unknown_obj, &inapplicable_obj, &context
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, a_obj, "a", &a) < 0 ||
        py_utf8_take(&bag, b_obj, "b", &b) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0 ||
        py_node_weights(&bag, weights_obj, context, &options.node_weights) < 0 ||
        py_missing_policy(&bag, missing_obj, context, &options.missing) < 0 ||
        py_cell_policy(&bag, unknown_obj, "unknown", context, &options.unknown) < 0 ||
        py_cell_policy(&bag, inapplicable_obj, "inapplicable", context, &options.inapplicable) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, context);
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, context);
    if (system == NULL) {
        goto done;
    }
    Py_BEGIN_ALLOW_THREADS
        status = mk_system_segment_compare(system, a, b, &options, &d);
    Py_END_ALLOW_THREADS if (status != MK_OK)
    {
        pair_error(system, status, context, a, b);
        goto done;
    }
    result = Py_BuildValue(
        "(dddnnnnddsO)",
        d.distance, d.numerator, d.denominator,
        (Py_ssize_t)d.dimensions_declared, (Py_ssize_t)d.dimensions_either,
        (Py_ssize_t)d.dimensions_both, (Py_ssize_t)d.dimensions_compared,
        d.joint_specification, d.coverage, mk_comparability_string(d.comparability),
        d.composite ? Py_True : Py_False
    );

done:
    py_utf8_args_clear(&bag);
    return result;
}

/* Builds a candidate set from a sequence of str, raising with the first
 * candidate the system cannot read. */
static mk_candidates *py_candidates_new(const mk_system *system, PyObject *obj, const char *name)
{
    py_str_array arr = {NULL, NULL, NULL, 0};
    mk_candidates *set = NULL;
    size_t failed = 0;
    mk_status status;

    if (py_str_array_init(&arr, obj, name) < 0) {
        return NULL;
    }
    if (arr.count == 0) {
        PyErr_Format(PyExc_ValueError, "CandidateSet: no %s", name);
        py_str_array_clear(&arr);
        return NULL;
    }
    status = mk_candidates_new(system, arr.items, (size_t)arr.count, &set, &failed);
    if (status != MK_OK) {
        if (status == MK_ERR_OOM || (Py_ssize_t)failed >= arr.count) {
            status_error(status, "CandidateSet");
        } else {
            grapheme_error(status, "CandidateSet", arr.items[failed], name);
        }
        set = NULL;
    }
    py_str_array_clear(&arr);
    return set;
}

static PyObject *py_candidates_list(const mk_candidates *set)
{
    PyObject *list = PyList_New((Py_ssize_t)mk_candidates_size(set));
    size_t i;

    if (list == NULL) {
        return NULL;
    }
    for (i = 0; i < mk_candidates_size(set); i++) {
        PyObject *item = PyUnicode_FromString(mk_candidates_get(set, i));

        if (item == NULL || py_list_set_steal(list, (Py_ssize_t)i, item) < 0) {
            Py_DECREF(list);
            return NULL;
        }
    }
    return list;
}

/* candidates_compare(candidates, other, ...): `other` a str (one segment) or a
 * sequence of str (a second set); None compares nothing and returns only the
 * distinct candidates, for validation. */
static PyObject *py_candidates_compare(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {
        "candidates", "other", "system", "node_weights", "missing", "registry",
        "unknown", "inapplicable", NULL
    };
    PyObject *cand_obj;
    PyObject *other_obj = Py_None;
    PyObject *system_obj = Py_None;
    PyObject *weights_obj = Py_None;
    PyObject *missing_obj = Py_None;
    PyObject *registry_obj = Py_None;
    PyObject *unknown_obj = Py_None;
    PyObject *inapplicable_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *system_name = mk_default_system();
    const char *segment = NULL;
    mk_score_options options;
    mk_registry *registry;
    const mk_system *system;
    mk_candidates *a = NULL;
    mk_candidates *b = NULL;
    mk_candidate_comparison c;
    PyObject *list_a = NULL;
    PyObject *list_b = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    mk_score_options_init(&options);
    mk_candidate_comparison_init(&c);
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OOOOOOO:candidates_compare", keywords,
            &cand_obj, &other_obj, &system_obj, &weights_obj, &missing_obj, &registry_obj,
            &unknown_obj, &inapplicable_obj
        )) {
        return NULL;
    }
    if (py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0 ||
        py_node_weights(&bag, weights_obj, "CandidateSet.compare", &options.node_weights) < 0 ||
        py_missing_policy(&bag, missing_obj, "CandidateSet.compare", &options.missing) < 0 ||
        py_cell_policy(&bag, unknown_obj, "unknown", "CandidateSet.compare", &options.unknown) < 0 ||
        py_cell_policy(&bag, inapplicable_obj, "inapplicable", "CandidateSet.compare", &options.inapplicable) < 0) {
        goto done;
    }
    if (PyUnicode_Check(other_obj) && py_utf8_take(&bag, other_obj, "other", &segment) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "CandidateSet");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "CandidateSet");
    if (system == NULL) {
        goto done;
    }
    a = py_candidates_new(system, cand_obj, "candidates");
    if (a == NULL) {
        goto done;
    }
    list_a = py_candidates_list(a);
    if (list_a == NULL) {
        goto done;
    }
    if (other_obj == Py_None) {
        result = Py_BuildValue("(O)", list_a);
        goto done;
    }
    if (segment != NULL) {
        Py_BEGIN_ALLOW_THREADS
            status = mk_candidates_compare_segment(a, segment, &options, &c);
        Py_END_ALLOW_THREADS
            list_b = Py_None;
        Py_INCREF(list_b);
    } else {
        b = py_candidates_new(system, other_obj, "other");
        if (b == NULL) {
            goto done;
        }
        list_b = py_candidates_list(b);
        if (list_b == NULL) {
            goto done;
        }
        Py_BEGIN_ALLOW_THREADS
            status = mk_candidates_compare(a, b, &options, &c);
        Py_END_ALLOW_THREADS
    }
    if (status != MK_OK) {
        if (segment != NULL) {
            grapheme_error(status, "CandidateSet.compare", segment, NULL);
        } else {
            status_error(status, "CandidateSet.compare");
        }
        goto done;
    }
    result = Py_BuildValue(
        "(OOdddnnnnn)",
        list_a, list_b, c.minimum, c.maximum, c.mean,
        (Py_ssize_t)c.argmin_a, (Py_ssize_t)c.argmin_b,
        (Py_ssize_t)c.argmax_a, (Py_ssize_t)c.argmax_b, (Py_ssize_t)c.pairs
    );

done:
    Py_XDECREF(list_a);
    Py_XDECREF(list_b);
    mk_candidates_free(a);
    mk_candidates_free(b);
    py_utf8_args_clear(&bag);
    return result;
}

/* natural_classes(inventory, system=None, registry=None) -> (segments,
 * classes, counts): the distinct segments, every class as (members,
 * features), and for every ordered pair of segments (shared, only_a, only_b). */
static PyObject *py_natural_classes(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"inventory", "system", "registry", NULL};
    PyObject *inv_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    py_str_array arr = {NULL, NULL, NULL, 0};
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_natural_classes *nc = NULL;
    PyObject *segments = NULL;
    PyObject *classes = NULL;
    PyObject *counts = NULL;
    PyObject *result = NULL;
    size_t failed = 0;
    size_t n;
    size_t k;
    size_t i;
    size_t j;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|OO:natural_classes", keywords, &inv_obj, &system_obj, &registry_obj)) {
        return NULL;
    }
    if (py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "natural_classes");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "natural_classes");
    if (system == NULL) {
        goto done;
    }
    if (py_str_array_init(&arr, inv_obj, "natural_classes") < 0) {
        goto done;
    }
    if (arr.count == 0) {
        PyErr_SetString(PyExc_ValueError, "NaturalClasses: empty inventory");
        goto done;
    }
    status = mk_natural_classes_new(system, arr.items, (size_t)arr.count, &nc, &failed);
    if (status != MK_OK) {
        char position[64];

        if (status == MK_ERR_OOM || (Py_ssize_t)failed >= arr.count) {
            status_error(status, "NaturalClasses");
        } else {
            snprintf(position, sizeof(position), "inventory[%zu]", failed);
            grapheme_error(status, "NaturalClasses", arr.items[failed], position);
        }
        nc = NULL;
        goto done;
    }
    n = mk_natural_classes_segment_count(nc);
    segments = PyList_New((Py_ssize_t)n);
    classes = PyList_New((Py_ssize_t)mk_natural_classes_count(nc));
    counts = PyList_New((Py_ssize_t)(n * n));
    if (segments == NULL || classes == NULL || counts == NULL) {
        goto done;
    }
    for (i = 0; i < n; i++) {
        PyObject *item = PyUnicode_FromString(mk_natural_classes_segment(nc, i));
        if (item == NULL || py_list_set_steal(segments, (Py_ssize_t)i, item) < 0) {
            goto done;
        }
    }
    for (k = 0; k < mk_natural_classes_count(nc); k++) {
        mk_string_list *members = NULL;
        mk_string_list *features = NULL;
        PyObject *pm = NULL;
        PyObject *pf = NULL;
        PyObject *pair;

        status = mk_natural_classes_members(nc, k, &members);
        if (status == MK_OK) {
            status = mk_natural_classes_features(nc, k, &features);
        }
        if (status != MK_OK) {
            mk_string_list_free(members);
            status_error(status, "natural_classes");
            goto done;
        }
        pm = py_string_list_to_list(members);
        pf = py_string_list_to_list(features);
        mk_string_list_free(members);
        mk_string_list_free(features);
        pair = (pm != NULL && pf != NULL) ? Py_BuildValue("(NN)", pm, pf) : NULL;
        if (pair == NULL) {
            if (pm == NULL || pf == NULL) {
                Py_XDECREF(pm);
                Py_XDECREF(pf);
            }
            goto done;
        }
        if (py_list_set_steal(classes, (Py_ssize_t)k, pair) < 0) {
            goto done;
        }
    }
    for (i = 0; i < n; i++) {
        for (j = 0; j < n; j++) {
            mk_natural_class_similarity sim;
            PyObject *t;

            mk_natural_class_similarity_init(&sim);
            status = mk_natural_classes_similarity(nc, mk_natural_classes_segment(nc, i), mk_natural_classes_segment(nc, j), &sim);
            if (status != MK_OK) {
                status_error(status, "natural_classes");
                goto done;
            }
            t = Py_BuildValue("(nnn)", (Py_ssize_t)sim.shared, (Py_ssize_t)sim.only_a, (Py_ssize_t)sim.only_b);
            if (t == NULL || py_list_set_steal(counts, (Py_ssize_t)(i * n + j), t) < 0) {
                goto done;
            }
        }
    }
    result = Py_BuildValue("(OOO)", segments, classes, counts);

done:
    Py_XDECREF(segments);
    Py_XDECREF(classes);
    Py_XDECREF(counts);
    mk_natural_classes_free(nc);
    py_str_array_clear(&arr);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_distance(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {
        "a", "b", "system", "node_weights", "registry", "missing", "unknown", "inapplicable", NULL
    };
    PyObject *a_obj;
    PyObject *b_obj;
    PyObject *system_obj = Py_None;
    PyObject *node_weights_obj = Py_None;
    PyObject *registry_obj = Py_None;
    PyObject *missing_obj = Py_None;
    PyObject *unknown_obj = Py_None;
    PyObject *inapplicable_obj = Py_None;
    mk_missing_policy missing = MK_MISSING_DEFAULT;
    mk_missing_policy unknown = MK_MISSING_DEFAULT;
    mk_missing_policy inapplicable = MK_MISSING_DEFAULT;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *a = NULL;
    const char *b = NULL;
    const char *system_name = mk_default_system();
    const char *node_weights = NULL;
    mk_registry *registry;
    const mk_system *system;
    double distance = 0.0;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "OO|OOOOOO:distance", keywords,
            &a_obj, &b_obj, &system_obj, &node_weights_obj, &registry_obj, &missing_obj,
            &unknown_obj, &inapplicable_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, a_obj, "a", &a) < 0 ||
        py_utf8_take(&bag, b_obj, "b", &b) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0 ||
        py_node_weights(&bag, node_weights_obj, "distance", &node_weights) < 0 ||
        py_missing_policy(&bag, missing_obj, "distance", &missing) < 0 ||
        py_cell_policy(&bag, unknown_obj, "unknown", "distance", &unknown) < 0 ||
        py_cell_policy(&bag, inapplicable_obj, "inapplicable", "distance", &inapplicable) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "distance");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "distance");
    if (system == NULL) {
        goto done;
    }
    {
        mk_score_options options;

        mk_score_options_init(&options);
        options.node_weights = node_weights;
        options.missing = missing;
        options.unknown = unknown;
        options.inapplicable = inapplicable;
        status = mk_system_segment_distance(system, a, b, &options, &distance);
    }
    if (status != MK_OK) {
        pair_error(system, status, "distance", a, b);
        goto done;
    }
    result = PyFloat_FromDouble(distance);

done:
    py_utf8_args_clear(&bag);
    return result;
}

/* Resolves every item of `arr` as a segment of `system`, raising with the
 * first the system cannot read. On 0 the caller frees the `arr->count`
 * segments (mk_segment_free) and the array (PyMem_Free). */
static int py_segments_new(
    const mk_system *system, const py_str_array *arr, const char *where, const char *name, mk_segment ***out
)
{
    mk_segment **segments = (mk_segment **)PyMem_Calloc((size_t)arr->count + 1, sizeof(*segments));
    Py_ssize_t i;

    *out = NULL;
    if (segments == NULL) {
        PyErr_NoMemory();
        return -1;
    }
    for (i = 0; i < arr->count; i++) {
        mk_status status = mk_segment_new(system, arr->items[i], &segments[i]);

        if (status != MK_OK) {
            char position[64];

            snprintf(position, sizeof(position), "%s[%zd]", name, i);
            grapheme_error(status, where, arr->items[i], position);
            while (i > 0) {
                mk_segment_free(segments[--i]);
            }
            PyMem_Free(segments);
            return -1;
        }
    }
    *out = segments;
    return 0;
}

static void py_segments_free(mk_segment **segments, Py_ssize_t count)
{
    Py_ssize_t i;

    if (segments == NULL) {
        return;
    }
    for (i = 0; i < count; i++) {
        mk_segment_free(segments[i]);
    }
    PyMem_Free(segments);
}

/* distance_matrix(segments, other=None, system=None, node_weights=None,
 * missing=None, registry=None, unknown=None, inapplicable=None) -> list of
 * rows: every segment against every one of `other` (or of `segments`). Each
 * grapheme is resolved once, and the scoring runs without the GIL. */
static PyObject *py_distance_matrix(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {
        "segments", "other", "system", "node_weights", "missing", "registry",
        "unknown", "inapplicable", NULL
    };
    PyObject *rows_obj;
    PyObject *columns_obj = Py_None;
    PyObject *system_obj = Py_None;
    PyObject *weights_obj = Py_None;
    PyObject *missing_obj = Py_None;
    PyObject *registry_obj = Py_None;
    PyObject *unknown_obj = Py_None;
    PyObject *inapplicable_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    py_str_array rows = {NULL, NULL, NULL, 0};
    py_str_array columns = {NULL, NULL, NULL, 0};
    const char *system_name = mk_default_system();
    mk_score_options options;
    mk_registry *registry;
    const mk_system *system;
    mk_segment **row_segments = NULL;
    mk_segment **column_segments = NULL;
    double *values = NULL;
    Py_ssize_t row_count;
    Py_ssize_t column_count;
    Py_ssize_t i;
    Py_ssize_t j;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    mk_score_options_init(&options);
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OOOOOOO:distance_matrix", keywords,
            &rows_obj, &columns_obj, &system_obj, &weights_obj, &missing_obj, &registry_obj,
            &unknown_obj, &inapplicable_obj
        )) {
        return NULL;
    }
    if (PyUnicode_Check(rows_obj) || PyUnicode_Check(columns_obj)) {
        PyErr_SetString(PyExc_TypeError, "distance_matrix: segments must be a sequence of str, not a str");
        return NULL;
    }
    if (py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0 ||
        py_node_weights(&bag, weights_obj, "distance_matrix", &options.node_weights) < 0 ||
        py_missing_policy(&bag, missing_obj, "distance_matrix", &options.missing) < 0 ||
        py_cell_policy(&bag, unknown_obj, "unknown", "distance_matrix", &options.unknown) < 0 ||
        py_cell_policy(&bag, inapplicable_obj, "inapplicable", "distance_matrix", &options.inapplicable) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "distance_matrix");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "distance_matrix");
    if (system == NULL) {
        goto done;
    }
    if (py_str_array_init(&rows, rows_obj, "segments") < 0 ||
        (columns_obj != Py_None && py_str_array_init(&columns, columns_obj, "other") < 0)) {
        goto done;
    }
    if (py_segments_new(system, &rows, "distance_matrix", "segments", &row_segments) < 0 ||
        (columns_obj != Py_None &&
         py_segments_new(system, &columns, "distance_matrix", "other", &column_segments) < 0)) {
        goto done;
    }
    row_count = rows.count;
    column_count = columns_obj != Py_None ? columns.count : rows.count;
    if (row_count > 0 && column_count > PY_SSIZE_T_MAX / (Py_ssize_t)sizeof(double) / row_count) {
        PyErr_NoMemory();
        goto done;
    }
    values = (double *)PyMem_Malloc((size_t)(row_count * column_count + 1) * sizeof(*values));
    if (values == NULL) {
        PyErr_NoMemory();
        goto done;
    }
    Py_BEGIN_ALLOW_THREADS
        status = mk_segment_distance_matrix(
            (const mk_segment *const *)row_segments, (size_t)row_count,
            (const mk_segment *const *)column_segments, (size_t)column_count,
            &options, values, NULL
        );
    Py_END_ALLOW_THREADS if (status != MK_OK)
    {
        status_error(status, "distance_matrix");
        goto done;
    }
    result = PyList_New(row_count);
    if (result == NULL) {
        goto done;
    }
    for (i = 0; i < row_count; i++) {
        PyObject *row = PyList_New(column_count);

        if (row == NULL || py_list_set_steal(result, i, row) < 0) {
            Py_CLEAR(result);
            goto done;
        }
        for (j = 0; j < column_count; j++) {
            PyObject *value = PyFloat_FromDouble(values[i * column_count + j]);

            if (value == NULL || py_list_set_steal(row, j, value) < 0) {
                Py_CLEAR(result);
                goto done;
            }
        }
    }

done:
    PyMem_Free(values);
    py_segments_free(row_segments, rows.count);
    py_segments_free(column_segments, columns.count);
    py_str_array_clear(&rows);
    py_str_array_clear(&columns);
    py_utf8_args_clear(&bag);
    return result;
}

/* Feature distance is a property of the compiled geometry, which every system
 * shares, so it takes no system. Accepting one and ignoring it would tell a
 * caller passing system="phoible" nothing about having been given
 * merkmal-default numbers. */
static PyObject *py_feature_distance(PyObject *self, PyObject *args)
{
    PyObject *a_obj;
    PyObject *b_obj;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *a = NULL;
    const char *b = NULL;
    int distance = 0;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTuple(args, "OO:feature_distance", &a_obj, &b_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, a_obj, "feat_a", &a) < 0 ||
        py_utf8_take(&bag, b_obj, "feat_b", &b) < 0) {
        goto done;
    }
    status = mk_feature_distance(a, b, &distance);
    if (status != MK_OK) {
        status_error(status, "feature_distance");
        goto done;
    }
    result = PyLong_FromLong(distance);

done:
    py_utf8_args_clear(&bag);
    return result;
}

/* Scores two caller-supplied feature sets against the compiled geometry,
 * without a system, a registry, or a grapheme that has to resolve. It is the
 * only way to exercise a scoring rule in isolation, which is why the geometry
 * fixtures are keyed by feature sets rather than by segments. */
static PyObject *py_sound_distance(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"features_a", "features_b", "node_weights", NULL};
    PyObject *a_obj;
    PyObject *b_obj;
    PyObject *node_weights_obj = Py_None;
    py_str_array a = {NULL, NULL, NULL, 0};
    py_str_array b = {NULL, NULL, NULL, 0};
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *node_weights = NULL;
    double distance = 0.0;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "OO|O:sound_distance", keywords,
            &a_obj, &b_obj, &node_weights_obj
        )) {
        return NULL;
    }
    if (py_node_weights(&bag, node_weights_obj, "sound_distance", &node_weights) < 0) {
        goto done;
    }
    if (py_str_array_init(&a, a_obj, "features_a") < 0 ||
        py_str_array_init(&b, b_obj, "features_b") < 0) {
        goto done;
    }
    {
        mk_feature_view a_view;
        mk_feature_view b_view;

        a_view.features = a.items;
        a_view.count = (size_t)a.count;
        b_view.features = b.items;
        b_view.count = (size_t)b.count;
        mk_score_options options;

        mk_score_options_init(&options);
        options.node_weights = node_weights;
        status = mk_sound_distance(a_view, b_view, &options, &distance);
    }
    if (status != MK_OK) {
        status_error(status, "sound_distance");
        goto done;
    }
    result = PyFloat_FromDouble(distance);

done:
    py_str_array_clear(&a);
    py_str_array_clear(&b);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_normalize(PyObject *self, PyObject *args)
{
    PyObject *grapheme_obj;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *grapheme = NULL;
    char *normalized = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTuple(args, "O:normalize", &grapheme_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0) {
        goto done;
    }
    status = mk_normalize_grapheme(grapheme, &normalized);
    if (status != MK_OK) {
        status_error(status, "normalize");
        goto done;
    }
    result = PyUnicode_FromString(normalized);
    mk_string_free(normalized);

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_ascii_chao_digits(PyObject *self, PyObject *args)
{
    PyObject *text_obj;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *text = NULL;
    char *converted = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTuple(args, "O:ascii_chao_digits", &text_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, text_obj, "text", &text) < 0) {
        goto done;
    }
    status = mk_ascii_chao_digits(text, &converted);
    if (status != MK_OK) {
        status_error(status, "ascii_chao_digits");
        goto done;
    }
    result = PyUnicode_FromString(converted);
    mk_string_free(converted);

done:
    py_utf8_args_clear(&bag);
    return result;
}

/* mk_tokenize_ipa and mk_tokenize_ipa_merged have the same shape, so one body
 * serves both; which one runs is the caller's choice. */
static PyObject *py_segment_with(
    PyObject *args,
    mk_status (*segment)(const char *, mk_string_list **),
    const char *context
)
{
    PyObject *ipa_obj;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *ipa = NULL;
    mk_string_list *segments = NULL;
    PyObject *result = NULL;
    mk_status status;

    if (!PyArg_ParseTuple(args, "O", &ipa_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, ipa_obj, "ipa", &ipa) < 0) {
        goto done;
    }
    status = segment(ipa, &segments);
    if (status != MK_OK) {
        status_error(status, context);
        goto done;
    }
    result = py_string_list_to_list(segments);
    mk_string_list_free(segments);

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_segment_ipa(PyObject *self, PyObject *args)
{
    (void)self;
    return py_segment_with(args, mk_tokenize_ipa, "segment_ipa");
}

static PyObject *py_segment_ipa_merged(PyObject *self, PyObject *args)
{
    (void)self;
    return py_segment_with(args, mk_tokenize_ipa_merged, "segment_ipa_merged");
}

static PyObject *py_system_segment_ipa(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"ipa", "system", "registry", NULL};
    PyObject *ipa_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *ipa = NULL;
    const char *system_name = mk_default_system();
    mk_registry *registry;
    const mk_system *system;
    mk_string_list *segments = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|OO:system_segment_ipa", keywords,
            &ipa_obj, &system_obj, &registry_obj
        )) {
        return NULL;
    }
    if (py_utf8_take(&bag, ipa_obj, "ipa", &ipa) < 0 ||
        py_utf8_take_optional(&bag, system_obj, "system", &system_name) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "system_segment_ipa");
    if (registry == NULL) {
        goto done;
    }
    system = resolve_system(registry, system_name, "system_segment_ipa");
    if (system == NULL) {
        goto done;
    }
    status = mk_system_tokenize_ipa(system, ipa, &segments);
    if (status != MK_OK) {
        status_error(status, "system_segment_ipa");
        goto done;
    }
    result = py_string_list_to_list(segments);
    mk_string_list_free(segments);

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_split_tone(PyObject *self, PyObject *args)
{
    PyObject *segment_obj;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *segment = NULL;
    char *base = NULL;
    char *tone = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTuple(args, "O:split_tone", &segment_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, segment_obj, "segment", &segment) < 0) {
        goto done;
    }
    status = mk_split_tone(segment, &base, &tone);
    if (status != MK_OK) {
        status_error(status, "split_tone");
        goto done;
    }
    /* An untoned segment yields None for the tone, not an empty string, so
     * "has no tone" and "has an empty tone" cannot be confused. */
    result = Py_BuildValue("(sz)", base, tone);
    mk_string_free(base);
    mk_string_free(tone);

done:
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_merge_tone_digits(PyObject *self, PyObject *args)
{
    PyObject *segments_obj;
    py_str_array input = {NULL, NULL, NULL, 0};
    mk_string_list *segments = NULL;
    mk_string_list *merged = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTuple(args, "O:merge_tone_digits", &segments_obj)) {
        return NULL;
    }
    if (py_str_array_init(&input, segments_obj, "segments") < 0) {
        return NULL;
    }
    status = mk_string_list_new(input.items, (size_t)input.count, &segments);
    if (status != MK_OK) {
        status_error(status, "merge_tone_digits");
        goto done;
    }
    status = mk_merge_tone_digits(segments, &merged);
    if (status != MK_OK) {
        status_error(status, "merge_tone_digits");
        goto done;
    }
    result = py_string_list_to_list(merged);

done:
    mk_string_list_free(segments);
    mk_string_list_free(merged);
    py_str_array_clear(&input);
    return result;
}

static PyObject *py_registry_new(PyObject *self, PyObject *args)
{
    mk_registry *registry = NULL;
    mk_status status;

    (void)self;
    (void)args;

    status = mk_registry_new_builtin(&registry);
    if (status != MK_OK) {
        return status_error(status, "Registry");
    }
    return PyCapsule_New(registry, registry_capsule_name, registry_capsule_destructor);
}

static PyObject *py_add_model_text(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"model_text", "registry", NULL};
    PyObject *text_obj;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *text = NULL;
    mk_registry *registry;
    char *diagnostic = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;

    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "O|O:add_model_text", keywords, &text_obj, &registry_obj
        )) {
        return NULL;
    }
    /* Deliberately no default. Every other call may fall back to the shared
     * registry because none of them change it; this one would, and every other
     * caller in the process would see the new system appear. */
    if (registry_obj == Py_None) {
        PyErr_SetString(
            PyExc_ValueError,
            "add_model_text requires an explicit registry, because the default one is "
            "shared process-wide; construct a merkmal.Registry()"
        );
        return NULL;
    }
    if (py_utf8_take(&bag, text_obj, "model_text", &text) < 0) {
        goto done;
    }
    registry = resolve_registry(registry_obj, "add_model_text");
    if (registry == NULL) {
        goto done;
    }
    const char *registered_name = NULL;
    status = mk_registry_add_model_text(
        registry, text, strlen(text), &registered_name, &diagnostic
    );
    if (status != MK_OK) {
        /* The diagnostic names the offending line and token; without it the
         * caller only learns that something in the model was wrong. Either way
         * the exception type comes from the status. */
        status_error_detail(status, "add_model_text", diagnostic);
        mk_string_free(diagnostic);
        goto done;
    }
    mk_string_free(diagnostic);
    result = PyUnicode_FromString(registered_name);

done:
    py_utf8_args_clear(&bag);
    return result;
}

/* Abstract segments. A bundle crosses the boundary as its canonical text, so
 * Python holds no C object: each call parses, works, and frees. */

static const mk_system *py_bundle_system(
    PyObject *system_obj,
    PyObject *registry_obj,
    py_utf8_args *bag,
    const char *context
)
{
    const char *system_name = mk_default_system();
    mk_registry *registry;

    if (py_utf8_take_optional(bag, system_obj, "system", &system_name) < 0) {
        return NULL;
    }
    registry = resolve_registry(registry_obj, context);
    if (registry == NULL) {
        return NULL;
    }
    return resolve_system(registry, system_name, context);
}

static PyObject *py_bundle_text_result(mk_bundle *bundle, const char *context)
{
    char *text = NULL;
    mk_status status = mk_bundle_to_text(bundle, &text);
    PyObject *result;

    if (status != MK_OK) {
        status_error(status, context);
        return NULL;
    }
    result = PyUnicode_FromString(text);
    mk_string_free(text);
    return result;
}

static PyObject *py_bundle_columns(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"system", "registry", NULL};
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const mk_system *system;
    mk_bundle *bundle = NULL;
    PyObject *result = NULL;
    size_t count = 0;
    size_t i;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|OO:bundle_columns", keywords, &system_obj, &registry_obj)) {
        return NULL;
    }
    system = py_bundle_system(system_obj, registry_obj, &bag, "bundle_columns");
    if (system == NULL) {
        goto done;
    }
    status = mk_bundle_new(system, &bundle);
    if (status == MK_OK) {
        status = mk_bundle_column_count(bundle, &count);
    }
    if (status != MK_OK) {
        status_error(status, "bundle_columns");
        goto done;
    }
    result = PyList_New((Py_ssize_t)count);
    if (result == NULL) {
        goto done;
    }
    for (i = 0; i < count; i++) {
        const char *name = NULL;
        mk_string_list *values = NULL;
        PyObject *pair;
        PyObject *as_list;

        status = mk_bundle_column_name(bundle, i, &name);
        if (status == MK_OK) {
            status = mk_bundle_column_values(bundle, name, &values);
        }
        if (status != MK_OK) {
            status_error(status, "bundle_columns");
            Py_CLEAR(result);
            goto done;
        }
        as_list = py_string_list_to_list(values);
        mk_string_list_free(values);
        if (as_list == NULL) {
            Py_CLEAR(result);
            goto done;
        }
        pair = Py_BuildValue("(sN)", name, as_list);
        if (pair == NULL || py_list_set_steal(result, (Py_ssize_t)i, pair) < 0) {
            Py_CLEAR(result);
            goto done;
        }
    }
done:
    mk_bundle_free(bundle);
    py_utf8_args_clear(&bag);
    return result;
}

/* bundle_parse(text, system=None, registry=None) -> canonical text. Also how a
 * grapheme becomes a bundle: bundle_parse(grapheme, from_grapheme=True). */
static PyObject *py_bundle_parse(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"text", "system", "registry", "from_grapheme", NULL};
    PyObject *text_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    int from_grapheme = 0;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *text = NULL;
    const char *context;
    const mk_system *system;
    mk_bundle *bundle = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|OOp:bundle_parse", keywords, &text_obj, &system_obj, &registry_obj, &from_grapheme)) {
        return NULL;
    }
    context = from_grapheme ? "AbstractSegment.from_grapheme" : "AbstractSegment";
    if (py_utf8_take(&bag, text_obj, "text", &text) < 0) {
        goto done;
    }
    system = py_bundle_system(system_obj, registry_obj, &bag, context);
    if (system == NULL) {
        goto done;
    }
    if (from_grapheme) {
        status = mk_bundle_from_grapheme(system, text, &bundle);
        if (status != MK_OK) {
            grapheme_error(status, context, text, NULL);
            goto done;
        }
    } else {
        char *diagnostic = NULL;

        status = mk_bundle_from_text(system, text, &bundle, &diagnostic);
        if (status != MK_OK) {
            status_error_detail(status, context, diagnostic);
            mk_string_free(diagnostic);
            goto done;
        }
    }
    result = py_bundle_text_result(bundle, context);
done:
    mk_bundle_free(bundle);
    py_utf8_args_clear(&bag);
    return result;
}

/* weight_presets() -> list[str]: the compiled-in preset names, in table order. */
static PyObject *py_weight_presets(PyObject *self, PyObject *args)
{
    mk_string_list *names = NULL;
    PyObject *result;
    mk_status status;

    (void)self;
    (void)args;
    status = mk_weight_presets(&names);
    if (status != MK_OK) {
        return status_error(status, "weight_presets");
    }
    result = py_string_list_to_list(names);
    mk_string_list_free(names);
    return result;
}

static PyObject *py_bundle_compare(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"a", "b", "system", "registry", "node_weights", NULL};
    PyObject *a_obj;
    PyObject *b_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    PyObject *weights_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *a_text = NULL;
    const char *b_text = NULL;
    const char *weights = NULL;
    const mk_system *system;
    mk_bundle *a = NULL;
    mk_bundle *b = NULL;
    mk_bundle_comparison cmp;
    mk_score_options options;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    mk_bundle_comparison_init(&cmp);
    mk_score_options_init(&options);
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO|OOO:bundle_compare", keywords, &a_obj, &b_obj, &system_obj, &registry_obj, &weights_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, a_obj, "a", &a_text) < 0 ||
        py_utf8_take(&bag, b_obj, "b", &b_text) < 0 ||
        py_node_weights(&bag, weights_obj, "AbstractSegment.compare", &weights) < 0) {
        goto done;
    }
    system = py_bundle_system(system_obj, registry_obj, &bag, "AbstractSegment.compare");
    if (system == NULL) {
        goto done;
    }
    status = mk_bundle_from_text(system, a_text, &a, NULL);
    if (status == MK_OK) {
        status = mk_bundle_from_text(system, b_text, &b, NULL);
    }
    if (status == MK_OK) {
        options.node_weights = weights;
        status = mk_bundle_compare(a, b, &options, &cmp);
    }
    if (status != MK_OK) {
        status_error(status, "AbstractSegment.compare");
        goto done;
    }
    result = Py_BuildValue("(ddddz)", cmp.distance, cmp.coverage, cmp.minimum, cmp.maximum, mk_comparability_string(cmp.comparability));
done:
    mk_bundle_free(a);
    mk_bundle_free(b);
    py_utf8_args_clear(&bag);
    return result;
}

static PyObject *py_bundle_compatible(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"text", "grapheme", "system", "registry", NULL};
    PyObject *text_obj;
    PyObject *grapheme_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *text = NULL;
    const char *grapheme = NULL;
    const mk_system *system;
    mk_bundle *bundle = NULL;
    bool compatible = false;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO|OO:bundle_compatible", keywords, &text_obj, &grapheme_obj, &system_obj, &registry_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, text_obj, "text", &text) < 0 ||
        py_utf8_take(&bag, grapheme_obj, "grapheme", &grapheme) < 0) {
        goto done;
    }
    system = py_bundle_system(system_obj, registry_obj, &bag, "AbstractSegment.compatible");
    if (system == NULL) {
        goto done;
    }
    status = mk_bundle_from_text(system, text, &bundle, NULL);
    if (status != MK_OK) {
        status_error(status, "AbstractSegment.compatible");
        goto done;
    }
    status = mk_bundle_compatible(bundle, grapheme, &compatible);
    if (status != MK_OK) {
        grapheme_error(status, "AbstractSegment.compatible", grapheme, NULL);
        goto done;
    }
    result = PyBool_FromLong(compatible ? 1 : 0);
done:
    mk_bundle_free(bundle);
    py_utf8_args_clear(&bag);
    return result;
}

/* bundle_compatible_graphemes(text, system=None, registry=None, anchors=None):
 * the compatible inventory graphemes, ranked by mean dissimilarity to the
 * anchors (a sequence of str), or in inventory order with none. */
static PyObject *py_bundle_compatible_graphemes(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"text", "system", "registry", "anchors", NULL};
    PyObject *text_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    PyObject *anchors_obj = Py_None;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    py_str_array anchors = {NULL, NULL, NULL, 0};
    const char *text = NULL;
    const mk_system *system;
    mk_bundle *bundle = NULL;
    mk_string_list *graphemes = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|OOO:bundle_compatible_graphemes", keywords, &text_obj, &system_obj, &registry_obj, &anchors_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, text_obj, "text", &text) < 0) {
        goto done;
    }
    if (anchors_obj != Py_None && py_str_array_init(&anchors, anchors_obj, "anchor") < 0) {
        goto done;
    }
    system = py_bundle_system(system_obj, registry_obj, &bag, "AbstractSegment.compatible_graphemes");
    if (system == NULL) {
        goto done;
    }
    status = mk_bundle_from_text(system, text, &bundle, NULL);
    if (status == MK_OK) {
        status = mk_bundle_compatible_graphemes(bundle, anchors.items, (size_t)anchors.count, &graphemes);
    }
    if (status != MK_OK) {
        size_t i;

        /* An anchor the system cannot read, named; any other failure plain. */
        for (i = 0; grapheme_problem(status) != NULL && i < (size_t)anchors.count; i++) {
            mk_diagnosis diagnosis;

            mk_diagnosis_init(&diagnosis);
            if (mk_system_diagnose(system, anchors.items[i], &diagnosis) == MK_OK && diagnosis.status != MK_OK) {
                grapheme_error(diagnosis.status, "AbstractSegment.compatible_graphemes", anchors.items[i], "anchor");
                goto done;
            }
        }
        status_error(status, "AbstractSegment.compatible_graphemes");
        goto done;
    }
    result = py_string_list_to_list(graphemes);
done:
    mk_string_list_free(graphemes);
    mk_bundle_free(bundle);
    py_str_array_clear(&anchors);
    py_utf8_args_clear(&bag);
    return result;
}

/* Raises for a failed call over a list of graphemes, naming the first one
 * that failed when the library says which. */
static void py_graphemes_error(mk_status status, const char *context, const py_str_array *arr, size_t failed)
{
    char position[64];

    if (status == MK_ERR_OOM || (Py_ssize_t)failed >= arr->count) {
        status_error(status, context);
        return;
    }
    snprintf(position, sizeof(position), "graphemes[%zu]", failed);
    grapheme_error(status, context, arr->items[failed], position);
}

/* Parses (graphemes, system=None, registry=None) for the set queries. The
 * caller clears `arr` and `bag`. */
static const mk_system *py_set_query_args(
    PyObject *args,
    PyObject *kwargs,
    const char *format,
    const char *context,
    py_str_array *arr,
    py_utf8_args *bag
)
{
    static char *keywords[] = {"graphemes", "system", "registry", NULL};
    PyObject *graphemes_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, format, keywords, &graphemes_obj, &system_obj, &registry_obj)) {
        return NULL;
    }
    if (py_str_array_init(arr, graphemes_obj, "graphemes") < 0) {
        return NULL;
    }
    if (arr->count == 0) {
        PyErr_Format(PyExc_ValueError, "%s: no graphemes", context);
        return NULL;
    }
    return py_bundle_system(system_obj, registry_obj, bag, context);
}

/* matching(query, system=None, exact=False, registry=None) -> list[str] */
static PyObject *py_matching(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *keywords[] = {"query", "system", "exact", "registry", NULL};
    PyObject *query_obj;
    PyObject *system_obj = Py_None;
    PyObject *registry_obj = Py_None;
    int exact = 0;
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    const char *query = NULL;
    const mk_system *system;
    mk_string_list *graphemes = NULL;
    PyObject *result = NULL;
    mk_status status;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|OpO:matching", keywords, &query_obj, &system_obj, &exact, &registry_obj)) {
        return NULL;
    }
    if (py_utf8_take(&bag, query_obj, "query", &query) < 0) {
        goto done;
    }
    system = py_bundle_system(system_obj, registry_obj, &bag, "matching");
    if (system == NULL) {
        goto done;
    }
    {
        char *diagnostic = NULL;

        status = mk_system_matching(system, query, exact != 0, &graphemes, &diagnostic);
        if (status != MK_OK) {
            status_error_detail(status, "matching", diagnostic);
            mk_string_free(diagnostic);
            goto done;
        }
    }
    result = py_string_list_to_list(graphemes);
done:
    mk_string_list_free(graphemes);
    py_utf8_args_clear(&bag);
    return result;
}

/* bundle_covering(graphemes, system=None, registry=None) -> canonical text */
static PyObject *py_bundle_covering(PyObject *self, PyObject *args, PyObject *kwargs)
{
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    py_str_array arr = {NULL, NULL, NULL, 0};
    const mk_system *system;
    mk_bundle *bundle = NULL;
    PyObject *result = NULL;
    size_t failed = 0;
    mk_status status;

    (void)self;
    system = py_set_query_args(args, kwargs, "O|OO:covering", "AbstractSegment.covering", &arr, &bag);
    if (system == NULL) {
        goto done;
    }
    status = mk_bundle_covering(system, arr.items, (size_t)arr.count, &bundle, &failed);
    if (status != MK_OK) {
        py_graphemes_error(status, "AbstractSegment.covering", &arr, failed);
        goto done;
    }
    result = py_bundle_text_result(bundle, "AbstractSegment.covering");
done:
    mk_bundle_free(bundle);
    py_str_array_clear(&arr);
    py_utf8_args_clear(&bag);
    return result;
}

/* shared_features(graphemes, system=None, registry=None) -> list[(column, value)] */
static PyObject *py_shared_features(PyObject *self, PyObject *args, PyObject *kwargs)
{
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    py_str_array arr = {NULL, NULL, NULL, 0};
    const mk_system *system;
    mk_string_list *shared = NULL;
    PyObject *result = NULL;
    size_t failed = 0;
    size_t i;
    mk_status status;

    (void)self;
    system = py_set_query_args(args, kwargs, "O|OO:shared_features", "shared_features", &arr, &bag);
    if (system == NULL) {
        goto done;
    }
    status = mk_system_shared_features(system, arr.items, (size_t)arr.count, &shared, &failed);
    if (status != MK_OK) {
        py_graphemes_error(status, "shared_features", &arr, failed);
        goto done;
    }
    result = PyList_New((Py_ssize_t)mk_string_list_size(shared));
    for (i = 0; result != NULL && i < mk_string_list_size(shared); i++) {
        const char *item = mk_string_list_get(shared, i);
        const char *eq = strchr(item, '=');
        PyObject *pair = eq == NULL ? NULL : Py_BuildValue("(s#s)", item, (Py_ssize_t)(eq - item), eq + 1);

        if (pair == NULL || py_list_set_steal(result, (Py_ssize_t)i, pair) < 0) {
            if (pair == NULL && !PyErr_Occurred()) {
                status_error(MK_ERR_PARSE, "shared_features");
            }
            Py_CLEAR(result);
        }
    }
done:
    mk_string_list_free(shared);
    py_str_array_clear(&arr);
    py_utf8_args_clear(&bag);
    return result;
}

/* minimal_matrix(graphemes, system=None, registry=None) ->
 * (segments, columns, rows, method, groups): rows a list of cell tuples, one
 * per segment; groups a list of tuples of segments. */
static PyObject *py_minimal_matrix(PyObject *self, PyObject *args, PyObject *kwargs)
{
    py_utf8_args bag = {{{NULL, NULL}}, 0};
    py_str_array arr = {NULL, NULL, NULL, 0};
    const mk_system *system;
    mk_minimal_matrix *m = NULL;
    PyObject *segments = NULL;
    PyObject *columns = NULL;
    PyObject *rows = NULL;
    PyObject *groups = NULL;
    PyObject *result = NULL;
    size_t failed = 0;
    size_t nseg;
    size_t ncol;
    size_t i;
    size_t j;
    mk_status status;

    (void)self;
    system = py_set_query_args(args, kwargs, "O|OO:minimal_matrix", "minimal_matrix", &arr, &bag);
    if (system == NULL) {
        goto done;
    }
    status = mk_minimal_matrix_new(system, arr.items, (size_t)arr.count, &m, &failed);
    if (status != MK_OK) {
        py_graphemes_error(status, "minimal_matrix", &arr, failed);
        goto done;
    }
    nseg = mk_minimal_matrix_segment_count(m);
    ncol = mk_minimal_matrix_column_count(m);
    segments = PyList_New((Py_ssize_t)nseg);
    columns = PyTuple_New((Py_ssize_t)ncol);
    rows = PyList_New((Py_ssize_t)nseg);
    groups = PyList_New((Py_ssize_t)mk_minimal_matrix_group_count(m));
    if (segments == NULL || columns == NULL || rows == NULL || groups == NULL) {
        goto done;
    }
    for (j = 0; j < ncol; j++) {
        PyObject *name = PyUnicode_FromString(mk_minimal_matrix_column(m, j));
        if (name == NULL || PyTuple_SetItem(columns, (Py_ssize_t)j, name) < 0) {
            goto done;
        }
    }
    for (i = 0; i < nseg; i++) {
        PyObject *segment = PyUnicode_FromString(mk_minimal_matrix_segment(m, i));
        PyObject *row;

        if (segment == NULL || py_list_set_steal(segments, (Py_ssize_t)i, segment) < 0) {
            goto done;
        }
        row = PyTuple_New((Py_ssize_t)ncol);
        if (row == NULL) {
            goto done;
        }
        for (j = 0; j < ncol; j++) {
            PyObject *cell = PyUnicode_FromString(mk_minimal_matrix_cell(m, i, j));
            if (cell == NULL || PyTuple_SetItem(row, (Py_ssize_t)j, cell) < 0) {
                Py_DECREF(row);
                goto done;
            }
        }
        if (py_list_set_steal(rows, (Py_ssize_t)i, row) < 0) {
            goto done;
        }
    }
    for (i = 0; i < mk_minimal_matrix_group_count(m); i++) {
        mk_string_list *members = NULL;
        PyObject *list;
        PyObject *group;

        status = mk_minimal_matrix_group(m, i, &members);
        if (status != MK_OK) {
            status_error(status, "minimal_matrix");
            goto done;
        }
        list = py_string_list_to_list(members);
        mk_string_list_free(members);
        group = list == NULL ? NULL : PyList_AsTuple(list);
        Py_XDECREF(list);
        if (group == NULL || py_list_set_steal(groups, (Py_ssize_t)i, group) < 0) {
            goto done;
        }
    }
    result = Py_BuildValue("(OOOsO)", segments, columns, rows, mk_minimal_matrix_method(m), groups);
done:
    Py_XDECREF(segments);
    Py_XDECREF(columns);
    Py_XDECREF(rows);
    Py_XDECREF(groups);
    mk_minimal_matrix_free(m);
    py_str_array_clear(&arr);
    py_utf8_args_clear(&bag);
    return result;
}

static PyMethodDef methods[] = {
    {"bundle_columns", (PyCFunction)py_bundle_columns, METH_VARARGS | METH_KEYWORDS,
     "bundle_columns(system=None, registry=None) -> list[tuple[str, list[str]]]"},
    {"bundle_parse", (PyCFunction)py_bundle_parse, METH_VARARGS | METH_KEYWORDS,
     "bundle_parse(text, system=None, registry=None, from_grapheme=False) -> str"},
    {"bundle_compare", (PyCFunction)py_bundle_compare, METH_VARARGS | METH_KEYWORDS,
     "bundle_compare(a, b, system=None, registry=None, node_weights=None) -> (distance, coverage, minimum, maximum, why)"},
    {"bundle_compatible", (PyCFunction)py_bundle_compatible, METH_VARARGS | METH_KEYWORDS,
     "bundle_compatible(text, grapheme, system=None, registry=None) -> bool"},
    {"bundle_compatible_graphemes", (PyCFunction)py_bundle_compatible_graphemes, METH_VARARGS | METH_KEYWORDS,
     "bundle_compatible_graphemes(text, system=None, registry=None, anchors=None) -> list[str]"},
    {"matching", (PyCFunction)py_matching, METH_VARARGS | METH_KEYWORDS,
     "matching(query, system=None, exact=False, registry=None) -> list[str]"},
    {"bundle_covering", (PyCFunction)py_bundle_covering, METH_VARARGS | METH_KEYWORDS,
     "bundle_covering(graphemes, system=None, registry=None) -> str"},
    {"shared_features", (PyCFunction)py_shared_features, METH_VARARGS | METH_KEYWORDS,
     "shared_features(graphemes, system=None, registry=None) -> list[tuple[str, str]]"},
    {"minimal_matrix", (PyCFunction)py_minimal_matrix, METH_VARARGS | METH_KEYWORDS,
     "minimal_matrix(graphemes, system=None, registry=None)"
     " -> (segments, columns, rows, method, groups)"},
    {"list_systems", (PyCFunction)py_list_systems, METH_VARARGS | METH_KEYWORDS,
     "List the systems in a registry."},
    {"inventory", (PyCFunction)py_inventory, METH_VARARGS | METH_KEYWORDS,
     "inventory(system=None, registry=None) -> list[str]"},
    {"diagnose", (PyCFunction)py_diagnose, METH_VARARGS | METH_KEYWORDS,
     "diagnose(grapheme, system=None, registry=None) -> dict"},
    {"reading", (PyCFunction)py_reading, METH_VARARGS | METH_KEYWORDS,
     "reading(grapheme, system=None, registry=None) -> dict"},
    {"natural_classes", (PyCFunction)py_natural_classes, METH_VARARGS | METH_KEYWORDS,
     "natural_classes(inventory, system=None, registry=None) -> (segments, classes, counts)"},
    {"candidates_compare", (PyCFunction)py_candidates_compare, METH_VARARGS | METH_KEYWORDS,
     "candidates_compare(candidates, other=None, system=None, node_weights=None,"
     " missing=None, registry=None, unknown=None, inapplicable=None) -> tuple"},
    {"compare", (PyCFunction)py_compare, METH_VARARGS | METH_KEYWORDS,
     "compare(a, b, system=None, node_weights=None, missing=None, registry=None,"
     " unknown=None, inapplicable=None) -> tuple"},
    {"distance_matrix", (PyCFunction)py_distance_matrix, METH_VARARGS | METH_KEYWORDS,
     "distance_matrix(segments, other=None, system=None, node_weights=None, missing=None,"
     " registry=None, unknown=None, inapplicable=None) -> list[list[float]]"},
    {"system_fingerprint", (PyCFunction)py_system_fingerprint,
     METH_VARARGS | METH_KEYWORDS,
     "system_fingerprint(system=None, registry=None) -> tuple[str, str]"},
    {"feature_vector", (PyCFunction)py_feature_vector, METH_VARARGS | METH_KEYWORDS,
     "feature_vector(grapheme, system=None, registry=None) -> tuple[float, ...]"},
    {"vector_labels", (PyCFunction)py_vector_labels, METH_VARARGS | METH_KEYWORDS,
     "vector_labels(system=None, registry=None) -> tuple[str, ...]"},
    {"get_features", (PyCFunction)py_get_features, METH_VARARGS | METH_KEYWORDS,
     "get_features(grapheme, system=None, registry=None) -> frozenset[str]\n\n"
     "Resolve an IPA grapheme to its phonological features in `system`."},
    {"is_segment", (PyCFunction)py_is_segment, METH_VARARGS | METH_KEYWORDS,
     "is_segment(grapheme, system=None, registry=None) -> bool\n\n"
     "Return whether `system` recognizes `grapheme` without raising on unknown input."},
    {"distance", (PyCFunction)py_distance, METH_VARARGS | METH_KEYWORDS,
     "distance(a, b, system=None, node_weights=None, missing=None, registry=None,"
     " unknown=None, inapplicable=None) -> float\n\n"
     "Return the dissimilarity in [0, 1] between two IPA graphemes."},
    {"feature_distance", py_feature_distance, METH_VARARGS,
     "feature_distance(feature_a, feature_b) -> int\n\n"
     "Return the hop count between two feature names on the geometry tree."},
    {"sound_distance", (PyCFunction)py_sound_distance, METH_VARARGS | METH_KEYWORDS,
     "sound_distance(features_a, features_b, node_weights=None) -> float\n\n"
     "Return the geometry distance in [0, 1] between two privative feature sets."},
    {"normalize", py_normalize, METH_VARARGS,
     "normalize(grapheme) -> str\n\n"
     "Normalize a UTF-8 grapheme to NFC with merkmal's IPA rewrites."},
    {"ascii_chao_digits", py_ascii_chao_digits, METH_VARARGS,
     "ascii_chao_digits(text) -> str\n\n"
     "Rewrite ASCII digits 0-5 as superscript Chao tone digits."},
    {"segment_ipa", py_segment_ipa, METH_VARARGS,
     "segment_ipa(text) -> list[str]\n\n"
     "Segment an IPA string orthographically (new token at each base letter)."},
    {"system_segment_ipa", (PyCFunction)py_system_segment_ipa, METH_VARARGS | METH_KEYWORDS,
     "system_segment_ipa(text, system=None, registry=None) -> list[str]\n\n"
     "Segment an IPA string by longest match against a system's inventory."},
    {"merge_tone_digits", py_merge_tone_digits, METH_VARARGS,
     "merge_tone_digits(segments) -> list[str]\n\n"
     "Attach standalone Chao tone tokens to the nearest preceding syllabic segment."},
    {"split_tone", py_split_tone, METH_VARARGS,
     "split_tone(segment) -> tuple[str, str | None]\n\n"
     "Split a merged segment into (base, tone); tone is None when absent."},
    {"segment_ipa_merged", py_segment_ipa_merged, METH_VARARGS,
     "segment_ipa_merged(text) -> list[str]\n\n"
     "Segment IPA orthographically and attach Chao tone digits to nuclei."},
    {"registry_new", py_registry_new, METH_NOARGS, "Create a native registry capsule."},
    {"add_model_text", (PyCFunction)py_add_model_text, METH_VARARGS | METH_KEYWORDS,
     "Add runtime model text to a registry and return its registered name."},
    {"weight_presets", py_weight_presets, METH_NOARGS,
     "weight_presets() -> list[str]"},
    {NULL, NULL, 0, NULL}
};

static void module_free(void *module)
{
    (void)module;
    mk_registry_free(default_registry);
    default_registry = NULL;
}

static struct PyModuleDef moduledef = {
    PyModuleDef_HEAD_INIT,
    "merkmal._native",
    "Native merkmal wrapper.",
    -1,
    methods,
    NULL,
    NULL,
    NULL,
    module_free
};

PyMODINIT_FUNC PyInit__native(void)
{
    PyObject *module = PyModule_Create(&moduledef);

    if (module == NULL) {
        return NULL;
    }
    mk_py_source_marker = PyErr_NewException(
        "merkmal.SourceMarkerError", PyExc_ValueError, NULL
    );
    if (mk_py_source_marker == NULL) {
        Py_DECREF(module);
        return NULL;
    }
    Py_INCREF(mk_py_source_marker);
    if (PyModule_AddObject(module, "SourceMarkerError", mk_py_source_marker) < 0) {
        Py_DECREF(mk_py_source_marker);
        Py_DECREF(module);
        return NULL;
    }

    mk_py_error = PyErr_NewException("merkmal.NativeError", NULL, NULL);
    if (mk_py_error == NULL) {
        Py_DECREF(module);
        return NULL;
    }
    Py_INCREF(mk_py_error);
    if (PyModule_AddObject(module, "NativeError", mk_py_error) < 0) {
        Py_DECREF(mk_py_error);
        Py_DECREF(module);
        return NULL;
    }
    {
        PyObject *bases = PyTuple_Pack(2, PyExc_ValueError, mk_py_error);

        if (bases == NULL) {
            Py_DECREF(module);
            return NULL;
        }
        mk_py_parse_error = PyErr_NewException("merkmal.ParseError", bases, NULL);
        Py_DECREF(bases);
    }
    if (mk_py_parse_error == NULL) {
        Py_DECREF(module);
        return NULL;
    }
    Py_INCREF(mk_py_parse_error);
    if (PyModule_AddObject(module, "ParseError", mk_py_parse_error) < 0) {
        Py_DECREF(mk_py_parse_error);
        Py_DECREF(module);
        return NULL;
    }
    if (PyModule_AddStringConstant(module, "DEFAULT_SYSTEM", mk_default_system()) < 0) {
        Py_DECREF(module);
        return NULL;
    }
    /* The linked C library's version. __version__ is the package's; the test
     * suite holds the two equal, so a release cannot bump one alone. */
    if (PyModule_AddStringConstant(module, "LIBRARY_VERSION", mk_version_string()) < 0) {
        Py_DECREF(module);
        return NULL;
    }
    if (PyModule_AddIntConstant(module, "MINIMAL_MATRIX_EXACT_LIMIT", MK_MINIMAL_MATRIX_EXACT_LIMIT) < 0 ||
        PyModule_AddIntConstant(module, "MINIMAL_MATRIX_NODE_BUDGET", MK_MINIMAL_MATRIX_NODE_BUDGET) < 0) {
        Py_DECREF(module);
        return NULL;
    }
    if (PyModule_AddStringConstant(module, "DATA_PROFILE", mk_data_profile()) < 0) {
        Py_DECREF(module);
        return NULL;
    }
    /* Normalization is compiled in, so every build carries complete NFC and
     * NFD at the Unicode version recorded here. A cache of merkmal output keys
     * on it alongside the system's semantic fingerprint. */
    if (PyModule_AddStringConstant(module, "UNICODE_VERSION", mk_unicode_version()) < 0) {
        Py_DECREF(module);
        return NULL;
    }
    return module;
}
