#include "nopenui/script.h"
#include "utf8.h"
#include "internal.h"

#include <math.h>

#include "napp_native.h"
#include "nopen_embed.h"
#include "nopen_native_context.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct nui_script {
    nui_context *ui;
    nui_script_binding binding;
    nopen_runtime_t *runtime;
    uint64_t state_bits, pending_state_bits;
    nui_theme pending_theme;
    nui_handle read_value, write_value;
    float pending_value;
    uint32_t value_dirty;
    nui_handle visual, grid_child;
    uint32_t effect_dirty, glow, burst_ms, rows, columns;
    float glow_spread, sample;
    uint32_t text_dirty, theme_dirty, pending_bytes;
    char pending_text[NUI_TEXT_LIMIT + 1u];
    char error[512];
};

static np_status emit_int(np_context *ctx, const np_api_v1 *api, uint64_t bits)
{
    np_token value;
    np_status status = api->scalar(ctx, NP_TAG_INT, bits, &value);
    return status == NP_OK ? api->emit(ctx, value) : status;
}

static np_status read_int(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call, uint64_t *bits)
{
    uint32_t tag;
    np_status status = api->inspect(ctx, call->explicit_args[0], &tag, bits);
    if (status != NP_OK)
        return status;
    return tag == NP_TAG_INT ? NP_OK : NP_E_TYPE;
}

static np_status NP_CALL read_event(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_script *script = nopen_native_host_data(ctx);
    return script ? emit_int(ctx, api, script->binding.event) : NP_E_CONTEXT;
}

static np_status NP_CALL read_state(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !(script->binding.permissions & NUI_SCRIPT_STATE))
        return NP_E_PERMISSION;
    return emit_int(ctx, api, script->pending_state_bits);
}

static np_status NP_CALL write_state(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !(script->binding.permissions & NUI_SCRIPT_STATE))
        return NP_E_PERMISSION;
    return read_int(ctx, api, call, &script->pending_state_bits);
}

static np_status NP_CALL read_theme(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !(script->binding.permissions & NUI_SCRIPT_THEME))
        return NP_E_PERMISSION;
    return emit_int(ctx, api, script->pending_theme);
}

static np_status NP_CALL write_theme(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !(script->binding.permissions & NUI_SCRIPT_THEME))
        return NP_E_PERMISSION;
    uint64_t bits;
    np_status status = read_int(ctx, api, call, &bits);
    if (status != NP_OK)
        return status;
    if (bits > NUI_LIGHT)
        return NP_E_RANGE;
    script->pending_theme = (nui_theme)bits;
    script->theme_dirty = 1;
    return NP_OK;
}

static np_status NP_CALL read_text(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !script->binding.read_text)
        return NP_E_PERMISSION;
    char text[NUI_TEXT_LIMIT + 1u];
    uint32_t bytes;
    if (script->text_dirty && script->binding.read_text == script->binding.write_text) {
        bytes = script->pending_bytes;
        memcpy(text, script->pending_text, bytes);
    } else if (nui_get_text(script->ui, script->binding.read_text, text, sizeof(text), &bytes) != NUI_OK) {
        return NP_E_NULL;
    }
    np_token value;
    np_status status = api->make_text(ctx, (const uint8_t *)text, bytes, &value);
    return status == NP_OK ? api->emit(ctx, value) : status;
}

static np_status NP_CALL write_text(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !script->binding.write_text)
        return NP_E_PERMISSION;
    const uint8_t *text;
    uint64_t bytes;
    np_status status = api->text(ctx, call->explicit_args[0], &text, &bytes);
    if (status != NP_OK)
        return status;
    if (bytes > NUI_TEXT_LIMIT)
        return NP_E_RESOURCE;
    if (!nui_utf8_line((const char *)text, (uint32_t)bytes))
        return NP_E_RANGE;
    if (bytes)
        memcpy(script->pending_text, text, (size_t)bytes);
    script->pending_bytes = (uint32_t)bytes;
    script->text_dirty = 1;
    return NP_OK;
}

static np_status NP_CALL read_kind(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_script *script = nopen_native_host_data(ctx);
    nui_kind kind;
    if (!script || nui_get_kind(script->ui, script->binding.source, &kind) != NUI_OK)
        return NP_E_CONTEXT;
    return emit_int(ctx, api, kind);
}

static np_status NP_CALL read_value(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !script->read_value)
        return NP_E_PERMISSION;
    float value = script->pending_value;
    if (!(script->value_dirty && script->read_value == script->write_value) &&
        nui_get_value(script->ui, script->read_value, &value) != NUI_OK)
        return NP_E_NULL;
    return emit_int(ctx, api, (uint64_t)lroundf(value * 1000));
}

