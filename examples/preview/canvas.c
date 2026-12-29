#include "canvas.h"
#include "utf8.h"
#include "font_memory.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "msdf.h"

#define MAX_VERTICES 2000000u

#define GLYPH_CACHE_SLOTS 512u
#define MAX_CACHED_SPANS 4096u

typedef struct { uint16_t x, y, width, alpha; } glyph_span;
typedef struct {
    uint32_t size, glyph, count, bold;
    float advance;
    int left, top;
    glyph_span *spans;
} cached_glyph;
struct glyph_cache {
    cached_glyph entry[GLYPH_CACHE_SLOTS];
    glyph_span spans[GLYPH_CACHE_SLOTS][MAX_CACHED_SPANS];
};

typedef struct { float advance, left, top; uint32_t present, field; } msdf_glyph;
struct msdf_atlas { msdf_glyph glyphs[2][MSDF_COLS * MSDF_COLS]; };
static const uint32_t extended_glyphs[] = {
    0x011e, 0x011f, 0x0130, 0x0131, 0x015e, 0x015f, 0x2013, 0x2014,
    0x2018, 0x2019, 0x2022, 0x2026, 0x2190, 0x2192, 0x2713
};

static unsigned msdf_slot(uint32_t codepoint)
{
    if (codepoint >= 32 && codepoint <= 126)
        return codepoint - 31;
    if (codepoint >= 160 && codepoint <= 255)
        return codepoint - 64;
    for (unsigned i = 0; i < sizeof(extended_glyphs) / sizeof(*extended_glyphs); ++i)
        if (extended_glyphs[i] == codepoint)
            return 192 + i;
    return 0;
}

static const msdf_glyph *msdf_lookup(const preview_canvas *canvas, uint32_t codepoint)
{
    if (!canvas->atlas || !canvas->modern)
        return NULL;
    const msdf_glyph *glyph = &canvas->atlas->glyphs[canvas->bold][msdf_slot(codepoint)];
    return glyph->present ? glyph : NULL;
}

