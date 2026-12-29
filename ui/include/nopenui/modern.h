#ifndef NOPENUI_MODERN_H
#define NOPENUI_MODERN_H
#include "nopenui/ui.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NUI_MODERN_VERSION 1u
#define NUI_PLACEHOLDER_LIMIT 96u

enum {
    NUI_TONE_AUTO, NUI_TONE_CANVAS, NUI_TONE_SURFACE, NUI_TONE_ELEVATED,
    NUI_TONE_CARD, NUI_TONE_ACCENT, NUI_TONE_DANGER, NUI_TONE_SUCCESS, NUI_TONE_MUTED
};
enum { NUI_PRIMARY, NUI_SECONDARY, NUI_GHOST, NUI_DANGER };
enum { NUI_BODY, NUI_DISPLAY, NUI_HEADING, NUI_LABEL };
enum { NUI_ALIGN_STRETCH, NUI_ALIGN_START, NUI_ALIGN_CENTER, NUI_ALIGN_END };
enum {
    NUI_GRADIENT = 1, NUI_HIGHLIGHT = 2, NUI_ROUND_CLIP = 4, NUI_DISABLED = 8,
    NUI_ELLIPSIS = 16, NUI_TEXT_START = 32, NUI_HIDDEN = 64, NUI_TEXT_END = 128,
    NUI_TEXT_CENTER = 256, NUI_TEXT_BOLD = 512, NUI_ACCENT_GRADIENT = 1024,
    NUI_TEXT_FIT = 2048, /* Fit to the available single-line width before applying ellipsis. */
    NUI_MASK_TEXT = 4096, NUI_CHECK_MARK = 8192
};

typedef struct {
    uint32_t version, tone, variant, typography, elevation, flags, align;
    float corner[4]; /* top-left, top-right, bottom-right, bottom-left */
    float shrink;    /* additive flex weight. 0 preserves the main-axis size */
} nui_appearance;

typedef struct {
    uint32_t canvas, surface, elevated, card, accent, danger, success, text, muted, line, on_accent;
} nui_tokens;

typedef struct {
    nui_rect bounds;
    float corner[4];
} nui_rounded_clip;

typedef struct {
    nui_paint_item_v2 base;
    nui_handle handle;
    nui_appearance appearance;
    nui_style explicit_style;
    nui_rounded_clip rounded[2];
    nui_rect parent_clip;
    const char *placeholder;
    uint32_t placeholder_bytes, rounded_count, child_count, selected;
    float hover, pressed, focus, enabled, value, scroll, scroll_limit, scrollbar, caret;
} nui_paint_item_v3;
typedef void (*nui_paint_visitor_v3)(void *, const nui_paint_item_v3 *);

NUI_API nui_status nui_get_kind(const nui_context *, nui_handle, nui_kind *);
NUI_API nui_status nui_set_appearance(nui_context *, nui_handle, const nui_appearance *);
NUI_API nui_status nui_set_visible(nui_context *, nui_handle, uint32_t visible);
NUI_API nui_status nui_set_placeholder(nui_context *, nui_handle, const char *, uint32_t bytes);
/* Switch {0,1}, slider/progress [0,1], tabs 0-based integral child index.
 * Setters do not publish input events. User changes publish NUI_VALUE_CHANGED. */
NUI_API nui_status nui_set_value(nui_context *, nui_handle, float);
NUI_API nui_status nui_get_animated_value(const nui_context *, nui_handle, float *);
NUI_API nui_status nui_get_value(const nui_context *, nui_handle, float *);
NUI_API nui_status nui_scroll(nui_context *, float pixel_x, float pixel_y, float delta_dip);
NUI_API nui_status nui_visit_v3(nui_context *, nui_paint_visitor_v3, void *);

/* Pump using a caller-owned monotonic millisecond clock. Zero means wait for
 * input; a nonzero result requests a frame on the next display interval. */
NUI_API uint32_t nui_animate(nui_context *, uint64_t monotonic_ms);

enum { NUI_ENTER_FADE = 1, NUI_ENTER_SLIDE, NUI_ENTER_SPRING };
/* Starts on the next clock sample. Transitions affect visual opacity and
 * translation yet leave the allocated layout in place. */
NUI_API nui_status nui_enter(nui_context *, nui_handle, uint32_t effect);
NUI_API float nui_opacity(const nui_context *, nui_handle);
NUI_API nui_status nui_focus_control(nui_context *, nui_handle);
NUI_API nui_status nui_input_scope(nui_context *, nui_handle);
NUI_API nui_status nui_slider_step(nui_context *, nui_handle, float normalized_step);
NUI_API nui_status nui_scroll_to(nui_context *, nui_handle, float position_dip);
/* Place a direct child of a Panel in parent-local DIP. NULL resets the override. */
NUI_API nui_status nui_place(nui_context *, nui_handle, const nui_rect *);
NUI_API nui_status nui_set_tokens(nui_context *, const nui_tokens *);
NUI_API void nui_get_tokens(const nui_context *, nui_tokens *);

/* Track sizes are DIP for PX, weights for FR, and content-sized for AUTO.
 * A NULL axis preserves the original equal surplus distribution. */
enum { NUI_TRACK_AUTO, NUI_TRACK_PX, NUI_TRACK_FR };
typedef struct { uint32_t unit; float size; } nui_track;
typedef struct { float left, top, right, bottom; } nui_insets;
NUI_API nui_status nui_grid_tracks(nui_context *, nui_handle, const nui_track *rows,
                                   const nui_track *columns);
NUI_API nui_status nui_grid_span(nui_context *, nui_handle, uint32_t rows, uint32_t columns);
NUI_API nui_status nui_layer(nui_context *, nui_handle, int32_t z_index, uint32_t sticky);
NUI_API nui_status nui_safe_area(nui_context *, const nui_insets *);

#define NUI_GRAPH_SAMPLES 32u
typedef struct {
    float graph[NUI_GRAPH_SAMPLES], spread, shimmer;
    uint64_t burst_start, now;
    uint32_t glow, graph_count, burst_duration, burst_seed, power_save;
} nui_visual;

/* Read-only snapshot, including from a paint visitor. Shimmer is -1 when idle. */
NUI_API nui_status nui_visual_read(const nui_context *, nui_handle, nui_visual *);
NUI_API nui_status nui_glow(nui_context *, nui_handle, uint32_t color, float spread);
NUI_API nui_status nui_graph_push(nui_context *, nui_handle, float value);
NUI_API nui_status nui_burst(nui_context *, nui_handle, uint32_t milliseconds, uint32_t seed);
NUI_API nui_status nui_shimmer(nui_context *, nui_handle, uint32_t milliseconds);
NUI_API void nui_power_save(nui_context *, uint32_t enabled);

#ifdef __cplusplus
}
#endif
#endif
