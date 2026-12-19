#include "abi.h"

#include <string.h>

void mki_struct_clear(void *p, size_t struct_size, size_t known)
{
    size_t end = struct_size < known ? struct_size : known;

    if (p != NULL && end > sizeof(size_t)) {
        memset((unsigned char *)p + sizeof(size_t), 0, end - sizeof(size_t));
    }
}
