#ifndef NOPENUI_ICON_H
#define NOPENUI_ICON_H

#include "nopenui/ui.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NUI_ICON_PATH_VERSION 1u
#define NUI_ICON_VIEWBOX 24u

/* Stable identifiers. New identifiers can be appended without changing v1. */
enum nui_path_icon {
    NUI_PATH_ICON_BATTERY_0 = 0,
    NUI_PATH_ICON_BATTERY_1 = 1,
    NUI_PATH_ICON_BATTERY_2 = 2,
    NUI_PATH_ICON_BATTERY_3 = 3,
    NUI_PATH_ICON_BELL = 4,
    NUI_PATH_ICON_BLUETOOTH = 5,
    NUI_PATH_ICON_CHARGING = 6,
    NUI_PATH_ICON_CHECK = 7,
    NUI_PATH_ICON_CHEVRON_LEFT = 8,
    NUI_PATH_ICON_CHEVRON_RIGHT = 9,
    NUI_PATH_ICON_CHIP = 10,
    NUI_PATH_ICON_CLOSE = 11,
    NUI_PATH_ICON_CLOUD = 12,
    NUI_PATH_ICON_DISPLAY = 13,
    NUI_PATH_ICON_DOCUMENT = 14,
    NUI_PATH_ICON_DOWNLOAD = 15,
    NUI_PATH_ICON_EDIT = 16,
    NUI_PATH_ICON_ETHERNET = 17,
    NUI_PATH_ICON_EYE = 18,
    NUI_PATH_ICON_EYE_OFF = 19,
    NUI_PATH_ICON_FOLDER = 20,
    NUI_PATH_ICON_FOLDER_OPEN = 21,
    NUI_PATH_ICON_GLOBE = 22,
    NUI_PATH_ICON_GRID = 23,
    NUI_PATH_ICON_HOME = 24,
    NUI_PATH_ICON_INFO = 25,
    NUI_PATH_ICON_LINK = 26,
    NUI_PATH_ICON_LOCK = 27,
    NUI_PATH_ICON_MENU = 28,
    NUI_PATH_ICON_MINUS = 29,
    NUI_PATH_ICON_MOON = 30,
    NUI_PATH_ICON_MUSIC = 31,
    NUI_PATH_ICON_PAUSE = 32,
    NUI_PATH_ICON_PHONE = 33,
    NUI_PATH_ICON_PHOTO = 34,
    NUI_PATH_ICON_PLAY = 35,
    NUI_PATH_ICON_PLUS = 36,
    NUI_PATH_ICON_POWER = 37,
    NUI_PATH_ICON_PULSE = 38,
    NUI_PATH_ICON_REPEAT = 39,
    NUI_PATH_ICON_SAVE = 40,
    NUI_PATH_ICON_SEARCH = 41,
    NUI_PATH_ICON_SETTINGS = 42,
    NUI_PATH_ICON_SHARE = 43,
    NUI_PATH_ICON_SHIELD = 44,
    NUI_PATH_ICON_SIGNAL = 45,
    NUI_PATH_ICON_SLIDERS = 46,
    NUI_PATH_ICON_STOP = 47,
    NUI_PATH_ICON_SYNC = 48,
    NUI_PATH_ICON_TERMINAL = 49,
    NUI_PATH_ICON_TRASH = 50,
    NUI_PATH_ICON_UNLOCK = 51,
    NUI_PATH_ICON_USER = 52,
    NUI_PATH_ICON_VIDEO = 53,
    NUI_PATH_ICON_VOLUME_0 = 54,
    NUI_PATH_ICON_VOLUME_1 = 55,
    NUI_PATH_ICON_VOLUME_2 = 56,
    NUI_PATH_ICON_VOLUME_3 = 57,
    NUI_PATH_ICON_WARNING = 58,
    NUI_PATH_ICON_WIFI_0 = 59,
    NUI_PATH_ICON_WIFI_1 = 60,
    NUI_PATH_ICON_WIFI_2 = 61,
    NUI_PATH_ICON_WIFI_3 = 62,
    NUI_PATH_ICON_WINDOW = 63,
    NUI_PATH_ICON_SMILE = 64,
    NUI_PATH_ICON_COUNT = 65
};

enum nui_icon_primitive_kind {
    NUI_ICON_SEGMENT, NUI_ICON_CIRCLE,
    NUI_ICON_ARC_CW, NUI_ICON_ARC_CCW,
    NUI_ICON_ARC_CW_LARGE, NUI_ICON_ARC_CCW_LARGE
};

/* Coordinates are in the 24 × 24 view box with +y downward.
 * Circles use x0/y0 as their center. Arcs include both endpoints.
 * The binary layout also matches the Vulkan std430 storage buffer. */
typedef struct {
    float x0, y0, x1, y1;
    float cx, cy, radius;
    uint32_t kind;
} nui_icon_primitive_v1;

typedef struct {
    uint32_t version, first, count;
    float stroke_width;
    const nui_icon_primitive_v1 *primitives;
} nui_icon_path_v1;

/* The returned geometry is immutable and lives as long as the library. */
NUI_API const nui_icon_path_v1 *nui_icon_get_path_v1(enum nui_path_icon);
/* Recognize the published SVG filename stem. COUNT means no match or no icon. */
NUI_API enum nui_path_icon nui_icon_find_v1(const char *);
NUI_API nui_status nui_set_icon_v1(nui_context *, nui_handle, enum nui_path_icon);
NUI_API enum nui_path_icon nui_read_icon_v1(const nui_context *, nui_handle);
/* Smooth analytic coverage at a sample in view-box units. pixel_size is the
 * physical width of the rendered icon. */
NUI_API float nui_icon_coverage_v1(const nui_icon_path_v1 *, float x, float y, float pixel_size);
/* Render a square A8 coverage mask without allocating. stride is in bytes. */
NUI_API nui_status nui_icon_raster_v1(enum nui_path_icon, uint8_t *alpha, uint32_t size, size_t stride);

#ifdef __cplusplus
}
#endif
#endif
