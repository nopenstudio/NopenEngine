#ifndef NOPENUI_INTERNAL_H
#define NOPENUI_INTERNAL_H

#include "nopenui/ui.h"

#define NUI_SLOTS 1024u
#define NUI_DEPTH 32u
#define NUI_TRACKS 16u
#define NUI_EVENTS 128u
#define NUI_STYLE_ALL 63u
#define NUI_DIMENSION_LIMIT 32768.0f

typedef struct {
    nui_handle id;
    nui_kind kind;
    uint32_t parent, first, last, next, prev;
    nui_layout_options layout;
    nui_style style;
    char *text;
    uint32_t bytes, caret, anchor;
    uint32_t label_bytes;
    char label[NUI_ACCESS_LABEL_LIMIT + 1u];
    nui_size desired;
    nui_rect bounds, clip;
} nui_node;

struct nui_context {
    nui_node nodes[NUI_SLOTS];
    uint32_t root, focus, hover, capture;
    nui_theme theme;
    float scale, width, height;
    nui_text_metrics measure;
    void *metrics_user;
    uint64_t revision;
    uint32_t layout_dirty;
    nui_event events[NUI_EVENTS];
    uint32_t event_read, event_count;
    char preedit[NUI_TEXT_LIMIT + 1u];
    uint32_t preedit_bytes;
};

uint32_t nui_slot(const nui_context *ui, nui_handle handle);
int nui_interactive(const nui_node *node);
void nui_invalidate(nui_context *ui, uint32_t layout);
nui_rect nui_intersect(nui_rect first, nui_rect second);
nui_style nui_resolve_style(const nui_context *ui, uint32_t index, uint32_t states);
void nui_update_layout(nui_context *ui);
void nui_event_push(nui_context *ui, nui_event_kind kind, uint32_t source);
void nui_focus(nui_context *ui, uint32_t index);

#endif
