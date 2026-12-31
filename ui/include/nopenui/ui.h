#ifndef NOPENUI_UI_H
#define NOPENUI_UI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(NUI_SHARED)
#  if defined(NUI_BUILD)
#    define NUI_API __declspec(dllexport)
#  else
#    define NUI_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__)
#  define NUI_API __attribute__((visibility("default")))
#else
#  define NUI_API
#endif

#define NUI_ABI_VERSION 1u
#define NUI_TEXT_LIMIT 4096u

typedef struct nui_context nui_context;
typedef uint64_t nui_handle;
typedef uint32_t nui_status;
enum {
    NUI_OK, NUI_INVALID, NUI_INVALID_HANDLE, NUI_LIMIT, NUI_NOMEM,
    NUI_EMPTY, NUI_SMALL_BUFFER, NUI_RUNTIME_ERROR
};

typedef uint32_t nui_kind;
enum { NUI_PANEL = 1, NUI_STACK, NUI_GRID, NUI_TEXT, NUI_BUTTON, NUI_TEXTBOX, NUI_SWITCH, NUI_SLIDER, NUI_PROGRESS, NUI_TABS,
       NUI_SCROLLVIEW, NUI_CARD, NUI_BADGE, NUI_FLEX, NUI_SPLIT };
typedef uint32_t nui_theme;
enum { NUI_DARK, NUI_LIGHT };
enum { NUI_VERTICAL, NUI_HORIZONTAL };

typedef struct { float width, height; } nui_size;
typedef struct { float x, y, width, height; } nui_rect;

/* DIP units, except for grid indices and the dimensionless stack weight.
 * Size 0 selects automatic sizing. Padding belongs to the container. */
typedef struct {
    float width, height, padding, gap, grow;
    uint32_t direction, rows, columns, row, column;
} nui_layout_options;

/* Colors are straight-alpha sRGB 0xRRGGBBAA. Only masked fields override the theme. */
typedef struct {
    uint32_t mask, background, foreground, border;
    float border_width, radius, font_size;
} nui_style;
enum {
    NUI_STYLE_BACKGROUND = 1, NUI_STYLE_FOREGROUND = 2, NUI_STYLE_BORDER = 4,
    NUI_STYLE_BORDER_WIDTH = 8, NUI_STYLE_RADIUS = 16, NUI_STYLE_FONT_SIZE = 32
};

typedef uint32_t nui_action;
enum {
    NUI_POINTER_MOVE = 1, NUI_POINTER_DOWN, NUI_POINTER_UP, NUI_WINDOW_BLUR,
    NUI_KEY_DOWN, NUI_TEXT_COMMIT, NUI_TEXT_PREEDIT
};
enum {
    NUI_KEY_TAB = 1, NUI_KEY_ENTER, NUI_KEY_SPACE, NUI_KEY_BACKSPACE,
    NUI_KEY_DELETE, NUI_KEY_LEFT, NUI_KEY_RIGHT, NUI_KEY_HOME, NUI_KEY_END, NUI_KEY_SELECT_ALL, NUI_KEY_ESCAPE
};
enum { NUI_MOD_SHIFT = 1, NUI_MOD_REPEAT = 2 };
typedef struct {
    nui_action action;
    float x, y;
    uint32_t key, modifiers;
    const char *text;
    uint32_t text_bytes;
} nui_input;

typedef uint32_t nui_event_kind;
enum { NUI_CLICK = 1, NUI_CHANGED, NUI_FOCUS_IN, NUI_FOCUS_OUT, NUI_VALUE_CHANGED, NUI_SUBMIT };
typedef struct { nui_event_kind kind; nui_handle source; } nui_event;

/* Callback arguments are borrowed for the callback only. Callbacks cannot reenter
 * the context. The metrics callback returns the width of one UTF-8 line in DIP. */
