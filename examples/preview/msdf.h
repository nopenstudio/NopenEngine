#ifndef NOPENUI_MSDF_H
#define NOPENUI_MSDF_H

#include FT_OUTLINE_H

#define MSDF_CELL 40u
#define MSDF_COLS 16u
#define MSDF_SIDE (MSDF_CELL * MSDF_COLS)
#define MSDF_EM 26u
#define MSDF_RANGE 8.f

typedef struct { float x, y; } outline_point;
typedef struct { outline_point a, b; unsigned color; } outline_line;
typedef struct {
    outline_line segment[1024];
    outline_point first, last;
    unsigned count, color;
    float left, top;
} glyph_outline;

static outline_point outline_position(const FT_Vector *point, const glyph_outline *outline)
{
    return (outline_point){point->x / 64.f - outline->left, outline->top - point->y / 64.f};
}

static int outline_add(glyph_outline *outline, outline_point end)
{
    outline_point start = outline->last;
    if (start.x == end.x && start.y == end.y)
        return 0;
    if (outline->count == sizeof(outline->segment) / sizeof(*outline->segment))
        return 1;
    outline->segment[outline->count++] = (outline_line){start, end, outline->color};
    outline->last = end;
    return 0;
}

static void outline_color(glyph_outline *outline)
{
    static const unsigned colors[] = {3, 6, 5};
    outline->color = colors[outline->count % 3];
}

static int outline_move(const FT_Vector *point, void *user)
{
    glyph_outline *outline = user;
    if (outline_add(outline, outline->first))
        return 1;
    outline->first = outline->last = outline_position(point, outline);
    outline_color(outline);
    return 0;
}

static int outline_straight(const FT_Vector *point, void *user)
{
    glyph_outline *outline = user;
    outline_color(outline);
    return outline_add(outline, outline_position(point, outline));
}

static outline_point outline_mix(outline_point a, outline_point b, float t)
{
    return (outline_point){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static int outline_quadratic(const FT_Vector *control, const FT_Vector *end, void *user)
{
    glyph_outline *outline = user;
    outline_color(outline);
    outline_point a = outline->last, b = outline_position(control, outline), c = outline_position(end, outline);
    for (unsigned i = 1; i <= 6; ++i) {
        float t = i / 6.f;
        if (outline_add(outline, outline_mix(outline_mix(a, b, t), outline_mix(b, c, t), t)))
            return 1;
    }
    return 0;
}

static int outline_cubic(const FT_Vector *first, const FT_Vector *second, const FT_Vector *end, void *user)
{
    glyph_outline *outline = user;
    outline_color(outline);
    outline_point a = outline->last, b = outline_position(first, outline);
    outline_point c = outline_position(second, outline), d = outline_position(end, outline);
    for (unsigned i = 1; i <= 8; ++i) {
        float t = i / 8.f;
        outline_point ab = outline_mix(a, b, t), bc = outline_mix(b, c, t), cd = outline_mix(c, d, t);
        if (outline_add(outline, outline_mix(outline_mix(ab, bc, t), outline_mix(bc, cd, t), t)))
            return 1;
    }
    return 0;
}

static void outline_pixel(const glyph_outline *outline, float x, float y, unsigned char *rgba)
{
    float channel[3] = {16, 16, 16};
    int winding = 0;
    for (unsigned i = 0; i < outline->count; ++i) {
        outline_line segment = outline->segment[i];
        outline_point a = segment.a, b = segment.b;
        float dx = b.x - a.x, dy = b.y - a.y;
        float px = x - a.x, py = y - a.y;
        float f = (px * dx + py * dy) / (dx * dx + dy * dy);
        f = f < 0 ? 0 : f > 1 ? 1 : f;
        float ex = px - f * dx, ey = py - f * dy;
        float distance = ex * ex + ey * ey;
        for (unsigned component = 0; component < 3; ++component)
            if ((segment.color & (1u << component)) && distance < channel[component])
                channel[component] = distance;
        if ((a.y <= y && y < b.y) || (b.y <= y && y < a.y))
            if (px < dx * py / dy)
                winding += dy > 0 ? 1 : -1;
    }
    for (unsigned i = 0; i < 3; ++i)
        rgba[i] = (unsigned char)roundf(255 * (.5f + (winding ? 1 : -1) * sqrtf(channel[i]) / MSDF_RANGE));
    rgba[3] = 255;
}

static int outline_field(FT_Face face, unsigned char *rgba, unsigned slot, float *left, float *top)
{
    FT_Outline *shape = &face->glyph->outline;
    FT_BBox bounds;
    FT_Outline_Get_CBox(shape, &bounds);
    glyph_outline outline = {
        .left = floorf(bounds.xMin / 64.f) - 5,
        .top = ceilf(bounds.yMax / 64.f) + 5
    };
    FT_Outline_Funcs funcs = {outline_move, outline_straight, outline_quadratic, outline_cubic, 0, 0};
    if (!shape->n_points || bounds.xMax / 64.f - outline.left > MSDF_CELL - 5 ||
        outline.top - bounds.yMin / 64.f > MSDF_CELL - 5 ||
        FT_Outline_Decompose(shape, &funcs, &outline) || outline_add(&outline, outline.first))
        return 0;
    unsigned base_x = (slot % MSDF_COLS) * MSDF_CELL, base_y = (slot / MSDF_COLS) * MSDF_CELL;
    for (unsigned y = 0; y < MSDF_CELL; ++y)
        for (unsigned x = 0; x < MSDF_CELL; ++x)
            outline_pixel(&outline, x + .5f, y + .5f, rgba + 4 * ((base_y + y) * MSDF_SIDE + base_x + x));
    *left = outline.left;
    *top = outline.top;
    return 1;
}
#endif
