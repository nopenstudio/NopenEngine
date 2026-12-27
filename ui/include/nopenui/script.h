#ifndef NOPENUI_SCRIPT_H
#define NOPENUI_SCRIPT_H

#include "nopenui/ui.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nui_script nui_script;
enum { NUI_SCRIPT_THEME = 1, NUI_SCRIPT_STATE = 2 };
typedef struct {
    nui_event_kind event;
    nui_handle source;
    nui_handle read_text, write_text; /* 0 leaves the corresponding verb disabled. */
    uint32_t permissions;
} nui_script_binding;

#define NUI_SCRIPT_BINDING_V2 2u
typedef struct {
    uint32_t version;
    nui_script_binding base;
    nui_handle read_value, write_value;
} nui_script_binding_v2;

/* The modern verbs expose the source kind and numerical properties of
 * explicitly granted controls in thousandths. */
nui_status nui_script_open_v2(nui_context *, const nui_script_binding_v2 *, const char *app_path,
                             nui_script **out, char *diagnostic, uint32_t capacity);

/* Bind a verified ABI 1.1 package to one event on one control. The UI
 * context outlives the binding. File paths are supplied by the trusted host. */
nui_status nui_script_open(nui_context *ui, const nui_script_binding *binding, const char *app_path,
                           nui_script **out, char *diagnostic, uint32_t capacity);
void nui_script_close(nui_script *script);
/* NUI_EMPTY means the event did not match. VM effects commit only on success. */
nui_status nui_script_dispatch(nui_script *script, const nui_event *event);
const char *nui_script_error(const nui_script *script);

#ifdef __cplusplus
}
#endif
#endif
