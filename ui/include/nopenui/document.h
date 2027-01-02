#ifndef NOPENUI_DOCUMENT_H
#define NOPENUI_DOCUMENT_H
#include "nopenui/ui.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nui_document nui_document;
typedef struct { const uint8_t *bytes; size_t length; } nui_document_package;
struct nopen_runtime;
typedef bool (*nui_document_host)(struct nopen_runtime *runtime, void *context);

/* A document owns its UI context and VM. Use the borrowed context for painting
 * and metrics. Route size and input changes through the document. */
nui_status nui_document_open(const char *app_path, const char *library_path, nui_document **out,
                             char *diagnostic, uint32_t capacity);
/* The input buffers are borrowed until this call returns. */
nui_status nui_document_open_memory(nui_document_package app, const nui_document_package *libraries,
                                    size_t count, nui_document **out, char *diagnostic, uint32_t capacity);
/* Register optional platform providers before loading the libraries and entry. */
nui_status nui_document_open_hosted(nui_document_package app, const nui_document_package *libraries,
                                   size_t count, nui_document_host configure, void *context,
                                   nui_document **out, char *diagnostic, uint32_t capacity);
void nui_document_close(nui_document *);
nui_context *nui_document_ui(nui_document *);
nui_status nui_document_resize(nui_document *, uint32_t width, uint32_t height, float scale);
nui_status nui_document_input(nui_document *, const nui_input *);
/* Pump transitions and toast expiry with the same monotonic clock as NopenUI. */
uint32_t nui_document_animate(nui_document *, uint64_t monotonic_ms);
/* UINT32_MAX means no delayed wake. A static toast only needs its expiry wake. */
uint32_t nui_document_wake_ms(const nui_document *);
const char *nui_document_error(const nui_document *);

/* Development telemetry excludes field text and arbitrary runtime messages.
 * code is a static string. A zero source line indicates an absent source map. */
typedef struct {
    char module[97];
    const char *code;
    uint64_t steps, step_limit, elapsed_ns, peak_heap_bytes;
    uint32_t event, component, source_line, visible_nodes, total_nodes, peak_frames;
    int runtime_status;
} nui_document_diagnostic;
enum {
    NUI_DOCUMENT_OPEN, NUI_DOCUMENT_CLICK, NUI_DOCUMENT_CHANGE, NUI_DOCUMENT_SUBMIT
};
bool nui_document_last_diagnostic(const nui_document *, nui_document_diagnostic *out);
/* Per-document development/test override. Zero restores the standard limit. */
nui_status nui_document_step_limit(nui_document *, uint64_t limit);

/* Clipboard reads are performed only in response to a Paste action. */
typedef size_t (*nui_document_clipboard)(void *context, char *bytes, size_t capacity);
void nui_document_set_clipboard(nui_document *, nui_document_clipboard, void *context);
/* Keep secret fields masked in hosts that allow screen capture. One-way per document. */
nui_status nui_document_keep_passwords_masked(nui_document *);
enum { NUI_IME_DONE, NUI_IME_SEARCH, NUI_IME_SEND };

/* A rendered control's accessible name and state. No field values are exported. */
typedef struct {
    uint32_t id, kind, ime;
    bool selected, focused, password;
    nui_rect bounds;
    char name[NUI_ACCESS_LABEL_LIMIT + 1];
} nui_document_control;
size_t nui_document_controls(nui_document *, nui_document_control *out, size_t capacity);
nui_status nui_document_activate(nui_document *, uint32_t id);
uint32_t nui_document_focused_field(const nui_document *, bool *password, uint32_t *ime);
nui_status nui_document_edit(nui_document *, uint32_t field, const char *, uint32_t bytes,
                             uint32_t anchor, uint32_t caret);
nui_status nui_document_field_text(const nui_document *, uint32_t field, char *, uint32_t capacity,
                                   uint32_t *bytes, uint32_t *anchor, uint32_t *caret);

#ifdef __cplusplus
}
#endif
#endif
