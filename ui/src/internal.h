#ifndef NOPENUI_INTERNAL_H
#define NOPENUI_INTERNAL_H

#include "nopenui/modern.h"

#define NUI_SLOTS 1024u
#define NUI_DEPTH 32u
#define NUI_TRACKS 16u
#define NUI_EVENTS 128u
#define NUI_STYLE_ALL 63u
#define NUI_DIMENSION_LIMIT 32768.0f

typedef struct {
    float current, start, target;
    uint64_t epoch;
    uint32_t duration;
} nui_motion;

typedef struct {
    nui_handle id;
    nui_kind kind;
    uint32_t parent, first, last, next, prev;
    uint32_t paint_first, paint_last, paint_next, paint_prev;
    uint32_t row_span, column_span, row_tracks, column_tracks, sticky;
    int32_t z_index;
    nui_track rows[NUI_TRACKS], columns[NUI_TRACKS];
    nui_layout_options layout;
    nui_style style;
    char text[NUI_TEXT_LIMIT + 1];
    uint32_t bytes, caret, anchor;
    uint32_t label_bytes;
    char label[NUI_ACCESS_LABEL_LIMIT + 1u];
    nui_size desired;
    nui_rect bounds, clip, parent_clip, position;
    uint32_t positioned;
    nui_appearance modern;
    uint32_t placeholder_bytes, initialized, child_count;
    char placeholder[NUI_PLACEHOLDER_LIMIT + 1u];
    float value, scroll_limit, scroll_target, overshoot;
    uint64_t scroll_epoch;
    nui_motion hover, pressed, focus, enabled, motion, scroll;
    float graph[NUI_GRAPH_SAMPLES], glow_spread, slider_step;
    uint32_t entrance, entering, icon;
    uint64_t entrance_epoch;
    float entrance_progress;
    uint64_t burst_start, shimmer_start;
    uint32_t graph_count, glow_color, burst_duration, burst_seed, shimmer_duration;
} nui_node;

struct nui_context {
    nui_node nodes[NUI_SLOTS];
    uint32_t root, focus, hover, capture;
    nui_handle scope;
    nui_theme theme;
    float scale, width, height;
    nui_text_metrics measure;
    void *metrics_user;
    uint64_t revision, identity;
    nui_insets safe;
    uint32_t layout_dirty;
    nui_event events[NUI_EVENTS];
    uint32_t event_read, event_count;
    char preedit[NUI_TEXT_LIMIT + 1u];
    uint32_t preedit_bytes;
    uint32_t active_clock, drag_scroll, drag_started;
    float drag_y, drag_velocity;
    uint64_t now, caret_epoch, drag_epoch;
    float caret_alpha;
    nui_motion theme_motion;
    nui_tokens tokens;
    uint32_t custom_tokens, power_save;
};

uint32_t nui_slot(const nui_context *ui, nui_handle handle);
int nui_interactive(const nui_node *node);
int nui_container(nui_kind kind);
int nui_textual(nui_kind kind);
float nui_scrollbar(const nui_context *, const nui_node *);
uint32_t nui_scroll_target(const nui_context *, uint32_t, float, float);
void nui_scroll_impulse(nui_context *, uint32_t, float);
nui_status nui_check_value(const nui_context *, nui_handle, float);
nui_status nui_change_value(nui_context *, uint32_t, float);
void nui_invalidate(nui_context *ui, uint32_t layout);
nui_rect nui_intersect(nui_rect first, nui_rect second);
nui_style nui_resolve_style(const nui_context *ui, uint32_t index, uint32_t states);
void nui_update_layout(nui_context *ui);
void nui_event_push(nui_context *ui, nui_event_kind kind, uint32_t source);
void nui_focus(nui_context *ui, uint32_t index);
float nui_offset(const nui_node *);
uint32_t nui_scope_slot(const nui_context *);

#endif