static int make_atlas(FT_Face face, struct msdf_atlas *atlas, uint32_t weight, unsigned char *pixels)
{
    if (FT_Set_Pixel_Sizes(face, 0, MSDF_EM))
        return 0;
    for (uint32_t ch = 32; ch <= 0x2713; ++ch) {
        unsigned slot = msdf_slot(ch);
        FT_UInt index = slot ? FT_Get_Char_Index(face, ch) : 0;
        if (!index || FT_Load_Glyph(face, index, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING) ||
            face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
            continue;
        msdf_glyph *glyph = &atlas->glyphs[weight][slot];
        glyph->advance = face->glyph->advance.x / 64.f;
        glyph->field = outline_field(face, pixels, slot, &glyph->left, &glyph->top);
        glyph->present = glyph->field || !face->glyph->outline.n_points;
    }
    return 1;
}

VkResult canvas_msdf(preview_canvas *canvas, nui_vk *vk)
{
    struct msdf_atlas *atlas = calloc(1, sizeof(*atlas));
    uint32_t rows = canvas->bold_face ? 2 : 1;
    const size_t page = MSDF_SIDE * MSDF_SIDE * 4;
    unsigned char *pixels = calloc(rows, page);
    if (!atlas || !pixels) {
        free(atlas);
        free(pixels);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    VkResult status = VK_ERROR_INITIALIZATION_FAILED;
    if (make_atlas(canvas->face, atlas, 0, pixels) &&
        (rows == 1 || make_atlas(canvas->bold_face, atlas, 1, pixels + page))) {
        canvas->font_pixels = canvas->bold_pixels = MSDF_EM;
        status = nui_vk_load_msdf(vk, MSDF_SIDE, MSDF_SIDE * rows, pixels);
    }
    free(pixels);
    if (status == VK_SUCCESS)
        canvas->atlas = atlas;
    else
        free(atlas);
    return status;
}

/* Each frame emits either triangles or instances. Reset by clearing the active count. */
typedef union ne_frame_arena {
    nui_vk_vertex vertices[MAX_VERTICES];
    nui_vk_shape_v1 shapes[262144];
} ne_frame_arena_t;

int canvas_open(preview_canvas *canvas, const char *font)
{
    canvas->arena = malloc(sizeof(ne_frame_arena_t));
    canvas->glyph_cache = calloc(1, sizeof(*canvas->glyph_cache));
    canvas->font_memory = malloc(sizeof(font_pool));
    if (!canvas->arena || !canvas->glyph_cache || !canvas->font_memory) {
        canvas_close(canvas);
        return 0;
    }
    canvas->vertices = canvas->arena->vertices;
    canvas->shapes = canvas->arena->shapes;
    canvas->capacity = MAX_VERTICES;
    canvas->shape_capacity = 262144;
    font_pool *pool = canvas->font_memory;
    font_pool_init(pool);
    if (FT_New_Library(&pool->memory, &canvas->library) == 0) {
        FT_Add_Default_Modules(canvas->library);
        if (FT_New_Face(canvas->library, font, 0, &canvas->face) == 0 &&
            FT_Select_Charmap(canvas->face, FT_ENCODING_UNICODE) == 0)
            return 1;
    }
    canvas_close(canvas);
    return 0;
}

int canvas_bold_font(preview_canvas *canvas, const char *font)
{
    if (FT_New_Face(canvas->library, font, 0, &canvas->bold_face))
        return 0;
    if (!FT_Select_Charmap(canvas->bold_face, FT_ENCODING_UNICODE))
        return 1;
    FT_Done_Face(canvas->bold_face);
    canvas->bold_face = NULL;
    return 0;
}

void canvas_close(preview_canvas *canvas)
{
    free(canvas->atlas);
    free(canvas->arena);
    free(canvas->glyph_cache);
    if (canvas->face)
        FT_Done_Face(canvas->face);
    if (canvas->bold_face)
        FT_Done_Face(canvas->bold_face);
    if (canvas->library)
        FT_Done_Library(canvas->library);
    free(canvas->font_memory);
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

static cached_glyph *cached(preview_canvas *canvas, FT_UInt glyph)
{
    if (!canvas->glyph_cache)
        return NULL;
    unsigned index = ((glyph * 2654435761u) ^ (canvas->font_pixels * 1610612741u) ^ (unsigned)canvas->bold * 31u) & (GLYPH_CACHE_SLOTS - 1);
    cached_glyph *entry = &canvas->glyph_cache->entry[index];
    return entry->glyph == glyph && entry->size == canvas->font_pixels && entry->bold == (uint32_t)canvas->bold ? entry : NULL;
}

static void remember(preview_canvas *canvas, FT_UInt glyph)
{
    if (!canvas->glyph_cache)
        return;
    unsigned index = ((glyph * 2654435761u) ^ (canvas->font_pixels * 1610612741u) ^ (unsigned)canvas->bold * 31u) & (GLYPH_CACHE_SLOTS - 1);
    cached_glyph *entry = &canvas->glyph_cache->entry[index];
    const FT_GlyphSlot view = canvas->face->glyph;
    const FT_Bitmap *bitmap = &view->bitmap;
    uint32_t pixels = bitmap->width * bitmap->rows;
    if (pixels > MAX_CACHED_SPANS || bitmap->pitch < 0 ||
        (pixels && (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY || bitmap->num_grays != 256)))
        return;
    glyph_span *spans = canvas->glyph_cache->spans[index];
    uint32_t count = 0;
    for (unsigned y = 0; pixels && y < bitmap->rows; ++y) {
        const unsigned char *row = bitmap->buffer + (size_t)bitmap->pitch * y;
        for (unsigned col = 0; col < bitmap->width;) {
            unsigned x = col, alpha = row[col++];
            while (col < bitmap->width && row[col] == alpha)
                ++col;
            if (alpha)
                spans[count++] = (glyph_span){(uint16_t)x, (uint16_t)y, (uint16_t)(col-x), (uint16_t)alpha};
        }
    }
    *entry = (cached_glyph){canvas->font_pixels,glyph,count,(uint32_t)canvas->bold,(float)view->advance.x/64.0f,
                            view->bitmap_left,view->bitmap_top,spans};
}

static float width_pixels(preview_canvas *canvas, const char *text, uint32_t length)
{
    FT_Face face = canvas->face;
    float width = 0;
    uint32_t cursor = 0;
    FT_UInt previous = 0;
    while (cursor < length) {
        uint32_t codepoint = nui_utf8_next(text, length, &cursor);
        FT_UInt glyph = FT_Get_Char_Index(face, codepoint);
        const msdf_glyph *field = msdf_lookup(canvas, codepoint);
        if (field) {
            width += kerning(face, previous, glyph) + field->advance * canvas->font_pixels / MSDF_EM;
            previous = glyph;
            continue;
        }
        cached_glyph *entry = canvas->modern ? cached(canvas,glyph) : NULL;
        if (!entry && FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT)) {
            canvas->failed = 1;
            break;
        }
        width += kerning(face, previous, glyph) + (entry ? entry->advance : (float)face->glyph->advance.x / 64.0f);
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

static void rgba(float output[4], uint32_t color, float alpha)
{
    output[0] = (color >> 24) / 255.0f;
    output[1] = ((color >> 16) & 255) / 255.0f;
    output[2] = ((color >> 8) & 255) / 255.0f;
    output[3] = (color & 255) / 255.0f * alpha;
}

static nui_rect transform(const preview_canvas *canvas, nui_rect box)
{
    float z = canvas->zoom;
    return (nui_rect){canvas->origin_x + (box.x - canvas->origin_x) * z,
                      canvas->origin_y + (box.y - canvas->origin_y) * z, box.width * z, box.height * z};
}

static void shape_clip(preview_canvas *canvas, uint32_t index, float box[4], float radii[4])
{
    if (canvas->rounded_count <= index) {
        memset(box,0,4*sizeof(*box));
        memset(radii,0,4*sizeof(*radii));
        return;
    }
    const nui_rounded_clip *clip = &canvas->rounded[index];
    nui_rect bounds = transform(canvas, to_pixels(clip->bounds, canvas->scale));
    box[0] = bounds.x; box[1] = bounds.y; box[2] = bounds.width; box[3] = bounds.height;
    for (unsigned i = 0; i < 4; ++i)
        radii[i] = clip->corner[i] * canvas->scale * canvas->zoom;
}

static void sdf(preview_canvas *canvas, nui_rect box, nui_rect clip, const float radius[4],
                uint32_t top, uint32_t bottom, uint32_t border, float width,
                float highlight, float sigma, float opacity)
{
    if (canvas->failed || box.width <= 0 || box.height <= 0 || clip.width <= 0 || clip.height <= 0)
        return;
    if (canvas->shape_count == canvas->shape_capacity) {
        canvas->failed = 1;
        return;
    }
    box = transform(canvas, box);
    clip = transform(canvas, clip);
    nui_vk_shape_v1 *shape = &canvas->shapes[canvas->shape_count++];
    shape->box[0] = box.x; shape->box[1] = box.y; shape->box[2] = box.width; shape->box[3] = box.height;
    shape->clip[0] = clip.x; shape->clip[1] = clip.y;
    shape->clip[2] = clip.x + clip.width; shape->clip[3] = clip.y + clip.height;
    shape->effect[0] = width * canvas->zoom;
    shape->effect[1] = highlight;
    shape->effect[2] = sigma * canvas->zoom;
    shape->effect[3] = .31f * opacity * canvas->opacity;
    for (unsigned i = 0; i < 4; ++i)
        shape->radii[i] = radius[i] * canvas->zoom;
    rgba(shape->top, top, opacity * canvas->opacity);
    rgba(shape->bottom, bottom, opacity * canvas->opacity);
    rgba(shape->border, border, opacity * canvas->opacity);
    shape_clip(canvas, 0, shape->round_box1, shape->round_radii1);
    shape_clip(canvas, 1, shape->round_box2, shape->round_radii2);
}

static void quad(preview_canvas *canvas, nui_rect box, nui_rect clip, uint32_t color,
                 float radius, float border, float coverage)
{
    nui_rect visible = intersect(box, clip);
    if (canvas->failed || visible.width <= 0 || visible.height <= 0 || !(color & 0xffu))
        return;
    if (canvas->modern) {
        float corners[] = {radius, radius, radius, radius};
        sdf(canvas, box, clip, corners, border ? 0 : color, border ? 0 : color,
            border ? color : 0, border, 0, 0, coverage);
        return;
    }
    if (canvas->count > MAX_VERTICES - 6) {
        canvas->failed = 1;
        return;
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

static void paint_atlas_cell(preview_canvas *canvas, unsigned slot, nui_rect box, nui_rect clip,
                             float range, uint32_t color)
{
    if (intersect(box, clip).width <= 0)
        return;
    uint32_t before = canvas->shape_count;
    const float radii[] = {-7, range, 0, 0};
    sdf(canvas, box, clip, radii, color, 0, 0, 0, 0, 0, 1);
    if (canvas->shape_count == before)
        return;
    nui_vk_shape_v1 *shape = &canvas->shapes[before];
    shape->radii[0] = -7;
    const unsigned rows = MSDF_COLS * (canvas->bold_face ? 2 : 1);
    shape->effect[0] = (float)(slot % MSDF_COLS) / MSDF_COLS;
    shape->effect[1] = (float)(slot / MSDF_COLS) / rows;
    shape->effect[2] = 1.f / MSDF_COLS;
    shape->effect[3] = 1.f / rows;
}

static void paint_msdf(preview_canvas *canvas, const msdf_glyph *field, uint32_t codepoint, float origin,
                       float baseline, nui_rect clip, uint32_t color)
{
    if (!field->field)
        return;
    float scale = (float)canvas->font_pixels / MSDF_EM;
    nui_rect box = {origin + field->left * scale, baseline - field->top * scale,
                    MSDF_CELL * scale, MSDF_CELL * scale};
    paint_atlas_cell(canvas, msdf_slot(codepoint) + canvas->bold * MSDF_COLS * MSDF_COLS,
                     box, clip, MSDF_RANGE * scale, color);
}

static void glyphs(preview_canvas *canvas, const char *text, uint32_t length,
                   float x, float baseline, nui_rect clip, uint32_t color)
{
    FT_Face face = canvas->face;
    FT_UInt previous = 0;
    uint32_t cursor = 0;
    while (!canvas->failed && cursor < length && x < clip.x + clip.width + canvas->font_pixels) {
        uint32_t codepoint = nui_utf8_next(text, length, &cursor);
        FT_UInt glyph = FT_Get_Char_Index(face, codepoint);
        const msdf_glyph *field = msdf_lookup(canvas, codepoint);
        if (field) {
            x += kerning(face, previous, glyph);
            paint_msdf(canvas, field, codepoint, x, baseline, clip, color);
            x += field->advance * canvas->font_pixels / MSDF_EM;
            previous = glyph;
            continue;
        }
        cached_glyph *entry = canvas->modern ? cached(canvas,glyph) : NULL;
        x += kerning(face, previous, glyph);
        float origin = roundf(x);
        if (entry) {
            if (x + canvas->font_pixels >= clip.x)
                for (uint32_t i = 0; i < entry->count; ++i) {
                    glyph_span span = entry->spans[i];
                    quad(canvas,(nui_rect){origin+entry->left+span.x,baseline-entry->top+span.y,span.width,1},
                         clip,color,-1,0,span.alpha/255.0f);
                }
            x += entry->advance;
        } else {
            if (FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT)) {
                canvas->failed = 1;
                break;
            }
            if (x + canvas->font_pixels >= clip.x) {
                if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL)) {
                    canvas->failed = 1;
                    break;
                }
                raster_bitmap(canvas, &face->glyph->bitmap, origin + face->glyph->bitmap_left,
                              baseline - face->glyph->bitmap_top, clip, color);
                if (canvas->modern)
                    remember(canvas,glyph);
            }
            x += (float)face->glyph->advance.x / 64.0f;
        }
        previous = glyph;
    }
}

static void paint_text(preview_canvas *canvas, const nui_paint_item_v2 *entry, nui_rect box, nui_rect clip,
                       const nui_paint_item_v3 *modern)
{
    const nui_paint_item *item = &entry->item;
    if (!set_font(canvas, item->style.font_size))
        return;
    float padding = item->kind == NUI_TEXT ? 0 : (item->kind == NUI_BADGE ? 8 : 12) * canvas->scale;
    nui_rect text_box = {box.x + padding, box.y, fmaxf(0, box.width - 2 * padding), box.height};
    if (modern && (modern->appearance.flags & NUI_TEXT_FIT) && item->kind != NUI_TEXTBOX && item->text_bytes) {
        const uint32_t minimum = (uint32_t)ceilf(9 * canvas->scale);
        float needed = width_pixels(canvas, item->text, item->text_bytes);
        while (needed > text_box.width && canvas->font_pixels > minimum) {
            const float fitted = floorf((float)canvas->font_pixels * text_box.width / needed);
            float pixels = fmaxf(minimum, fminf(canvas->font_pixels - 1, fitted));
            if (!set_font(canvas, pixels / canvas->scale))
                return;
            needed = width_pixels(canvas, item->text, item->text_bytes);
        }
    }
    clip = intersect(clip, text_box);
    FT_Size_Metrics metrics = canvas->face->size->metrics;
    float baseline = roundf(box.y + (box.height + (float)(metrics.ascender + metrics.descender) / 64.0f) / 2);
    float x = text_box.x;
    uint32_t color = item->style.foreground;
    if (modern && item->kind == NUI_TEXTBOX && !item->text_bytes && !item->preedit_bytes && modern->placeholder_bytes)
        glyphs(canvas, modern->placeholder, modern->placeholder_bytes, x, baseline, clip, canvas->tokens.muted);
    if (item->kind != NUI_TEXTBOX || !item->focused) {
        uint32_t length = item->text_bytes;
        int ellipsis = modern && (modern->appearance.flags & NUI_ELLIPSIS);
        int align_end = modern && (modern->appearance.flags & NUI_TEXT_END);
        int align_center = modern && (modern->appearance.flags & NUI_TEXT_CENTER);
        float width = (item->kind == NUI_BUTTON || item->kind == NUI_BADGE || ellipsis || align_end || align_center) ?
                      width_pixels(canvas, item->text, length) : 0;
        float dots = 0;
        if (ellipsis && width > text_box.width) {
            dots = width_pixels(canvas, "...", 3);
            uint32_t low = 0, high = length;
            while (low < high) {
                uint32_t mid = (low + high) / 2;
                if (mid && ((unsigned char)item->text[mid] & 0xc0u) == 0x80u)
                    mid = nui_utf8_previous(item->text, mid + 1);
                uint32_t next = mid;
                nui_utf8_next(item->text, length, &next);
                if (width_pixels(canvas, item->text, next) + dots <= text_box.width)
                    low = next;
                else
                    high = mid;
            }
            length = low;
            width = width_pixels(canvas, item->text, length) + dots;
        }
        if (align_end)
            x += fmaxf(0, text_box.width - width);
        else if (align_center || ((item->kind == NUI_BUTTON || item->kind == NUI_BADGE) &&
            (!modern || !(modern->appearance.flags & NUI_TEXT_START))))
            x += fmaxf(0, (text_box.width - width) / 2);
        glyphs(canvas, item->text, length, x, baseline, clip, color);
        if (dots)
            glyphs(canvas, "...", 3, x + width - dots, baseline, clip, color);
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
         clip, color, -1, 0, modern ? modern->caret : 1);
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
        paint_text(canvas, entry, box, clip, NULL);
}

int canvas_draw(preview_canvas *canvas, nui_context *ui)
{
    canvas->failed = canvas->modern = 0;
    canvas->count = 0;
    return nui_visit_v2(ui, paint_item, canvas) == NUI_OK && !canvas->failed;
}

static uint32_t blend(uint32_t a, uint32_t b, float portion)
{
    uint32_t out = 0;
    for (unsigned i = 0; i < 32; i += 8) {
        float x = (float)((a >> i) & 255), y = (float)((b >> i) & 255);
        out |= (uint32_t)(x + (y - x) * portion + .5f) << i;
    }
    return out;
}

static uint32_t tone(const nui_tokens *t, uint32_t value)
{
    const uint32_t tones[] = {0, t->canvas, t->surface, t->elevated, t->card,
                              t->accent, t->danger, t->success, t->muted};
    return tones[value];
}

static void pill(preview_canvas *canvas, nui_rect box, nui_rect clip, uint32_t color, float alpha)
{
    float radius = fminf(box.width, box.height) / 2;
    const float radii[] = {radius, radius, radius, radius};
    sdf(canvas, box, clip, radii, color, color, 0, 0, .07f, 0, alpha);
}

static void indicators(preview_canvas *canvas, const nui_paint_item_v3 *entry,
                       nui_rect box, nui_rect clip, float alpha)
{
    const nui_tokens *t = &canvas->tokens;
    float s = canvas->scale, middle = box.y + box.height / 2;
    float value = fminf(1, fmaxf(0, entry->value));
    switch (entry->base.item.kind) {
    case NUI_SWITCH: {
        if (entry->appearance.flags & NUI_CHECK_MARK) {
            const float size = fmaxf(0, fminf(21*s, box.height - 8*s));
            const float y = middle - size * .5f;
            const float radius[] = {3*s, 3*s, 3*s, 3*s};
            nui_rect check = {box.x + 10*s, y, size, size};
            uint32_t fill = blend(t->canvas, t->accent, value);
            sdf(canvas, check, clip, radius, fill, fill, blend(t->muted, t->accent, value), s, 0, 0, alpha);
            if (value > .01f) {
                uint32_t color = (t->on_accent & ~255u) | (uint32_t)(255 * value);
                canvas_path(canvas, clip, check.x + size*.22f, y + size*.50f,
                            check.x + size*.43f, y + size*.72f, 1.7f*s, color);
                canvas_path(canvas, clip, check.x + size*.43f, y + size*.72f,
                            check.x + size*.80f, y + size*.30f, 1.7f*s, color);
            }
            break;
        }
        uint32_t track = blend(t->line, t->accent, value);
        if (entry->base.item.text_bytes) {
            float width = fminf(52*s, box.width);
            float height = fminf(26*s, box.height);
            box = (nui_rect){box.x + box.width - width, middle - height*.5f, width, height};
        }
        float diameter = fmaxf(0, fminf(box.width, box.height) - 8*s);
        pill(canvas, box, clip, track, alpha);
        pill(canvas, (nui_rect){box.x + 4*s + (box.width - diameter - 8*s) * value,
                                box.y + (box.height - diameter)*.5f, diameter, diameter},
             clip, blend(t->text, t->on_accent, value), alpha);
        break;
    }
    case NUI_SLIDER:
    case NUI_PROGRESS: {
        int slider = entry->base.item.kind == NUI_SLIDER;
        float height = slider ? 6*s : box.height, inset = slider ? 10*s : 0;
        nui_rect track = {box.x + inset, middle - height/2, fmaxf(0, box.width - 2*inset), height};
        pill(canvas, track, clip, t->line, alpha);
        track.width *= value;
        pill(canvas, track, clip, t->accent, alpha);
        if (slider) {
            float radius = (7 + 2 * entry->pressed) * s;
            pill(canvas, (nui_rect){track.x + track.width - radius, middle - radius, 2*radius, 2*radius},
                 clip, t->accent, alpha);
        }
        break;
    }
    case NUI_TABS:
        if (entry->child_count) {
            float cell = box.width / entry->child_count;
            pill(canvas, (nui_rect){box.x + cell * entry->value + 12*s, box.y + box.height - 3*s,
                                    fmaxf(0, cell - 24*s), 2*s}, clip, t->accent, alpha);
        }
        break;
    case NUI_SCROLLVIEW:
        if (entry->scrollbar > 0 && entry->scroll_limit > 0) {
            float height = fmaxf(24*s, box.height * box.height / (box.height + entry->scroll_limit*s));
            float scroll = fminf(1, fmaxf(0, entry->scroll / entry->scroll_limit));
            pill(canvas, (nui_rect){box.x + box.width - 7*s, box.y + (box.height-height)*scroll,
                                    4*s, height}, clip, t->muted, entry->scrollbar * .78f);
        }
        break;
    default: break;
    }
}

static void paint_modern(void *user, const nui_paint_item_v3 *item)
{
    preview_canvas *canvas = user;
    if (canvas->failed)
        return;
    const nui_tokens *t = &canvas->tokens;
    const float s = canvas->scale;
    const float opacity = canvas->opacity;
    canvas->opacity *= nui_opacity(canvas->visual_ui, item->handle);
    nui_paint_item_v2 base = item->base;
    nui_kind kind = base.item.kind;
    const nui_appearance *a = &item->appearance;
    nui_rect box = to_pixels(base.item.bounds, s), clip = to_pixels(base.item.clip, s);
    nui_rect parent = to_pixels(item->parent_clip, s);
    canvas->rounded_count = item->rounded_count;
    memcpy(canvas->rounded, item->rounded, sizeof(canvas->rounded));
    const float roles[] = {16, 34, 22, 13};
    const float edges[] = {0, 3, 5, 9};
    uint32_t fill = tone(t, a->tone), fg = t->text, border = 0;
    float radii[4];
    for (unsigned c = 0; c < 4; ++c)
        radii[c] = (a->version ? a->corner[c] : 10) * s;
    if (!fill && (kind == NUI_CARD || kind == NUI_SCROLLVIEW || kind == NUI_TABS))
        fill = kind == NUI_CARD ? t->card : t->surface;
    if (kind == NUI_BUTTON) {
        switch (a->variant) {
        case NUI_PRIMARY: fill = t->accent; fg = t->on_accent; break;
        case NUI_SECONDARY: if (!fill) fill = t->elevated; break;
        case NUI_DANGER: fill = t->danger; fg = t->on_accent; break;
        case NUI_GHOST: break;
        }
        float brighten = .14f * item->hover + .12f * item->pressed;
        fill = blend(fill, t->muted, brighten);
        border = fill ? blend(t->line, t->accent, item->focus) : 0;
        float scale = 1 - item->pressed * .025f;
        float dx = box.width * (1 - scale) / 2, dy = box.height * (1 - scale) / 2;
        box = (nui_rect){box.x + dx, box.y + dy, box.width * scale, box.height * scale};
    } else if (kind == NUI_TEXTBOX) {
        fill = t->canvas;
        border = blend(t->line, t->accent, item->focus);
    } else if (kind == NUI_BADGE) {
        uint32_t marker = fill ? fill : t->accent;
        fg = marker;
        fill = blend(t->surface, marker, .15f);
        border = blend(t->line, marker, .30f);
    } else if (kind == NUI_TEXT) {
        if (fill)
            fg = fill;
        else if (a->typography == NUI_LABEL)
            fg = t->muted;
        fill = 0;
    } else if (fill && a->tone != NUI_TONE_CANVAS) {
        border = t->line;
    }
    const nui_style *style = &item->explicit_style;
    if (style->mask & NUI_STYLE_FOREGROUND)
        fg = style->foreground;
    if (style->mask & NUI_STYLE_BACKGROUND)
        fill = style->background;
    if (style->mask & NUI_STYLE_BORDER)
        border = style->border;
    if (style->mask & NUI_STYLE_RADIUS)
        for (unsigned i = 0; i < 4; ++i)
            radii[i] = style->radius * s;
    nui_visual visual = {.shimmer = -1};
    nui_visual_read(canvas->visual_ui, item->handle, &visual);
    if (visual.spread > 0 && (visual.glow & 255u))
        canvas_glow(canvas, box, parent, (visual.power_save ? fminf(visual.spread, 3) : visual.spread) * s,
                    visual.glow);
    float width = style->mask & NUI_STYLE_BORDER_WIDTH ? style->border_width * s : border ? .9f * s : 0;
    if (canvas->pixel_borders && width > 0 && width <= s)
        width = 1;
    float alpha = .44f + item->enabled * .56f;
    uint32_t bottom = (a->flags & NUI_GRADIENT) && fill ? blend(fill, t->canvas, .30f) : fill;
    if ((a->flags & NUI_ACCENT_GRADIENT) && fill)
        bottom = NUI_CRIMSON_RED_DARK;
    bool glass = item->handle == canvas->glass_panel || item->handle == canvas->glass_sides[0] ||
                 item->handle == canvas->glass_sides[1];
    if (glass && !canvas->pil_tasarrufu && canvas->backdrop_count) {
        uint32_t before = canvas->shape_count;
        sdf(canvas, box, parent, radii, (fill & ~255u) | 152u, 0, 0, 0, 0, 0, 1);
        if (canvas->shape_count != before) {
            nui_vk_shape_v1 *shape = &canvas->shapes[before];
            shape->radii[0] = -6;
            shape->effect[0] = (float)canvas->pixel_width;
            shape->effect[1] = (float)canvas->pixel_height;
            shape->effect[3] = 0;
            fill = bottom = 0;
        }
    }
    if (item->handle == canvas->wave_panel) {
        uint32_t before = canvas->shape_count;
        sdf(canvas, box, clip, radii, fill, 0, 0, 0, 0, 0, alpha);
        if (canvas->shape_count != before) {
            nui_vk_shape_v1 *shape = &canvas->shapes[before];
            shape->radii[0] = -8;
            if (canvas->wallpaper_width) {
                const float ratio = ((float)canvas->wallpaper_width / canvas->wallpaper_height) /
                                    (box.width / box.height);
                const float u = fminf(1, 1 / ratio), v = fminf(1, ratio);
                shape->radii[0] = -9;
                shape->radii[1] = canvas->wallpaper_system;
                rgba(shape->top, nui_crimson_tokens()->canvas, 1);
                shape->effect[0] = (1 - u) * .5f;
                shape->effect[1] = (1 - v) * .5f;
                shape->effect[2] = u;
                shape->effect[3] = v;
            }
        }
        fill = bottom = border = 0;
        width = 0;
    }
    if (fill || width || a->elevation)
        sdf(canvas, box, parent, radii, fill, bottom, border, width,
            a->flags & NUI_HIGHLIGHT ? .13f : .0f, edges[a->elevation]*s, alpha);
    if (item->handle == canvas->backdrop_end)
        canvas->backdrop_count = canvas->shape_count;
    if (item->focus > .001f && (kind == NUI_BUTTON || kind == NUI_TEXTBOX || kind == NUI_SWITCH || kind == NUI_SLIDER)) {
        nui_rect ring = {box.x-2*s,box.y-2*s,box.width+4*s,box.height+4*s};
        sdf(canvas, ring, parent, radii, 0, 0, t->accent, 1.25f*s, 0, 0, item->focus * .92f);
    }
    indicators(canvas, item, box, clip, alpha);
    if (visual.graph_count)
        canvas_sparkline(canvas, clip, visual.graph, visual.graph_count, t->accent);
    canvas_shimmer(canvas, clip, visual.shimmer);
    if (visual.burst_duration) {
        nui_particle_burst burst = {clip, visual.burst_start, visual.burst_seed, visual.burst_duration};
        uint32_t power = canvas->pil_tasarrufu;
        canvas->pil_tasarrufu |= visual.power_save;
        canvas_particles(canvas, &burst, visual.now);
        canvas->pil_tasarrufu = power;
    }
    base.item.style.foreground = (fg & ~255u) | (uint32_t)((fg & 255u) * alpha);
    base.item.style.font_size = item->explicit_style.mask & NUI_STYLE_FONT_SIZE ?
        item->explicit_style.font_size : a->version ? roles[a->typography] : 16;
    enum nui_path_icon icon = nui_read_icon_v1(canvas->visual_ui, item->handle);
    if (icon != NUI_PATH_ICON_COUNT) {
        const float side = fminf(fminf(box.width, box.height), base.item.text_bytes ? 20*s : 40*s);
        const float inset = base.item.text_bytes ? 10*s : (box.width - side) * .5f;
        canvas_icon_path(canvas, (nui_rect){clip.x/s, clip.y/s, clip.width/s, clip.height/s}, icon,
                         (box.x + inset)/s, (box.y + (box.height - side)*.5f)/s, side/s, fg);
        if (base.item.text_bytes) {
            box.x += side + 8*s;
            box.width = fmaxf(0, box.width - side - 8*s);
        }
    }
    if (kind == NUI_SWITCH) {
        if (a->flags & NUI_CHECK_MARK) {
            box.x += 38*s;
            box.width = fmaxf(0, box.width - 38*s);
        } else {
            box.width = fmaxf(0, box.width - 56*s);
        }
    }
    if (base.item.text_bytes || (kind == NUI_TEXTBOX && (base.item.focused || item->placeholder_bytes))) {
        if (canvas->bold_face && (a->flags & NUI_TEXT_BOLD)) {
            FT_Face regular = canvas->face;
            uint32_t regular_pixels = canvas->font_pixels;
            canvas->face = canvas->bold_face;
            canvas->font_pixels = canvas->bold_pixels;
            canvas->bold = 1;
            paint_text(canvas, &base, box, clip, item);
            canvas->bold = 0;
            canvas->bold_pixels = canvas->font_pixels;
            canvas->face = regular;
            canvas->font_pixels = regular_pixels;
        } else {
            paint_text(canvas, &base, box, clip, item);
        }
    }
    canvas->opacity = opacity;
}

int canvas_draw_modern(preview_canvas *canvas, nui_context *ui, uint32_t width, uint32_t height, float zoom, float opacity)
{
    canvas->modern = 1;
    canvas->failed = 0;
    canvas->shape_count = 0;
    canvas->backdrop_count = 0;
    canvas->pixel_width = width;
    canvas->pixel_height = height;
    canvas->zoom = zoom;
    canvas->opacity = opacity;
    canvas->origin_x = width / 2.0f;
    canvas->origin_y = height / 2.0f;
    canvas->visual_ui = ui;
    nui_get_tokens(ui, &canvas->tokens);
    int result = nui_visit_v3(ui, paint_modern, canvas) == NUI_OK && !canvas->failed;
    canvas->visual_ui = NULL;
    canvas->rounded_count = 0;
    return result;
}

void canvas_fill(preview_canvas *canvas, nui_rect box, nui_rect clip, float radius, uint32_t color)
{
    quad(canvas, box, clip, color, radius, 0, 1);
}

void canvas_outline(preview_canvas *canvas, nui_rect box, nui_rect clip, uint32_t color)
{
    quad(canvas, box, clip, color, 0, 1, 1);
}

void canvas_glow(preview_canvas *canvas, nui_rect box, nui_rect clip, float spread, uint32_t color)
{
    float radius = box.height * .5f;
    float radii[] = {radius, radius, radius, radius};
    uint32_t before = canvas->shape_count;
    sdf(canvas, box, clip, radii, 0, 0, color, 0, 0, spread, 1);
    if (canvas->shape_count != before)
        canvas->shapes[before].effect[3] = -1;
}

static nui_vk_shape_v1 *effect_shape(preview_canvas *canvas, nui_rect box, nui_rect clip, float kind,
                                     uint32_t color)
{
    float radii[] = {kind, 0, 0, 0};
    uint32_t before = canvas->shape_count;
    sdf(canvas, box, clip, radii, color, 0, 0, 0, 0, 0, 1);
    if (canvas->shape_count == before)
        return NULL;
    nui_vk_shape_v1 *shape = &canvas->shapes[before];
    shape->radii[0] = kind;
    return shape;
}

void canvas_path(preview_canvas *canvas, nui_rect clip, float x1, float y1, float x2, float y2,
                 float stroke, uint32_t color)
{
    float pad = stroke * .5f + 1;
    nui_rect box = {fminf(x1, x2) - pad, fminf(y1, y2) - pad,
                    fabsf(x2 - x1) + 2 * pad, fabsf(y2 - y1) + 2 * pad};
    nui_vk_shape_v1 *shape = effect_shape(canvas, box, clip, -2, color);
    if (!shape)
        return;
    shape->radii[1] = stroke * canvas->zoom * .5f;
    shape->effect[0] = (x1 - box.x) * canvas->zoom;
    shape->effect[1] = (y1 - box.y) * canvas->zoom;
    shape->effect[2] = (x2 - box.x) * canvas->zoom;
    shape->effect[3] = (y2 - box.y) * canvas->zoom;
}

void canvas_icon_path(preview_canvas *canvas, nui_rect clip, enum nui_path_icon icon,
                      float x, float y, float size, uint32_t color)
{
    const nui_icon_path_v1 *path = nui_icon_get_path_v1(icon);
    if (!path || !(size > 0) || !(color & 255u))
        return;
    const float s = canvas->scale;
    const nui_rect box = to_pixels((nui_rect){x, y, size, size}, s);
    clip = to_pixels(clip, s);
    if (canvas->modern) {
        nui_vk_shape_v1 *shape = effect_shape(canvas, box, clip, NUI_VK_SHAPE_ICON_PATH_V1, color);
        if (shape) {
            shape->radii[1] = path->stroke_width * .5f;
            shape->effect[0] = (float)path->first;
            shape->effect[1] = (float)path->count;
        }
        return;
    }
    nui_rect visible = intersect(box, clip);
    const float unit = NUI_ICON_VIEWBOX / box.width;
    for (int py = (int)floorf(visible.y); py < (int)ceilf(visible.y + visible.height); ++py)
        for (int px = (int)floorf(visible.x); px < (int)ceilf(visible.x + visible.width); ++px) {
            float alpha = nui_icon_coverage_v1(path, (px + .5f - box.x) * unit,
                                               (py + .5f - box.y) * unit, box.width);
            if (alpha > 0)
                quad(canvas, (nui_rect){px, py, 1, 1}, visible, color, 0, 0, alpha);
        }
}

void canvas_icon(preview_canvas *canvas, nui_rect clip, enum nui_icon icon,
                 float x, float y, float size, uint32_t color)
{
    canvas_icon_path(canvas, clip, nui_icon_path_id_v1(icon), x, y, size, color);
}

void canvas_nopen_mark(preview_canvas *canvas, nui_rect clip, float x, float y, float size)
{
    /* Three ribbon silhouettes from the Nopen mark. Coordinates use a 24 px view box. */
    const struct { float left, right, top_left, top_right, height; uint32_t color; } ribbons[] = {
        {3, 7.5f, 8, 5, 15, 0xf5f7ffffu},
        {16.5f, 21, 7, 4, 15, 0xf5f7ffffu},
        {7.5f, 16.5f, 5, 11.5f, 10.5f, 0xe51926ffu}
    };
    const float s = canvas->scale, unit = size * s / 24;
    for (unsigned i = 0; i < sizeof(ribbons)/sizeof(*ribbons); ++i) {
        const float width = (ribbons[i].right-ribbons[i].left)*unit;
        nui_vk_shape_v1 *shape = effect_shape(canvas,
            (nui_rect){x*s + ribbons[i].left*unit - 1, y*s, width + 2, size*s},
            to_pixels(clip, s), -11, ribbons[i].color);
        if (!shape)
            continue;
        shape->effect[0] = ribbons[i].top_left*unit * canvas->zoom;
        shape->effect[1] = ribbons[i].top_right*unit * canvas->zoom;
        shape->effect[2] = ribbons[i].height*unit * canvas->zoom;
        shape->effect[3] = canvas->zoom;
    }
}

static float graph_y(float sample, float height)
{
    return (1 - fminf(1, fmaxf(0, sample))) * (height - 4) + 2;
}

void canvas_sparkline(preview_canvas *canvas, nui_rect box, const float *samples, uint32_t count, uint32_t color)
{
    if (!samples || count < 2 || count > 256 || box.height < 4)
        return;
    const unsigned subdivisions = 4;
    float dx = box.width / ((count - 1) * subdivisions);
    float a = graph_y(samples[0], box.height);
    for (uint32_t i = 1; i < count; ++i) {
        for (unsigned step = 0; step < subdivisions; ++step) {
            float x = box.x + ((i - 1) * subdivisions + step) * dx;
            float t = (float)(step + 1) / subdivisions;
            float eased = t * t * (3 - 2 * t);
            float b = graph_y(samples[i - 1] + (samples[i] - samples[i - 1]) * eased, box.height);
            nui_vk_shape_v1 *shape = effect_shape(canvas, (nui_rect){x, box.y, dx, box.height}, box,
                                                 -3, (color & 0xffffff00u) | 112u);
            if (shape) {
                shape->effect[0] = a * canvas->zoom;
                shape->effect[1] = b * canvas->zoom;
                shape->effect[3] = 0;
            }
            canvas_path(canvas, box, x, box.y + a, x + dx, box.y + b, 1.7f * canvas->scale, color);
            a = b;
        }
    }
}

void canvas_shimmer(preview_canvas *canvas, nui_rect bounds, float progress)
{
    if (progress < 0 || progress >= 1)
        return;
    nui_vk_shape_v1 *shape = effect_shape(canvas, bounds, bounds, -4, 0xffffff30u);
    if (shape) {
        shape->effect[0] = progress;
        shape->effect[3] = 0;
    }
}

int canvas_particles(preview_canvas *canvas, const nui_particle_burst *burst, uint64_t now)
{
    if (!burst->duration || now < burst->started || now - burst->started >= burst->duration)
        return 0;
    float t = (float)(now - burst->started) / burst->duration;
    uint32_t state = burst->seed;
    uint32_t count = canvas->pil_tasarrufu ? 8 : 32;
    nui_rect box = burst->bounds;
    for (uint32_t i = 0; i < count; ++i) {
        state = state * 1664525u + 1013904223u;
        float angle = (float)(state >> 16) * (6.2831853f / 65536);
        float speed = 10 + (state & 31);
        float x = box.x + box.width * .21f + cosf(angle) * speed * t;
        float y = box.y + box.height * .5f + sinf(angle) * speed * t + t * t * 10;
        uint32_t color = (i % 2 ? 0xe5192600u : 0xffa0a600u) | (uint32_t)((1 - t) * 255);
        canvas_fill(canvas, (nui_rect){x, y, 3, 3}, box, 1.5f, color);
    }
    return 1;
}

void canvas_hud_text(preview_canvas *canvas, nui_rect box, const char *text, uint32_t color)
{
    nui_paint_item_v2 entry = {.item = {
        .kind = NUI_TEXT, .text = text, .text_bytes = (uint32_t)strlen(text),
        .style = {.foreground = color, .font_size = 13}
    }};
    paint_text(canvas, &entry, box, box, NULL);
}
