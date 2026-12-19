#ifndef MK_ABI_H
#define MK_ABI_H

/* The structs a caller allocates and the library reads or fills begin with
 * `size_t struct_size` (see merkmal.h, Caller-allocated structs). A struct is
 * acceptable when its size covers the layout of the first release: fields are
 * only appended, so the library reads and writes the fields it knows that fit
 * in `struct_size`, and a newer caller's larger struct keeps its later fields
 * as the caller's _init left them.
 *
 * Every such struct is at its first released layout, so that minimum is
 * sizeof. When a field is appended, the check for that struct takes the
 * offset of the field's end in the first layout instead. */

#include <stdbool.h>
#include <stddef.h>

/* Whether `p` is non-NULL and its struct_size covers the released layout. */
#define MKI_STRUCT_OK(p) ((p) != NULL && (p)->struct_size >= sizeof(*(p)))

/* Zeroes every field of `*p` the library knows, keeping struct_size. Use only
 * after MKI_STRUCT_OK. */
#define MKI_STRUCT_CLEAR(p) mki_struct_clear((p), (p)->struct_size, sizeof(*(p)))

/* Zeroes the bytes of `p` after its leading struct_size, up to the smaller of
 * `struct_size` and `known`. */
void mki_struct_clear(void *p, size_t struct_size, size_t known);

#endif
