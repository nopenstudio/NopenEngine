#include "nopenui/crimson.h"

#include <stddef.h>

const nui_tokens *nui_crimson_tokens(void)
{
    static const nui_tokens tokens = {
        .canvas = 0x0b0c10ffu, .surface = NUI_CRIMSON_CARD, .elevated = 0x191c25ffu,
        .card = NUI_CRIMSON_CARD, .accent = NUI_CRIMSON_RED, .danger = NUI_CRIMSON_RED,
        .success = 0x77db98ffu, .text = NUI_CRIMSON_INK, .muted = NUI_CRIMSON_SILVER,
        .line = NUI_CRIMSON_LINE, .on_accent = NUI_CRIMSON_INK
    };
    return &tokens;
}

nui_status nui_crimson_style(nui_context *ui, nui_handle node, enum nui_crimson_surface surface, float radius)
{
    static const struct { uint32_t fill, edge, flags; } styles[] = {
        [NUI_CRIMSON_PANEL] = {NUI_CRIMSON_CARD, NUI_CRIMSON_LINE, 0},
        [NUI_CRIMSON_ACTIVE] = {NUI_CRIMSON_RED, NUI_CRIMSON_RED_EDGE, NUI_ACCENT_GRADIENT},
        [NUI_CRIMSON_ACTION] = {0x301419f5u, NUI_CRIMSON_RED_EDGE, 0},
        [NUI_CRIMSON_DONE] = {0x13261ce6u, 0x34764cffu, 0},
        [NUI_CRIMSON_IN_PROGRESS] = {0x2a1318e6u, 0xa52a38ffu, 0},
        [NUI_CRIMSON_WAITING] = {0x1c2029e6u, 0x494f60ffu, 0}
    };
    if ((unsigned)surface >= sizeof(styles) / sizeof(*styles))
        return NUI_INVALID;
    nui_status status = nui_set_appearance(ui, node, &(nui_appearance){
        .version = NUI_MODERN_VERSION, .flags = styles[surface].flags,
        .corner = {radius, radius, radius, radius}
    });
    if (status != NUI_OK)
        return status;
    return nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH,
        .background = styles[surface].fill, .border = styles[surface].edge, .border_width = 1
    });
}

typedef struct { int8_t x, y; } icon_point;
typedef struct { const icon_point *point; size_t count; } icon_path;

