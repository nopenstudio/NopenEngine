#ifndef NOPENUI_PREVIEW_CANVAS_H
#define NOPENUI_PREVIEW_CANVAS_H

#include "nopenui/modern.h"
#include "nopenui/vulkan.h"

#include <ft2build.h>
#include FT_FREETYPE_H

typedef struct {
    FT_Library library;
    FT_Face face;
    struct glyph_cache *glyph_cache;
    nui_vk_vertex *vertices;
    nui_vk_shape_v1 *shapes;
    uint32_t shape_count, shape_capacity;
    uint32_t count, capacity, font_pixels;
    nui_tokens tokens;
    nui_rounded_clip rounded[2];
    uint32_t rounded_count;
    float zoom, opacity, origin_x, origin_y;
    int modern;
    float scale;
    int failed;
} preview_canvas;

int canvas_open(preview_canvas *canvas, const char *font);
void canvas_close(preview_canvas *canvas);
void canvas_scale(preview_canvas *canvas, nui_context *ui, float scale);
int canvas_draw(preview_canvas *canvas, nui_context *ui);
int canvas_draw_modern(preview_canvas *, nui_context *, uint32_t width, uint32_t height,
                       float zoom, float opacity);

#endif
