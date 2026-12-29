#ifndef NOPENUI_CRIMSON_H
#define NOPENUI_CRIMSON_H

#include "nopenui/modern.h"
#include "nopenui/icon.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NUI_CRIMSON_CARD 0x14161de6u
#define NUI_CRIMSON_LINE 0x262a36ffu
#define NUI_CRIMSON_DIVIDER 0x222632ffu
#define NUI_CRIMSON_RED 0xe51926ffu
#define NUI_CRIMSON_RED_DARK 0x8c101bffu
#define NUI_CRIMSON_RED_EDGE 0xf14350ffu
#define NUI_CRIMSON_INK 0xf2f4f8ffu
#define NUI_CRIMSON_SILVER 0x8b93a6ffu

enum nui_crimson_surface {
    NUI_CRIMSON_PANEL, NUI_CRIMSON_ACTIVE, NUI_CRIMSON_ACTION,
    NUI_CRIMSON_DONE, NUI_CRIMSON_IN_PROGRESS, NUI_CRIMSON_WAITING
};

NUI_API const nui_tokens *nui_crimson_tokens(void);
NUI_API nui_status nui_crimson_style(nui_context *, nui_handle, enum nui_crimson_surface, float radius);

enum nui_icon {
    NUI_ICON_HOME, NUI_ICON_SYNC, NUI_ICON_DOCUMENT, NUI_ICON_PHOTO, NUI_ICON_DOWNLOAD,
    NUI_ICON_MUSIC, NUI_ICON_VIDEO, NUI_ICON_CHIP, NUI_ICON_TASKS, NUI_ICON_DRIVE,
    NUI_ICON_DATABASE, NUI_ICON_PULSE, NUI_ICON_BOLT, NUI_ICON_ORBIT, NUI_ICON_WINDOWS,
    NUI_ICON_ANDROID, NUI_ICON_TERMINAL, NUI_ICON_FOCUS, NUI_ICON_DISPLAY, NUI_ICON_SETTINGS,
    NUI_ICON_MARK, NUI_ICON_WIFI, NUI_ICON_VOLUME, NUI_ICON_BELL, NUI_ICON_BATTERY,
    NUI_ICON_POWER, NUI_ICON_GRID, NUI_ICON_PLUS, NUI_ICON_CHECK, NUI_ICON_SHIELD, NUI_ICON_LOCK
};

NUI_API enum nui_path_icon nui_icon_path_id_v1(enum nui_icon);

/* Emits round-ended segments in a normalized 16 × 16 view box. */
typedef void (*nui_icon_segment)(void *, float x1, float y1, float x2, float y2);
NUI_API void nui_icon_visit(enum nui_icon, nui_icon_segment, void *);

#ifdef __cplusplus
}
#endif
#endif