#define ICON(name, ...) \
    static const icon_point name##_points[] = {__VA_ARGS__}; \
    static const icon_path name = { name##_points, sizeof(name##_points) / sizeof(*name##_points) }

ICON(icon_home, {1,7},{8,1},{15,7}, {-1,0}, {3,6},{3,15},{6,15},{6,10},{10,10},{10,15},{13,15},{13,6});
ICON(icon_sync, {14,6},{12,3},{8,2},{4,3},{2,6}, {-1,0}, {14,2},{14,6},{10,6},
          {-1,0}, {2,10},{4,13},{8,14},{12,13},{14,10}, {-1,0}, {2,14},{2,10},{6,10});
ICON(icon_document, {3,1},{10,1},{13,4},{13,15},{3,15},{3,1}, {-1,0},
          {9,1},{9,5},{13,5}, {-1,0}, {6,8},{10,8}, {-1,0}, {6,11},{10,11});
ICON(icon_photo, {2,3},{14,3},{14,13},{2,13},{2,3}, {-1,0}, {2,12},{6,8},{9,11},{11,9},{14,12},
          {-1,0}, {10,6},{11,6});
ICON(icon_download, {8,1},{8,10}, {-1,0}, {5,7},{8,10},{11,7}, {-1,0}, {2,10},{2,14},{14,14},{14,10});
ICON(icon_music, {5,12},{5,4},{13,2},{13,10},{11,11},{9,10},{11,9},{13,10}, {-1,0},
          {5,12},{3,14},{1,13},{3,12},{5,12}, {-1,0}, {5,7},{13,5});
ICON(icon_video, {2,3},{14,3},{14,13},{2,13},{2,3}, {-1,0}, {6,5},{11,8},{6,11},{6,5});
ICON(icon_chip, {4,4},{12,4},{12,12},{4,12},{4,4}, {-1,0}, {6,1},{6,4}, {-1,0}, {10,1},{10,4},
          {-1,0}, {6,12},{6,15}, {-1,0}, {10,12},{10,15}, {-1,0}, {1,6},{4,6}, {-1,0}, {1,10},{4,10},
          {-1,0}, {12,6},{15,6}, {-1,0}, {12,10},{15,10});
ICON(icon_tasks, {4,3},{2,3},{2,15},{14,15},{14,3},{12,3}, {-1,0}, {5,1},{11,1},{11,5},{5,5},{5,1},
          {-1,0}, {5,10},{7,12},{11,8});
ICON(icon_disk, {2,10},{4,3},{12,3},{14,10},{14,14},{2,14},{2,10},{14,10}, {-1,0}, {4,12},{5,12});
ICON(icon_pulse, {1,9},{5,9},{7,3},{9,13},{11,7},{15,7});
ICON(icon_bolt, {9,1},{3,9},{7,9},{6,15},{13,7},{9,7},{9,1});
ICON(icon_orbit, {1,5},{8,1},{15,5},{8,9},{1,5},
          {-1,0}, {1,8},{8,12},{15,8}, {-1,0}, {1,11},{8,15},{15,11});
ICON(icon_windows, {2,3},{14,1},{14,15},{2,13},{2,3}, {-1,0}, {7,2},{7,14}, {-1,0}, {2,8},{14,8});
ICON(icon_android, {2,12},{2,8},{4,5},{8,4},{12,5},{14,8},{14,12},{2,12}, {-1,0},
          {3,2},{5,5}, {-1,0}, {13,2},{11,5}, {-1,0}, {5,8},{5,9}, {-1,0}, {11,8},{11,9});
ICON(icon_terminal, {2,3},{7,8},{2,13}, {-1,0}, {8,13},{14,13});
ICON(icon_focus, {5,2},{2,2},{2,5}, {-1,0}, {11,2},{14,2},{14,5}, {-1,0}, {2,11},{2,14},{5,14},
          {-1,0}, {14,11},{14,14},{11,14}, {-1,0}, {8,5},{11,8},{8,11},{5,8},{8,5});
ICON(icon_display, {1,2},{15,2},{15,12},{1,12},{1,2}, {-1,0}, {8,12},{8,15}, {-1,0}, {5,15},{11,15});
ICON(icon_settings, {6,1},{10,1},{11,4},{14,4},{16,7},{14,9},{15,12},{12,14},
          {9,13},{8,16},{5,15},{5,12},{2,12},{1,9},{3,7},{2,4},{5,3},{6,1},
          {-1,0}, {8,5},{10,6},{11,8},{10,10},{8,11},{6,10},{5,8},{6,6},{8,5});
ICON(icon_mark, {1,13},{4,3},{11,10},{15,2});
ICON(icon_database, {1,4},{2,2},{5,1},{11,1},{14,2},{15,4},{14,6},{11,7},{5,7},{2,6},{1,4},
     {1,13},{3,15},{7,16},{10,16},{14,15},{15,13},{15,4}, {-1,0}, {1,8},{3,10},{7,11},{10,11},{14,10},{15,8});
ICON(icon_wifi, {1,5},{4,3},{8,2},{12,3},{15,5}, {-1,0}, {3,8},{6,6},{10,6},{13,8},
     {-1,0}, {6,11},{8,10},{10,11}, {-1,0}, {8,14},{8,14});
ICON(icon_volume, {1,6},{4,6},{8,2},{8,14},{4,10},{1,10},{1,6}, {-1,0}, {11,5},{12,8},{11,11},
     {-1,0}, {13,3},{15,6},{15,10},{13,13});
ICON(icon_bell, {1,12},{3,10},{3,6},{4,3},{6,2},{10,2},{12,3},{13,6},{13,10},{15,12},{1,12},
     {-1,0}, {7,15},{9,15});
ICON(icon_battery, {1,4},{13,4},{13,12},{1,12},{1,4}, {-1,0}, {15,7},{15,9},
     {-1,0}, {3,7},{11,7}, {-1,0}, {3,9},{11,9});
ICON(icon_power, {8,1},{8,7}, {-1,0}, {4,3},{2,6},{2,10},{4,13},{8,15},{12,13},{14,10},{14,6},{12,3});
ICON(icon_grid, {2,2},{2,2}, {-1,0},{8,2},{8,2}, {-1,0},{14,2},{14,2},
     {-1,0},{2,8},{2,8}, {-1,0},{8,8},{8,8}, {-1,0},{14,8},{14,8},
     {-1,0},{2,14},{2,14}, {-1,0},{8,14},{8,14}, {-1,0},{14,14},{14,14});
ICON(icon_plus, {3,8},{13,8}, {-1,0}, {8,3},{8,13});
ICON(icon_check, {3,8},{6,11},{13,4});
ICON(icon_shield, {8,1},{14,3},{14,8},{13,11},{11,13},{8,15},{5,13},{3,11},{2,8},{2,3},{8,1},
     {-1,0},{5,8},{7,10},{11,6});
ICON(icon_lock, {3,7},{13,7},{13,15},{3,15},{3,7}, {-1,0},{5,7},{5,3},{7,1},{9,1},{11,3},{11,7},
     {-1,0},{8,10},{8,12});


void nui_icon_visit(enum nui_icon icon, nui_icon_segment segment, void *user)
{
    static const icon_path *const paths[] = {
        &icon_home, &icon_sync, &icon_document, &icon_photo, &icon_download,
        &icon_music, &icon_video, &icon_chip, &icon_tasks, &icon_disk,
        &icon_database, &icon_pulse, &icon_bolt, &icon_orbit, &icon_windows,
        &icon_android, &icon_terminal, &icon_focus, &icon_display, &icon_settings,
        &icon_mark, &icon_wifi, &icon_volume, &icon_bell, &icon_battery,
        &icon_power, &icon_grid, &icon_plus, &icon_check, &icon_shield, &icon_lock
    };
    if (!segment || (unsigned)icon >= sizeof(paths) / sizeof(*paths))
        return;
    const icon_path *path = paths[icon];
    for (size_t i = 1; i < path->count; ++i) {
        icon_point a = path->point[i - 1], b = path->point[i];
        if (a.x >= 0 && b.x >= 0)
            segment(user, a.x, a.y, b.x, b.y);
    }
}
