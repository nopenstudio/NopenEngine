#ifndef NOPENUI_PREVIEW_CANVAS_H
#define NOPENUI_PREVIEW_CANVAS_H

#include "nopenui/ui.h"
#include "nopenui/vulkan.h"

#include <ft2build.h>
#include FT_FREETYPE_H

typedef struct {
    FT_Library library;
    FT_Face face;
    nui_vk_vertex *vertices;
    uint32_t count, capacity, font_pixels;
    float scale;
    int failed;
} preview_canvas;

int canvas_open(preview_canvas *canvas, const char *font);
void canvas_close(preview_canvas *canvas);
void canvas_scale(preview_canvas *canvas, nui_context *ui, float scale);
int canvas_draw(preview_canvas *canvas, nui_context *ui);

#endif
