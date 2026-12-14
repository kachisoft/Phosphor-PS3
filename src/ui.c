#include "ui.h"

#include <math.h>
#include <stddef.h>

struct glyph {
    uint32_t offset;
    int8_t left, top;
    uint8_t width, height;
    uint16_t advance;
};

#include "font_data.h"

struct font {
    const struct glyph *glyphs;
    const uint8_t *pixels;
};

static const struct font regular = {regular_glyphs, regular_pixels};
static const struct font bold = {bold_glyphs, bold_pixels};

struct canvas {
    uint32_t *pixels;
    int width, height, stride;
    float x0, y0, sx, sy;
};

enum {
    PANEL = 0x111915,
    LINE = 0x374b40,
    GREEN = 0x84e8a7,
    PALE = 0xb7f2ce,
    TEXT = 0xd4eadd,
    LIGHT = 0xb7d7c3,
    MUTED = 0x99b9a7,
    SECONDARY = 0x90bba1,
    TILE = 0x161f19,
    TILE_EDGE = 0x496354,
    FOCUS = 0x223b2c,
    SCANLINE = 0x51906b,
    ERROR_TEXT = 0xf0bb9d
};

static float clamp(float value, float low, float high)
{
    return fminf(fmaxf(value, low), high);
}

static uint32_t blend(uint32_t back, uint32_t fore, unsigned alpha)
{
    if (alpha >= 256)
        return fore;
    unsigned inv = 256 - alpha;
    uint32_t rb = (((back & 0xff00ff) * inv + (fore & 0xff00ff) * alpha) >> 8)
                  & 0xff00ff;
    uint32_t g = (((back & 0x00ff00) * inv + (fore & 0x00ff00) * alpha) >> 8)
                 & 0x00ff00;
    return rb | g;
}

static void clear(const struct canvas *c, uint32_t color)
{
    for (int y = 0; y < c->height; ++y) {
        uint32_t *row = c->pixels + y * c->stride;
        for (int x = 0; x < c->width; ++x)
            row[x] = color;
    }
}

static void box_edge(const struct canvas *c, uint32_t *row, int left, int right,
                     float x, float w, float dy, float r, float edge, uint32_t color)
{
    for (int px = left; px < right; ++px) {
        float lx = (px + 0.5f - c->x0) / c->sx - x;
        float dx = fmaxf(r - lx, lx - (w - r));
        float distance = fmaxf(dx, dy) - r;
        if (dx > 0 && dy > 0)
            distance = sqrtf(dx * dx + dy * dy) - r;
        unsigned alpha = (unsigned)(256 * clamp(0.5f - distance * edge, 0, 1));
        if (alpha >= 256)
            row[px] = color;
        else if (alpha)
            row[px] = blend(row[px], color, alpha);
    }
}

static void box(const struct canvas *c, float x, float y, float w, float h,
                float radius, uint32_t color)
{
    float l = c->x0 + c->sx * x;
    float t = c->y0 + c->sy * y;
    int left = (int)floorf(l);
    int top = (int)floorf(t);
    int right = (int)ceilf(l + c->sx * w);
    int bottom = (int)ceilf(t + c->sy * h);
    float edge = fminf(c->sx, c->sy);
    float r = fminf(radius, 0.5f * fminf(w, h));
    float inner = fmaxf(r, 0.5f / edge);
    int first_solid = (int)ceilf(l + c->sx * inner);
    int end_solid = (int)floorf(l + c->sx * (w - inner));
    for (int py = top; py < bottom; ++py) {
        float ly = (py + 0.5f - t) / c->sy;
        float dy = fmaxf(r - ly, ly - (h - r));
        uint32_t *row = c->pixels + py * c->stride;
        if (first_solid < end_solid && dy - r <= -0.5f / edge) {
            box_edge(c, row, left, first_solid, x, w, dy, r, edge, color);
            for (int px = first_solid; px < end_solid; ++px)
                row[px] = color;
            box_edge(c, row, end_solid, right, x, w, dy, r, edge, color);
        } else {
            box_edge(c, row, left, right, x, w, dy, r, edge, color);
        }
    }
}

static void frame(const struct canvas *c, float x, float y, float w, float h,
                  float radius, float stroke, uint32_t edge, uint32_t fill)
{
    box(c, x, y, w, h, radius, edge);
    box(c, x + stroke, y + stroke, w - 2 * stroke, h - 2 * stroke,
        radius - stroke, fill);
}

static const struct glyph *get_glyph(const struct font *font, unsigned ch)
{
    if (ch < 32 || ch > 126)
        ch = '?';
    return &font->glyphs[ch - 32];
}

