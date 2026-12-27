#ifndef NOPENIUM_SHOWCASE_VIEW_H
#define NOPENIUM_SHOWCASE_VIEW_H
#include "canvas.h"
#include "nopenui/script.h"

typedef struct {
    nui_context *ui;
    nui_script *script[4];
    nui_handle window, sidebar, split, columns, chrome, notes, input, save, reset, dark, notice, slider, progress;
    nui_handle status, number, tabs, nav_notes, nav_settings, close, minimize;
    nui_handle rows[14], row_controls[14], note_badge;
    char latest[NUI_TEXT_LIMIT + 1u];
    uint32_t scripts_run, width, height;
    float scale;
    int failed, request;
} showcase;

enum { SHOW_CLOSE = 1, SHOW_MINIMIZE };

int showcase_open(showcase *, const char *assets);
void showcase_close(showcase *);
int showcase_size(showcase *, preview_canvas *, uint32_t width, uint32_t height, float scale);
int showcase_input(showcase *, const nui_input *);
int showcase_click(showcase *, nui_handle);

#endif
