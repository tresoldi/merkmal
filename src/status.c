#include "merkmal.h"

const char *mk_status_string(mk_status status)
{
    switch (status) {
    case MK_OK:
        return "ok";
    case MK_ERR_INVALID_ARGUMENT:
        return "invalid argument";
    case MK_ERR_UNKNOWN_SYSTEM:
        return "unknown system";
    case MK_ERR_UNKNOWN_GRAPHEME:
        return "unknown grapheme";
    case MK_ERR_UNSUPPORTED_MODEL:
        return "unsupported model";
    case MK_ERR_PARSE:
        return "parse error";
    case MK_ERR_OOM:
        return "out of memory";
    case MK_ERR_SOURCE_MARKER:
        return "source markup, not a sound";
    case MK_ERR_DUPLICATE_SYSTEM:
        return "a system by that name is already registered";
    case MK_ERR_NO_TREE_PATH:
        return "feature has no path in the geometry tree";
    case MK_ERR_UNKNOWN_FEATURE:
        return "feature label unknown to the geometry";
    default:
        return "unknown status";
    }
}

const char *mk_comparability_string(mk_comparability comparability)
{
    switch (comparability) {
    case MK_CMP_OK:
        return "ok";
    case MK_CMP_CROSS_TIER:
        return "cross-tier";
    case MK_CMP_NO_SHARED_DIMENSION:
        return "no-shared-dimension";
    default:
        return "unknown comparability";
    }
}