static float glyph_alpha(const struct font *font, const struct glyph *g, int x, int y)
{
    if (x < 0 || y < 0 || x >= g->width || y >= g->height)
        return 0;
    unsigned at = y * g->width + x;
    unsigned paired = font->pixels[g->offset + at / 2];
    return (at & 1 ? paired & 15 : paired >> 4) * (256.0f / 15.0f);
}

static void paint_glyph(const struct canvas *c, const struct font *font,
                        const struct glyph *g, float x, float y, float scale,
                        uint32_t color)
{
    if (!g->height || !g->width)
        return;
    float xs = c->sx * scale;
    float ys = c->sy * scale;
    float x0 = c->x0 + c->sx * x + xs * g->left;
    float y0 = c->y0 + c->sy * y + ys * g->top;
    int left = (int)fmaxf(0, floorf(x0 - 0.5f * xs));
    int top = (int)fmaxf(0, floorf(y0 - 0.5f * ys));
    int right = (int)fminf(c->width, ceilf(x0 + (g->width + 0.5f) * xs));
    int bottom = (int)fminf(c->height, ceilf(y0 + (g->height + 0.5f) * ys));
    for (int py = top; py < bottom; ++py) {
        float fy = (py + 0.5f - y0) / ys - 0.5f;
        int iy = (int)floorf(fy);
        float ty = fy - iy;
        uint32_t *row = c->pixels + py * c->stride;
        for (int px = left; px < right; ++px) {
            float fx = (px + 0.5f - x0) / xs - 0.5f;
            int ix = (int)floorf(fx);
            float tx = fx - ix;
            float a = glyph_alpha(font, g, ix, iy) * (1 - tx)
                      + glyph_alpha(font, g, ix + 1, iy) * tx;
            float b = glyph_alpha(font, g, ix, iy + 1) * (1 - tx)
                      + glyph_alpha(font, g, ix + 1, iy + 1) * tx;
            unsigned alpha = (unsigned)(a * (1 - ty) + b * ty + 0.5f);
            if (alpha)
                row[px] = blend(row[px], color, alpha);
        }
    }
}

static void text(const struct canvas *c, const struct font *font,
                 const char *label, float x, float baseline, float size,
                 float tracking, int align, uint32_t color)
{
    float scale = size / 48;
    if (align) {
        float span = -tracking;
        for (const char *p = label; *p; ++p)
            span += get_glyph(font, *p)->advance * (scale / 64) + tracking;
        x -= align == 1 ? span * 0.5f : span;
    }
    for (const char *p = label; *p; ++p) {
        const struct glyph *g = get_glyph(font, *p);
        paint_glyph(c, font, g, x, baseline, scale, color);
        x += g->advance * (scale / 64) + tracking;
    }
}

static void crt(const struct canvas *c, float x, float y, float scale)
{
    frame(c, x, y, 150 * scale, 113 * scale, 20 * scale, 5.5f * scale,
          GREEN, PANEL);
    frame(c, x + 13 * scale, y + 13 * scale, 124 * scale, 87 * scale,
          16 * scale, 5 * scale, GREEN, PANEL);
    for (int i = 0; i < 7; ++i)
        box(c, x + 30 * scale, y + (26 + i * 8.7f) * scale, 90 * scale,
            5.3f * scale, 0, SCANLINE);
    box(c, x + 72 * scale, y + 111 * scale, 5.5f * scale, 13 * scale, 0, GREEN);
    box(c, x + 52 * scale, y + 123 * scale, 46 * scale, 5.5f * scale, 0, GREEN);
}

static void tile(const struct canvas *c, float x, float w, int standard, int focus)
{
    float center = x + w * 0.5f;
    frame(c, x, 337, w, 139, 10, focus ? 3.2f : 1.7f,
          focus ? GREEN : TILE_EDGE, focus ? FOCUS : TILE);
    text(c, &bold, standard ? "576i" : "480i", center, 382, 44, 0, 1,
         focus ? PALE : TEXT);
    text(c, &bold, standard ? "50 Hz" : "60 Hz", center, 413, 28, 0, 1, LIGHT);
    text(c, &regular, standard ? "PAL" : "NTSC", center, 436, 20, 0.7f, 1, MUTED);
    if (focus)
        text(c, &regular, "Selected", center + 5, 460, 19, 0, 1, GREEN);
    else
        text(c, &regular, "Select", center + 5, 460, 19, 0, 1, SECONDARY);
    float dot = center - (focus ? 45 : 35);
    box(c, dot, 451.5f, 6, 6, 3, focus ? GREEN : SECONDARY);
    if (!focus)
        box(c, dot + 1.5f, 453, 3, 3, 1.5f, TILE);
}

