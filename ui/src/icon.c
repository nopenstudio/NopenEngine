#include "nopenui/crimson.h"
#include "internal.h"
#include "icon_geometry.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

const nui_icon_path_v1 *nui_icon_get_path_v1(enum nui_path_icon icon)
{
    return (unsigned)icon < NUI_PATH_ICON_COUNT ? &icon_paths[icon] : NULL;
}

enum nui_path_icon nui_icon_find_v1(const char *name)
{
    if (name)
        for (unsigned i = 0; i < NUI_PATH_ICON_COUNT; ++i)
            if (!strcmp(name, icon_names[i]))
                return (enum nui_path_icon)i;
    return NUI_PATH_ICON_COUNT;
}

nui_status nui_set_icon_v1(nui_context *ui, nui_handle node, enum nui_path_icon icon)
{
    uint32_t slot = nui_slot(ui, node);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if ((unsigned)icon > NUI_PATH_ICON_COUNT)
        return NUI_INVALID;
    unsigned value = icon == NUI_PATH_ICON_COUNT ? 0 : (unsigned)icon + 1;
    if (ui->nodes[slot].icon != value) {
        ui->nodes[slot].icon = value;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

enum nui_path_icon nui_read_icon_v1(const nui_context *ui, nui_handle node)
{
    uint32_t slot = nui_slot(ui, node);
    return slot && ui->nodes[slot].icon ? (enum nui_path_icon)(ui->nodes[slot].icon - 1) : NUI_PATH_ICON_COUNT;
}

enum nui_path_icon nui_icon_path_id_v1(enum nui_icon icon)
{
    static const enum nui_path_icon ids[] = {
        NUI_PATH_ICON_HOME, NUI_PATH_ICON_SYNC, NUI_PATH_ICON_DOCUMENT, NUI_PATH_ICON_PHOTO, NUI_PATH_ICON_DOWNLOAD,
        NUI_PATH_ICON_MUSIC, NUI_PATH_ICON_VIDEO, NUI_PATH_ICON_CHIP, NUI_PATH_ICON_MENU, NUI_PATH_ICON_SAVE,
        NUI_PATH_ICON_FOLDER, NUI_PATH_ICON_PULSE, NUI_PATH_ICON_SLIDERS, NUI_PATH_ICON_FOLDER_OPEN, NUI_PATH_ICON_WINDOW,
        NUI_PATH_ICON_PHONE, NUI_PATH_ICON_TERMINAL, NUI_PATH_ICON_MOON, NUI_PATH_ICON_DISPLAY, NUI_PATH_ICON_SETTINGS,
        NUI_PATH_ICON_GLOBE, NUI_PATH_ICON_WIFI_3, NUI_PATH_ICON_VOLUME_3, NUI_PATH_ICON_BELL, NUI_PATH_ICON_BATTERY_3,
        NUI_PATH_ICON_POWER, NUI_PATH_ICON_GRID, NUI_PATH_ICON_PLUS, NUI_PATH_ICON_CHECK, NUI_PATH_ICON_SHIELD,
        NUI_PATH_ICON_LOCK
    };
    return (unsigned)icon < sizeof(ids) / sizeof(*ids) ? ids[icon] : NUI_PATH_ICON_COUNT;
}

static float cross(float ax, float ay, float bx, float by)
{
    return ax * by - ay * bx;
}

static float primitive_distance(const nui_icon_primitive_v1 *p, float x, float y)
{
    float ax = x - p->x0, ay = y - p->y0;
    if (p->kind == NUI_ICON_SEGMENT) {
        float dx = p->x1 - p->x0, dy = p->y1 - p->y0;
        float t = fmaxf(0, fminf(1, (ax * dx + ay * dy) / (dx * dx + dy * dy)));
        return sqrtf((ax - t * dx) * (ax - t * dx) + (ay - t * dy) * (ay - t * dy));
    }
    if (p->kind == NUI_ICON_CIRCLE)
        return fabsf(sqrtf(ax * ax + ay * ay) - p->radius);

    float dx = x - p->cx, dy = y - p->cy;
    float after = cross(p->x0 - p->cx, p->y0 - p->cy, dx, dy);
    float before = cross(dx, dy, p->x1 - p->cx, p->y1 - p->cy);
    if (p->kind == NUI_ICON_ARC_CCW || p->kind == NUI_ICON_ARC_CCW_LARGE) {
        after = -after;
        before = -before;
    }
    if (p->kind >= NUI_ICON_ARC_CW_LARGE ? after >= 0 || before >= 0 : after >= 0 && before >= 0)
        return fabsf(sqrtf(dx * dx + dy * dy) - p->radius);
    float bx = x - p->x1, by = y - p->y1;
    return sqrtf(fminf(ax * ax + ay * ay, bx * bx + by * by));
}

float nui_icon_coverage_v1(const nui_icon_path_v1 *path, float x, float y, float pixel_size)
{
    if (!path || path->version != NUI_ICON_PATH_VERSION || !(pixel_size > 0))
        return 0;
    float distance = INFINITY;
    for (uint32_t i = 0; i < path->count; ++i)
        distance = fminf(distance, primitive_distance(&path->primitives[i], x, y));
    float signed_pixels = (distance - path->stroke_width * .5f) * pixel_size / NUI_ICON_VIEWBOX;
    float t = fmaxf(0, fminf(1, (signed_pixels + .55f) / 1.1f));
    return 1 - t * t * (3 - 2 * t);
}

nui_status nui_icon_raster_v1(enum nui_path_icon icon, uint8_t *alpha, uint32_t size, size_t stride)
{
    const nui_icon_path_v1 *path = nui_icon_get_path_v1(icon);
    if (!path || !alpha || !size || stride < size || stride > SIZE_MAX / size)
        return NUI_INVALID;
    float unit = (float)NUI_ICON_VIEWBOX / size;
    for (uint32_t y = 0; y < size; ++y)
        for (uint32_t x = 0; x < size; ++x)
            alpha[(size_t)y * stride + x] = (uint8_t)lroundf(255 *
                nui_icon_coverage_v1(path, (x + .5f) * unit, (y + .5f) * unit, (float)size));
    return NUI_OK;
}

void nui_icon_visit(enum nui_icon icon, nui_icon_segment segment, void *user)
{
    const nui_icon_path_v1 *path = nui_icon_get_path_v1(nui_icon_path_id_v1(icon));
    if (!segment || !path)
        return;
    const float scale = 16.f / NUI_ICON_VIEWBOX, turn = 6.28318530718f;
    for (uint32_t i = 0; i < path->count; ++i) {
        const nui_icon_primitive_v1 *p = &path->primitives[i];
        if (p->kind == NUI_ICON_SEGMENT) {
            segment(user, p->x0 * scale, p->y0 * scale, p->x1 * scale, p->y1 * scale);
            continue;
        }
        bool circle = p->kind == NUI_ICON_CIRCLE;
        float cx = circle ? p->x0 : p->cx, cy = circle ? p->y0 : p->cy;
        float start = circle ? 0 : atan2f(p->y0 - cy, p->x0 - cx);
        float sweep = circle ? turn : atan2f(p->y1 - cy, p->x1 - cx) - start;
        if (!circle) {
            bool clockwise = p->kind == NUI_ICON_ARC_CW || p->kind == NUI_ICON_ARC_CW_LARGE;
            if (clockwise && sweep < 0)
                sweep += turn;
            if (!clockwise && sweep > 0)
                sweep -= turn;
        }
        unsigned steps = (unsigned)ceilf(fabsf(sweep) * 4);
        float x = cx + cosf(start) * p->radius, y = cy + sinf(start) * p->radius;
        for (unsigned step = 1; step <= steps; ++step) {
            float angle = start + sweep * step / steps;
            float next_x = cx + cosf(angle) * p->radius, next_y = cy + sinf(angle) * p->radius;
            segment(user, x * scale, y * scale, next_x * scale, next_y * scale);
            x = next_x;
            y = next_y;
        }
    }
}
