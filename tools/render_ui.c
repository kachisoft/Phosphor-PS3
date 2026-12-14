#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s icon|ntsc|pal|wide|saved|error output.ppm\n", argv[0]);
        return 1;
    }
    int icon = !strcmp(argv[1], "icon");
    int wide = !strcmp(argv[1], "wide") || !strcmp(argv[1], "saved");
    int ntsc = !strcmp(argv[1], "ntsc");
    int saved = !strcmp(argv[1], "saved");
    int error = !strcmp(argv[1], "error");
    int width = icon ? 320 : wide ? 1280 : 720;
    int height = icon ? 176 : wide ? 720 : ntsc ? 480 : 576;
    uint32_t *pixels = calloc((size_t)width * height, sizeof *pixels);
    FILE *out = fopen(argv[2], "wb");
    if (!pixels || !out) {
        free(pixels);
        if (out)
            fclose(out);
        return 1;
    }

    if (icon)
        ui_render_icon(pixels, width, height);
    else
        ui_render(pixels, width, height, width, wide, error ? -1 : !ntsc, !ntsc,
                  error ? UI_INVALID : saved ? UI_SAVED : UI_READY);

    fprintf(out, "P6\n%d %d\n255\n", width, height);
    for (int i = 0; i < width * height; ++i) {
        fputc(pixels[i] >> 16 & 255, out);
        fputc(pixels[i] >> 8 & 255, out);
        fputc(pixels[i] & 255, out);
    }
    free(pixels);
    return fclose(out) != 0;
}
