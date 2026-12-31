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

#ifdef __cplusplus
}
#endif
#endif
