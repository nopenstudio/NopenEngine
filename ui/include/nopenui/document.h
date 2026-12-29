#ifndef NOPENUI_DOCUMENT_H
#define NOPENUI_DOCUMENT_H
#include "nopenui/ui.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nui_document nui_document;

/* A document owns its UI context and VM. Use the borrowed context for painting
 * and metrics. Route size and input changes through the document. */
nui_status nui_document_open(const char *app_path, const char *library_path, nui_document **out,
                             char *diagnostic, uint32_t capacity);
void nui_document_close(nui_document *);
nui_context *nui_document_ui(nui_document *);
nui_status nui_document_resize(nui_document *, uint32_t width, uint32_t height, float scale);
nui_status nui_document_input(nui_document *, const nui_input *);
const char *nui_document_error(const nui_document *);

#ifdef __cplusplus
}
#endif
#endif
