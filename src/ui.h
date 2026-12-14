#ifndef PHOSPHOR_UI_H
#define PHOSPHOR_UI_H

#include <stdint.h>

enum ui_status {
    UI_READY,
    UI_SAVED,
    UI_UNCHANGED,
    UI_READ_ERROR,
    UI_INVALID,
    UI_WRITE_ERROR,
    UI_VERIFY_ERROR
};

void ui_render(uint32_t *pixels, int width, int height, int stride, int wide,
               int stored, int focused, enum ui_status status);
void ui_render_icon(uint32_t *pixels, int width, int height);

#endif