static np_status NP_CALL write_value(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !script->write_value)
        return NP_E_PERMISSION;
    uint64_t scaled;
    np_status status = read_int(ctx, api, call, &scaled);
    if (status != NP_OK)
        return status;
    if (scaled > (uint64_t)NUI_SLOTS * 1000)
        return NP_E_RANGE;
    float value = (float)scaled / 1000;
    if (nui_check_value(script->ui, script->write_value, value) != NUI_OK)
        return NP_E_RANGE;
    script->pending_value = value;
    script->value_dirty = 1;
    return NP_OK;
}

enum { SCRIPT_GRAPH = 1, SCRIPT_GLOW = 2, SCRIPT_GRID = 4, SCRIPT_BURST = 8 };

static np_status two_ints(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call,
                          uint64_t values[2])
{
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t tag;
        np_status status = api->inspect(ctx, call->explicit_args[i], &tag, &values[i]);
        if (status != NP_OK)
            return status;
        if (tag != NP_TAG_INT)
            return NP_E_TYPE;
    }
    return NP_OK;
}

static np_status NP_CALL append_sample(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !nui_slot(script->ui, script->visual))
        return NP_E_PERMISSION;
    uint64_t value;
    np_status status = read_int(ctx, api, call, &value);
    if (status != NP_OK)
        return status;
    if (value > 1000)
        return NP_E_RANGE;
    script->sample = (float)value / 1000;
    script->effect_dirty |= SCRIPT_GRAPH;
    return NP_OK;
}

static np_status NP_CALL set_glow(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !nui_slot(script->ui, script->visual))
        return NP_E_PERMISSION;
    uint64_t values[2];
    np_status status = two_ints(ctx, api, call, values);
    if (status != NP_OK)
        return status;
    if (values[0] > UINT32_MAX || values[1] > 32)
        return NP_E_RANGE;
    script->glow = (uint32_t)values[0];
    script->glow_spread = (float)values[1];
    script->effect_dirty |= SCRIPT_GLOW;
    return NP_OK;
}

static np_status NP_CALL start_burst(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    if (!script || !nui_slot(script->ui, script->visual))
        return NP_E_PERMISSION;
    uint64_t value;
    np_status status = read_int(ctx, api, call, &value);
    if (status != NP_OK)
        return status;
    if (value < 250 || value > 450)
        return NP_E_RANGE;
    script->burst_ms = (uint32_t)value;
    script->effect_dirty |= SCRIPT_BURST;
    return NP_OK;
}

static np_status NP_CALL set_grid(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_script *script = nopen_native_host_data(ctx);
    uint32_t slot = script ? nui_slot(script->ui, script->grid_child) : 0;
    if (!slot)
        return NP_E_PERMISSION;
    nui_node *child = &script->ui->nodes[slot], *parent = &script->ui->nodes[child->parent];
    if (parent->kind != NUI_GRID)
        return NP_E_PERMISSION;
    uint64_t values[2];
    np_status status = two_ints(ctx, api, call, values);
    if (status != NP_OK)
        return status;
    if (!values[0] || !values[1] || values[0] > parent->layout.rows - child->layout.row ||
        values[1] > parent->layout.columns - child->layout.column)
        return NP_E_RANGE;
    script->rows = (uint32_t)values[0];
    script->columns = (uint32_t)values[1];
    script->effect_dirty |= SCRIPT_GRID;
    return NP_OK;
}

#include "ui_manifest.h"

static const np_module_v1 module = {
    sizeof(np_module_v1), 1, 1, sizeof(exports) / sizeof(exports[0]),
    manifest, sizeof(manifest), exports
};

static nui_status valid_text_handle(nui_context *ui, nui_handle handle)
{
    uint32_t bytes;
    if (!handle)
        return NUI_OK;
    nui_status status = nui_get_text(ui, handle, NULL, 0, &bytes);
    return status == NUI_SMALL_BUFFER ? NUI_OK : status;
}

static nui_status open_script(nui_context *ui, const nui_script_binding *binding,
                              const char *app_path, const char *library_path,
                              nui_script **out, char *diagnostic, uint32_t capacity)
{
    if (!ui || !binding || !app_path || !out || (capacity && !diagnostic) ||
        binding->event < NUI_CLICK || binding->event > NUI_VALUE_CHANGED ||
        (binding->permissions & ~(NUI_SCRIPT_THEME | NUI_SCRIPT_STATE)))
        return NUI_INVALID;
    nui_rect bounds;
    nui_status status = nui_bounds(ui, binding->source, &bounds);
    if (status == NUI_OK)
        status = valid_text_handle(ui, binding->read_text);
    if (status == NUI_OK)
        status = valid_text_handle(ui, binding->write_text);
    if (status != NUI_OK)
        return status;
    nui_script *script = calloc(1, sizeof(*script));
    if (!script)
        return NUI_NOMEM;
    script->ui = ui;
    script->binding = *binding;
    script->runtime = nopen_embed_create(NULL);
    if (!script->runtime) {
        nui_script_close(script);
        return NUI_NOMEM;
    }
    nopen_embed_set_limits(script->runtime, 10000, 2u * 1024 * 1024, 64);
    if (!nopen_embed_register_native(script->runtime, "nopen.ui", &module, script) ||
        (library_path && !nopen_embed_add_lib_file(script->runtime, library_path)) ||
        !nopen_embed_load_app_file(script->runtime, app_path)) {
        if (capacity)
            snprintf(diagnostic, capacity, "%s", nopen_embed_last_error(script->runtime));
        nui_script_close(script);
        return NUI_RUNTIME_ERROR;
    }
    *out = script;
    return NUI_OK;
}

