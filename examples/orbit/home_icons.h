#ifndef NOPENIUM_HOME_ICONS_H
#define NOPENIUM_HOME_ICONS_H

/* Icon coordinates use a 16 × 16 view box. Successive points form a
 * round-ended SDF stroke. A negative x starts a separate contour. */
typedef struct { int8_t x, y; } home_point;
typedef struct { const home_point *point; size_t count; } home_icon;

#define HOME_ICON(name, ...) \
    static const home_point name##_points[] = {__VA_ARGS__}; \
    static const home_icon name = { name##_points, sizeof(name##_points) / sizeof(*name##_points) }

HOME_ICON(icon_home, {1,7},{8,1},{15,7}, {-1,0}, {3,6},{3,15},{6,15},{6,10},{10,10},{10,15},{13,15},{13,6});
HOME_ICON(icon_sync, {14,6},{12,3},{8,2},{4,3},{2,6}, {-1,0}, {14,2},{14,6},{10,6},
          {-1,0}, {2,10},{4,13},{8,14},{12,13},{14,10}, {-1,0}, {2,14},{2,10},{6,10});
HOME_ICON(icon_document, {3,1},{10,1},{13,4},{13,15},{3,15},{3,1}, {-1,0},
          {9,1},{9,5},{13,5}, {-1,0}, {6,8},{10,8}, {-1,0}, {6,11},{10,11});
HOME_ICON(icon_photo, {2,3},{14,3},{14,13},{2,13},{2,3}, {-1,0}, {2,12},{6,8},{9,11},{11,9},{14,12},
          {-1,0}, {10,6},{11,6});
HOME_ICON(icon_download, {8,1},{8,10}, {-1,0}, {5,7},{8,10},{11,7}, {-1,0}, {2,10},{2,14},{14,14},{14,10});
HOME_ICON(icon_music, {5,12},{5,4},{13,2},{13,10},{11,11},{9,10},{11,9},{13,10}, {-1,0},
          {5,12},{3,14},{1,13},{3,12},{5,12}, {-1,0}, {5,7},{13,5});
HOME_ICON(icon_video, {2,3},{14,3},{14,13},{2,13},{2,3}, {-1,0}, {6,5},{11,8},{6,11},{6,5});
HOME_ICON(icon_chip, {4,4},{12,4},{12,12},{4,12},{4,4}, {-1,0}, {6,1},{6,4}, {-1,0}, {10,1},{10,4},
          {-1,0}, {6,12},{6,15}, {-1,0}, {10,12},{10,15}, {-1,0}, {1,6},{4,6}, {-1,0}, {1,10},{4,10},
          {-1,0}, {12,6},{15,6}, {-1,0}, {12,10},{15,10});
HOME_ICON(icon_tasks, {4,3},{2,3},{2,15},{14,15},{14,3},{12,3}, {-1,0}, {5,1},{11,1},{11,5},{5,5},{5,1},
          {-1,0}, {5,10},{7,12},{11,8});
HOME_ICON(icon_disk, {2,10},{4,3},{12,3},{14,10},{14,14},{2,14},{2,10},{14,10}, {-1,0}, {4,12},{5,12});
HOME_ICON(icon_pulse, {1,9},{5,9},{7,3},{9,13},{11,7},{15,7});
HOME_ICON(icon_bolt, {9,1},{3,9},{7,9},{6,15},{13,7},{9,7},{9,1});
HOME_ICON(icon_orbit, {8,1},{13,3},{15,8},{13,13},{8,15},{3,13},{1,8},{3,3},{8,1},
          {-1,0}, {5,8},{8,5},{11,8},{8,11},{5,8});
HOME_ICON(icon_windows, {2,3},{14,1},{14,15},{2,13},{2,3}, {-1,0}, {7,2},{7,14}, {-1,0}, {2,8},{14,8});
HOME_ICON(icon_android, {2,12},{2,8},{4,5},{8,4},{12,5},{14,8},{14,12},{2,12}, {-1,0},
          {3,2},{5,5}, {-1,0}, {13,2},{11,5}, {-1,0}, {5,8},{5,9}, {-1,0}, {11,8},{11,9});
HOME_ICON(icon_terminal, {2,3},{7,8},{2,13}, {-1,0}, {8,13},{14,13});
HOME_ICON(icon_focus, {5,2},{2,2},{2,5}, {-1,0}, {11,2},{14,2},{14,5}, {-1,0}, {2,11},{2,14},{5,14},
          {-1,0}, {14,11},{14,14},{11,14}, {-1,0}, {8,5},{11,8},{8,11},{5,8},{8,5});
HOME_ICON(icon_display, {1,2},{15,2},{15,12},{1,12},{1,2}, {-1,0}, {8,12},{8,15}, {-1,0}, {5,15},{11,15});
HOME_ICON(icon_settings, {2,4},{14,4}, {-1,0}, {2,8},{14,8}, {-1,0}, {2,12},{14,12},
          {-1,0}, {6,2},{6,6}, {-1,0}, {11,6},{11,10}, {-1,0}, {5,10},{5,14});
HOME_ICON(icon_mark, {2,14},{2,2},{14,14},{14,2});

#undef HOME_ICON

static void draw_home_icon(preview_canvas *canvas, nui_rect clip, const home_icon *icon,
                           float x, float y, float size, float thickness, uint32_t color)
{
    float scale = size / 16;
    for (size_t i = 1; i < icon->count; ++i) {
        home_point a = icon->point[i - 1], b = icon->point[i];
        if (a.x >= 0 && b.x >= 0)
            canvas_path(canvas, clip, x + a.x * scale, y + a.y * scale,
                        x + b.x * scale, y + b.y * scale, thickness, color);
    }
}
#endif
