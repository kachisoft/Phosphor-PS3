#ifndef PHOSPHOR_REGISTRY_H
#define PHOSPHOR_REGISTRY_H

#include <stddef.h>
#include <stdint.h>

enum registry_result {
    REGISTRY_OK,
    REGISTRY_UNCHANGED,
    REGISTRY_READ_ERROR,
    REGISTRY_INVALID,
    REGISTRY_WRITE_ERROR,
    REGISTRY_VERIFY_ERROR
};

enum registry_result registry_find(const uint8_t *tables, size_t length,
                                   size_t *value_offset, int *standard);
enum registry_result registry_read(const char *path, int *standard);
enum registry_result registry_apply(const char *path, int standard);

#endif