nui_status nui_script_open(nui_context *ui, const nui_script_binding *binding, const char *app_path,
                           nui_script **out, char *diagnostic, uint32_t capacity)
{
    return open_script(ui, binding, app_path, NULL, out, diagnostic, capacity);
}

nui_status nui_script_open_library(nui_context *ui, const nui_script_binding *binding,
                                   const char *app_path, const char *library_path,
                                   nui_script **out, char *diagnostic, uint32_t capacity)
{
    if (!library_path || !*library_path)
        return NUI_INVALID;
    return open_script(ui, binding, app_path, library_path, out, diagnostic, capacity);
}

nui_status nui_script_open_v2(nui_context *ui, const nui_script_binding_v2 *binding, const char *path,
                             nui_script **out, char *diagnostic, uint32_t capacity)
{
    if (!binding || binding->version != NUI_SCRIPT_BINDING_V2 || !out)
        return NUI_INVALID;
    float value;
    nui_status status = binding->read_value ? nui_get_value(ui, binding->read_value, &value) : NUI_OK;
    if (status == NUI_OK && binding->write_value)
        status = nui_get_value(ui, binding->write_value, &value);
    if (status != NUI_OK)
        return status;
    nui_script *script;
    status = nui_script_open(ui, &binding->base, path, &script, diagnostic, capacity);
    if (status == NUI_OK) {
        script->read_value = binding->read_value;
        script->write_value = binding->write_value;
        *out = script;
    }
    return status;
}

nui_status nui_script_open_v3(nui_context *ui, const nui_script_binding_v3 *binding, const char *path,
                             nui_script **out, char *diagnostic, uint32_t capacity)
{
    if (!binding || binding->base.version != NUI_SCRIPT_BINDING_V3 || !out)
        return NUI_INVALID;
    if ((binding->visual && !nui_slot(ui, binding->visual)) ||
        (binding->grid_child && !nui_slot(ui, binding->grid_child)))
        return NUI_INVALID_HANDLE;
    nui_script_binding_v2 base = binding->base;
    base.version = NUI_SCRIPT_BINDING_V2;
    nui_script *script;
    nui_status status = nui_script_open_v2(ui, &base, path, &script, diagnostic, capacity);
    if (status == NUI_OK) {
        script->visual = binding->visual;
        script->grid_child = binding->grid_child;
        *out = script;
    }
    return status;
}

void nui_script_close(nui_script *script)
{
    if (script) {
        nopen_embed_destroy(script->runtime);
        free(script);
    }
}

nui_status nui_script_dispatch(nui_script *script, const nui_event *event)
{
    if (!script || !event)
        return NUI_INVALID;
    if (event->kind != script->binding.event || event->source != script->binding.source)
        return NUI_EMPTY;
    nui_rect bounds;
    nui_status status = nui_bounds(script->ui, event->source, &bounds);
    if (status != NUI_OK)
        return status;
    script->text_dirty = script->theme_dirty = script->value_dirty = script->effect_dirty = 0;
    script->pending_state_bits = script->state_bits;
    script->pending_theme = nui_get_theme(script->ui);
    script->error[0] = 0;
    if (!nopen_embed_run(script->runtime, NULL)) {
        snprintf(script->error, sizeof(script->error), "%s", nopen_embed_last_error(script->runtime));
        return NUI_RUNTIME_ERROR;
    }
    if (script->text_dirty) {
        status = nui_set_text(script->ui, script->binding.write_text, script->pending_text, script->pending_bytes);
        if (status != NUI_OK) {
            snprintf(script->error, sizeof(script->error), "NopenUI write failed (%u)", status);
            return status;
        }
    }
    if (script->value_dirty)
        nui_set_value(script->ui, script->write_value, script->pending_value);
    if (script->theme_dirty)
        nui_set_theme(script->ui, script->pending_theme);
    if (script->effect_dirty & SCRIPT_GRID)
        nui_grid_span(script->ui, script->grid_child, script->rows, script->columns);
    if (script->effect_dirty & SCRIPT_GLOW)
        nui_glow(script->ui, script->visual, script->glow, script->glow_spread);
    if (script->effect_dirty & SCRIPT_GRAPH)
        nui_graph_push(script->ui, script->visual, script->sample);
    if (script->effect_dirty & SCRIPT_BURST)
        nui_burst(script->ui, script->visual, script->burst_ms, (uint32_t)script->ui->now);
    script->state_bits = script->pending_state_bits;
    return NUI_OK;
}

const char *nui_script_error(const nui_script *script) { return script ? script->error : ""; }