typedef float (*nui_text_metrics)(void *, const char *, uint32_t, float);
typedef struct {
    nui_rect bounds, clip;
    nui_style style;
    nui_kind kind;
    const char *text, *preedit;
    uint32_t text_bytes, preedit_bytes, caret_byte, focused;
} nui_paint_item;
typedef void (*nui_paint_visitor)(void *, const nui_paint_item *);
typedef struct {
    nui_paint_item item;
    uint32_t selection_start, selection_end;
} nui_paint_item_v2;
typedef void (*nui_paint_visitor_v2)(void *, const nui_paint_item_v2 *);

typedef uint32_t nui_view_policy;
enum { NUI_VIEW_AUTO, NUI_VIEW_PC, NUI_VIEW_TABLET, NUI_VIEW_PHONE };
#define NUI_ACCESS_LABEL_LIMIT 96u

/* A context and its controls belong to one UI thread. Handle 0 is invalid and
 * reserved for no control. Status-returning calls leave out parameters alone on
 * error, except SMALL_BUFFER reports the required size. */
NUI_API uint32_t nui_abi_version(void);
NUI_API nui_status nui_create(uint32_t requested_abi, nui_context **out);
NUI_API void nui_destroy(nui_context *ui);
NUI_API nui_status nui_node_create(nui_context *ui, nui_kind kind, nui_handle *out);
NUI_API nui_status nui_node_destroy(nui_context *ui, nui_handle node);
NUI_API nui_status nui_set_root(nui_context *ui, nui_handle node);
NUI_API nui_status nui_append(nui_context *ui, nui_handle parent, nui_handle child);
NUI_API nui_status nui_set_layout(nui_context *ui, nui_handle node, const nui_layout_options *options);
NUI_API nui_status nui_set_style(nui_context *ui, nui_handle node, const nui_style *style);
NUI_API nui_status nui_set_text(nui_context *ui, nui_handle node, const char *utf8, uint32_t bytes);
/* Copy UTF-8 with a trailing NUL. bytes receives the text length excluding NUL. */
NUI_API nui_status nui_get_text(nui_context *ui, nui_handle node, char *buffer,
                                uint32_t capacity, uint32_t *bytes);
NUI_API nui_status nui_set_theme(nui_context *ui, nui_theme theme);
NUI_API nui_theme nui_get_theme(const nui_context *ui);
NUI_API void nui_set_text_metrics(nui_context *ui, nui_text_metrics measure, void *user);
NUI_API nui_status nui_resize(nui_context *ui, uint32_t pixel_width, uint32_t pixel_height, float scale);
NUI_API nui_status nui_bounds(nui_context *ui, nui_handle node, nui_rect *out);
NUI_API nui_handle nui_focused(const nui_context *ui);
/* Pointer coordinates are physical pixels. Resize before dispatching input. */
NUI_API nui_status nui_dispatch(nui_context *ui, const nui_input *input);
NUI_API nui_status nui_poll(nui_context *ui, nui_event *out);
/* Revisions cover layout and painting. Consumers remember the last rendered
 * revision independently, and repaint on surface exposure/recreation. */
NUI_API uint64_t nui_revision(const nui_context *ui);
NUI_API nui_status nui_visit(nui_context *ui, nui_paint_visitor visit, void *user);

/* Additive ABI 1 entry points. Automatic policy uses the logical width in DIP. */
NUI_API nui_view_policy nui_viewport(nui_view_policy preferred, float logical_width);
NUI_API nui_status nui_set_access_label(nui_context *, nui_handle, const char *utf8, uint32_t bytes);
NUI_API nui_status nui_get_access_label(const nui_context *, nui_handle, char *buffer, uint32_t capacity,
                                         uint32_t *bytes);
NUI_API nui_status nui_get_selection(const nui_context *, nui_handle, uint32_t *start_byte, uint32_t *end_byte);
NUI_API nui_status nui_visit_v2(nui_context *, nui_paint_visitor_v2, void *);

#ifdef __cplusplus
}
#endif
#endif