static void cross(const struct canvas *c, float x, float y)
{
    // The controller symbol is drawn independently of the Latin glyph masks.
    for (int i = -3; i <= 3; ++i) {
        box(c, x + i * 1.6f - 1.4f, y + i * 1.6f - 1.4f, 2.8f, 2.8f, 1, LIGHT);
        box(c, x - i * 1.6f - 1.4f, y + i * 1.6f - 1.4f, 2.8f, 2.8f, 1, LIGHT);
    }
}

void ui_render(uint32_t *pixels, int width, int height, int stride, int wide,
               int stored, int focused, enum ui_status status)
{
    const char *messages[] = {
        [UI_READY] = "Select your preferred TV system.",
        [UI_SAVED] = "Setting saved. Exit to XMB, then restart.",
        [UI_UNCHANGED] = "That TV system is already stored.",
        [UI_READ_ERROR] = "Could not read the registry.",
        [UI_INVALID] = "Could not validate the TV system entry.",
        [UI_WRITE_ERROR] = "Could not save the setting.",
        [UI_VERIFY_ERROR] = "Could not verify the saved setting."
    };
    float layout_width = wide ? 984 : 776;
    const float layout_height = 600;
    float display_aspect = wide ? 16.0f / 9 : 4.0f / 3;
    float pixel_aspect = display_aspect * height / width;
    // At least 8% clearance on each side, including 4:3 SD pixel correction.
    float scale = fminf(width * pixel_aspect * 0.84f / layout_width,
                        height * 0.84f / layout_height);
    if (height > 576) {
        scale = height / layout_height;
        layout_width = width * pixel_aspect / scale;
    }
    float sx = scale / pixel_aspect;
    struct canvas c = {
        pixels, width, height, stride,
        (width - layout_width * sx) * 0.5f, (height - layout_height * scale) * 0.5f,
        sx, scale
    };
    float mid = layout_width * 0.5f;
    float edge = layout_width - 22;
    float brand = mid - 348;
    const char *name = stored < 0 ? "Unknown" : stored ? "PAL" : "NTSC";
    const char *rate = stored < 0 ? "Stored value unavailable"
                                : stored ? "576i / 50 Hz" : "480i / 59.94 Hz";

    clear(&c, PANEL);
    crt(&c, brand, 28, 1);
    text(&c, &bold, "PHOSPHOR", brand + 178, 86, 66, 5.6f, 0, PALE);
    text(&c, &regular, "PS3 VIDEO SYSTEM UTILITY", brand + 182, 123, 23, 5.6f, 0,
         SECONDARY);
    text(&c, &regular, "KACHISOFT", brand + 182, 153, 21, 4.5f, 0, MUTED);
    box(&c, 22, 190, layout_width - 44, 2.2f, 0, LINE);

    text(&c, &regular, "STORED TV SYSTEM", mid, 230, 21, 0.9f, 1, MUTED);
    text(&c, &bold, name, mid, 278, 51, 0.5f, 1, PALE);
    text(&c, &regular, rate, mid, 309, 22, 0, 1, SECONDARY);

    float tile_width = mid - 30;
    tile(&c, 22, tile_width, 0, focused == 0);
    tile(&c, mid + 8, tile_width, 1, focused == 1);
    uint32_t message_color = status >= UI_READ_ERROR ? ERROR_TEXT
                            : status == UI_SAVED ? PALE : MUTED;
    text(&c, status == UI_SAVED ? &bold : &regular, messages[status], mid, 519,
         23, 0, 1, message_color);

    box(&c, 22, 549, layout_width - 44, 2.2f, 0, LINE);
    cross(&c, 30, 574);
    text(&c, &regular, "Apply", 45, 580, 21, 0, 0, LIGHT);
    frame(&c, 114, 567, 14, 14, 7, 2.8f, LIGHT, PANEL);
    text(&c, &regular, "Exit", 137, 580, 21, 0, 0, LIGHT);
    text(&c, &regular, "v1.0", edge, 580, 19, 0, 2, MUTED);
}

void ui_render_icon(uint32_t *pixels, int width, int height)
{
    struct canvas c = {pixels, width, height, width, 0, 0, width / 320.0f,
                       height / 176.0f};
    clear(&c, PANEL);
    frame(&c, 7, 7, 306, 162, 16, 1.4f, LINE, PANEL);
    crt(&c, 23, 45, 0.68f);
    text(&c, &bold, "PHOSPHOR", 143, 88, 25, 0.6f, 0, PALE);
    text(&c, &regular, "PS3 VIDEO UTILITY", 143, 109, 12, 0.8f, 0, SECONDARY);
    text(&c, &regular, "KACHISOFT", 143, 132, 11, 1.8f, 0, MUTED);
}
