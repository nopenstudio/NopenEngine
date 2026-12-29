#ifndef NOPENUI_PREVIEW_CANVAS_H
#define NOPENUI_PREVIEW_CANVAS_H

#include "nopenui/crimson.h"
#include "nopenui/vulkan.h"

#include <ft2build.h>
#include FT_FREETYPE_H

typedef struct {
    FT_Library library;
    FT_Face face, bold_face;
    void *font_memory;
    struct glyph_cache *glyph_cache;
    struct msdf_atlas *atlas;
    union ne_frame_arena *arena;
    nui_vk_vertex *vertices;
    nui_vk_shape_v1 *shapes;
    uint32_t shape_count, shape_capacity;
    uint32_t count, capacity, font_pixels, bold_pixels;
    int bold;
    nui_tokens tokens;
    nui_rounded_clip rounded[2];
    uint32_t rounded_count;
    float zoom, opacity, origin_x, origin_y;
    int modern;
    uint32_t pil_tasarrufu, backdrop_count, pixel_borders;
    uint32_t pixel_width, pixel_height, wallpaper_width, wallpaper_height;
    int wallpaper_system;
    nui_handle backdrop_end, glass_panel, glass_sides[2], wave_panel;
    const nui_context *visual_ui;
    float scale;
    int failed;
} preview_canvas;

int canvas_open(preview_canvas *canvas, const char *font);
int canvas_bold_font(preview_canvas *, const char *font);
void canvas_close(preview_canvas *canvas);
VkResult canvas_msdf(preview_canvas *, nui_vk *);
void canvas_scale(preview_canvas *canvas, nui_context *ui, float scale);
int canvas_draw(preview_canvas *canvas, nui_context *ui);
int canvas_draw_modern(preview_canvas *, nui_context *, uint32_t width, uint32_t height,
                       float zoom, float opacity);

typedef struct {
    nui_rect bounds;
    uint64_t started;
    uint32_t seed, duration;
} nui_particle_burst;

void canvas_fill(preview_canvas *, nui_rect bounds, nui_rect clip, float radius, uint32_t color);
void canvas_outline(preview_canvas *, nui_rect bounds, nui_rect clip, uint32_t color);
void canvas_glow(preview_canvas *, nui_rect bounds, nui_rect clip, float spread, uint32_t color);
void canvas_path(preview_canvas *, nui_rect clip, float x1, float y1, float x2, float y2,
                 float stroke, uint32_t color);
void canvas_nopen_mark(preview_canvas *, nui_rect clip, float x, float y, float size);
void canvas_icon_path(preview_canvas *, nui_rect clip, enum nui_path_icon, float x, float y, float size, uint32_t color);
void canvas_icon(preview_canvas *, nui_rect clip, enum nui_icon, float x, float y, float size, uint32_t color);
void canvas_sparkline(preview_canvas *, nui_rect bounds, const float *samples, uint32_t count, uint32_t color);
void canvas_shimmer(preview_canvas *, nui_rect bounds, float progress);
int canvas_particles(preview_canvas *, const nui_particle_burst *, uint64_t now);
void canvas_hud_text(preview_canvas *, nui_rect bounds, const char *, uint32_t color);

#endif
