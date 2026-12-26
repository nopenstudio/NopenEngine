#include "canvas.h"
#include "utf8.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_VERTICES 2000000u

int canvas_open(preview_canvas *canvas, const char *font)
{
    return FT_Init_FreeType(&canvas->library) == 0 &&
           FT_New_Face(canvas->library, font, 0, &canvas->face) == 0 &&
           FT_Select_Charmap(canvas->face, FT_ENCODING_UNICODE) == 0;
}

void canvas_close(preview_canvas *canvas)
{
    free(canvas->vertices);
    if (canvas->face)
        FT_Done_Face(canvas->face);
    if (canvas->library)
        FT_Done_FreeType(canvas->library);
    *canvas = (preview_canvas){0};
}

static int set_font(preview_canvas *canvas, float size)
{
    uint32_t pixels = (uint32_t)roundf(size * canvas->scale);
    if (pixels == canvas->font_pixels)
        return 1;
    if (FT_Set_Pixel_Sizes(canvas->face, 0, pixels)) {
        canvas->failed = 1;
        return 0;
    }
    canvas->font_pixels = pixels;
    return 1;
}

static float kerning(FT_Face face, FT_UInt left, FT_UInt right)
{
    FT_Vector adjustment = {0, 0};
    if (left && right && FT_HAS_KERNING(face))
        FT_Get_Kerning(face, left, right, FT_KERNING_DEFAULT, &adjustment);
    return (float)adjustment.x / 64.0f;
}

static float width_pixels(preview_canvas *canvas, const char *text, uint32_t length)
{
    FT_Face face = canvas->face;
    float width = 0;
    uint32_t cursor = 0;
    FT_UInt previous = 0;
    while (cursor < length) {
        FT_UInt glyph = FT_Get_Char_Index(face, nui_utf8_next(text, length, &cursor));
        if (FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT)) {
            canvas->failed = 1;
            break;
        }
        width += kerning(face, previous, glyph) + (float)face->glyph->advance.x / 64.0f;
        previous = glyph;
    }
    return width;
}

static float measure(void *user, const char *text, uint32_t length, float font_size)
{
    preview_canvas *canvas = user;
    return set_font(canvas, font_size) ? width_pixels(canvas, text, length) / canvas->scale : 0;
}

void canvas_scale(preview_canvas *canvas, nui_context *ui, float scale)
{
    canvas->scale = scale;
    nui_set_text_metrics(ui, measure, canvas);
}

static nui_rect to_pixels(nui_rect rect, float scale)
{
    return (nui_rect){rect.x * scale, rect.y * scale, rect.width * scale, rect.height * scale};
}

static nui_rect intersect(nui_rect first, nui_rect second)
{
    float x = fmaxf(first.x, second.x), y = fmaxf(first.y, second.y);
    return (nui_rect){x, y, fmaxf(0, fminf(first.x + first.width, second.x + second.width) - x),
                          fmaxf(0, fminf(first.y + first.height, second.y + second.height) - y)};
}

static void quad(preview_canvas *canvas, nui_rect box, nui_rect clip, uint32_t color,
                 float radius, float border, float coverage)
{
    nui_rect visible = intersect(box, clip);
    if (canvas->failed || visible.width <= 0 || visible.height <= 0 || !(color & 0xffu))
        return;
    if (canvas->count > MAX_VERTICES - 6) {
        canvas->failed = 1;
        return;
    }
    if (canvas->count + 6 > canvas->capacity) {
        uint32_t capacity = canvas->capacity ? canvas->capacity * 2 : 4096;
        if (capacity > MAX_VERTICES)
            capacity = MAX_VERTICES;
        nui_vk_vertex *vertices = realloc(canvas->vertices, (size_t)capacity * sizeof(*vertices));
        if (!vertices) {
            canvas->failed = 1;
            return;
        }
        canvas->vertices = vertices;
        canvas->capacity = capacity;
    }
    float x = visible.x, y = visible.y, right = x + visible.width, bottom = y + visible.height;
    const float corners[6][2] = {{x, y}, {right, y}, {x, bottom}, {right, y}, {right, bottom}, {x, bottom}};
    float half_width = box.width / 2, half_height = box.height / 2;
    float center_x = box.x + half_width, center_y = box.y + half_height;
    for (uint32_t i = 0; i < 6; ++i) {
        float px = corners[i][0], py = corners[i][1];
        canvas->vertices[canvas->count++] = (nui_vk_vertex){
            .position = {px, py},
            .color = {(color >> 24) / 255.0f, ((color >> 16) & 255u) / 255.0f,
                      ((color >> 8) & 255u) / 255.0f, (color & 255u) / 255.0f * coverage},
            .center_offset = {px - center_x, py - center_y},
            .half_size = {half_width, half_height},
            .radius = fminf(radius, fminf(half_width, half_height)), .border_width = border
        };
    }
}

static void raster_bitmap(preview_canvas *canvas, const FT_Bitmap *bitmap, float x, float y,
                          nui_rect clip, uint32_t color)
{
    if (!bitmap->width || !bitmap->rows)
        return;
    if (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY || bitmap->num_grays < 2) {
        canvas->failed = 1;
        return;
    }
    const unsigned char *top = bitmap->buffer;
    if (bitmap->pitch < 0)
        top -= (ptrdiff_t)bitmap->pitch * (bitmap->rows - 1);
    for (uint32_t row = 0; row < bitmap->rows; ++row) {
        float py = y + row;
        if (py + 1 <= clip.y || py >= clip.y + clip.height)
            continue;
        const unsigned char *pixels = top + (ptrdiff_t)bitmap->pitch * row;
        for (uint32_t col = 0; col < bitmap->width;) {
            uint32_t start = col;
            unsigned alpha = pixels[col++];
            while (col < bitmap->width && pixels[col] == alpha)
                ++col;
            if (alpha)
                quad(canvas, (nui_rect){x + start, py, (float)(col - start), 1}, clip, color, -1, 0,
                     (float)alpha / (bitmap->num_grays - 1));
        }
    }
}

static void glyphs(preview_canvas *canvas, const char *text, uint32_t length,
                   float x, float baseline, nui_rect clip, uint32_t color)
{
    FT_Face face = canvas->face;
    FT_UInt previous = 0;
    uint32_t cursor = 0;
    while (!canvas->failed && cursor < length && x < clip.x + clip.width + canvas->font_pixels) {
        FT_UInt glyph = FT_Get_Char_Index(face, nui_utf8_next(text, length, &cursor));
        if (FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT)) {
            canvas->failed = 1;
            break;
        }
        x += kerning(face, previous, glyph);
        if (x + canvas->font_pixels >= clip.x) {
            if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL)) {
                canvas->failed = 1;
                break;
            }
            raster_bitmap(canvas, &face->glyph->bitmap, roundf(x) + face->glyph->bitmap_left,
                          baseline - face->glyph->bitmap_top, clip, color);
        }
        x += (float)face->glyph->advance.x / 64.0f;
        previous = glyph;
    }
}

static void paint_text(preview_canvas *canvas, const nui_paint_item_v2 *entry, nui_rect box, nui_rect clip)
{
    const nui_paint_item *item = &entry->item;
    if (!set_font(canvas, item->style.font_size))
        return;
    float padding = item->kind == NUI_TEXT ? 0 : 12 * canvas->scale;
    nui_rect text_box = {box.x + padding, box.y, fmaxf(0, box.width - 2 * padding), box.height};
    clip = intersect(clip, text_box);
    FT_Size_Metrics metrics = canvas->face->size->metrics;
    float baseline = roundf(box.y + (box.height + (float)(metrics.ascender + metrics.descender) / 64.0f) / 2);
    float x = text_box.x;
    uint32_t color = item->style.foreground;
    if (item->kind == NUI_BUTTON) {
        x += fmaxf(0, (text_box.width - width_pixels(canvas, item->text, item->text_bytes)) / 2);
    }
    if (item->kind != NUI_TEXTBOX || !item->focused) {
        glyphs(canvas, item->text, item->text_bytes, x, baseline, clip, color);
        return;
    }
    uint32_t prefix_bytes = item->preedit_bytes ? entry->selection_start : item->caret_byte;
    uint32_t suffix_byte = item->preedit_bytes ? entry->selection_end : item->caret_byte;
    float prefix = width_pixels(canvas, item->text, prefix_bytes);
    float composition = width_pixels(canvas, item->preedit, item->preedit_bytes);
    if (prefix + composition + 2 > text_box.width)
        x -= prefix + composition + 2 - text_box.width;
    float caret = x + prefix;
    if (entry->selection_start < entry->selection_end && !item->preedit_bytes) {
        float a = width_pixels(canvas, item->text, entry->selection_start);
        float b = width_pixels(canvas, item->text, entry->selection_end);
        quad(canvas, (nui_rect){x + a, baseline - canvas->font_pixels, fmaxf(0, b - a), canvas->font_pixels + 3.0f},
             clip, 0x608fc9a0, -1, 0, 1);
    }
    if (item->preedit_bytes) {
        glyphs(canvas, item->text, prefix_bytes, x, baseline, clip, color);
        glyphs(canvas, item->preedit, item->preedit_bytes, caret, baseline, clip, color);
        quad(canvas, (nui_rect){caret, baseline + 2, composition, 1}, clip, color, -1, 0, 1);
        if (suffix_byte < item->text_bytes)
            glyphs(canvas, item->text + suffix_byte, item->text_bytes - suffix_byte,
                   caret + composition, baseline, clip, color);
    } else {
        glyphs(canvas, item->text, item->text_bytes, x, baseline, clip, color);
    }
    float font_height = canvas->font_pixels;
    quad(canvas, (nui_rect){roundf(caret + composition), baseline - font_height * 0.85f, 1, font_height},
         clip, color, -1, 0, 1);
}

static void paint_item(void *user, const nui_paint_item_v2 *entry)
{
    const nui_paint_item *item = &entry->item;
    preview_canvas *canvas = user;
    if (canvas->failed)
        return;
    nui_rect box = to_pixels(item->bounds, canvas->scale), clip = to_pixels(item->clip, canvas->scale);
    float radius = item->style.radius * canvas->scale;
    quad(canvas, box, clip, item->style.background, radius, 0, 1);
    if (item->style.border_width > 0)
        quad(canvas, box, clip, item->style.border, radius, item->style.border_width * canvas->scale, 1);
    if (item->text_bytes || (item->kind == NUI_TEXTBOX && item->focused))
        paint_text(canvas, entry, box, clip);
}

int canvas_draw(preview_canvas *canvas, nui_context *ui)
{
    canvas->failed = 0;
    canvas->count = 0;
    return nui_visit_v2(ui, paint_item, canvas) == NUI_OK && !canvas->failed;
}
