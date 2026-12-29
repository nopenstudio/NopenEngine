#include "nopenui/document.h"
#include "nopenui/crimson.h"
#include "internal.h"
#include "utf8.h"
#include "napp_native.h"
#include "nopen_native_context.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { NODE_LIMIT = 64, ROW_LIMIT = 64, ROW_BYTES = 256, LABEL_BYTES = 96, DIM_LIMIT = 8192, IMAGE_SIDE = NUI_TRACKS };
enum { WINDOW = 1, CARD, TABLE, BUTTON, LIST, BOX, TEXT, SWITCH, TABS, PROGRESS, IMAGE };

typedef struct {
    uint32_t parent, kind, anchor, width, height, effect, visible, events, value;
    char title[NUI_TEXT_LIMIT + 1], label[LABEL_BYTES + 1];
} description;

typedef struct {
    uint32_t width, height, color[IMAGE_SIDE * IMAGE_SIDE];
} bitmap;

typedef struct {
    description props;
    nui_handle control, rows;
    nui_handle row[ROW_LIMIT];
    uint32_t row_count;
} component;

typedef struct {
    uint32_t node;
    char text[ROW_BYTES + 1];
    nui_handle control;
} row_change;

struct nui_document {
    nui_context *ui;
    nopen_runtime_t *runtime;
    component nodes[NODE_LIMIT + 1];
    description next[NODE_LIMIT + 1];
    bitmap images[NODE_LIMIT + 1], next_images[NODE_LIMIT + 1];
    row_change additions[ROW_LIMIT];
    bool clear[NODE_LIMIT + 1];
    uint32_t event, count, next_count, addition_count;
    bool repaint;
    char error[512];
};

static np_status integer(np_context *ctx, const np_api_v1 *api, np_token value, uint32_t limit, uint32_t *out)
{
    uint32_t tag;
    uint64_t bits;
    np_status status = api->inspect(ctx, value, &tag, &bits);
    if (status != NP_OK) return status;
    if (tag != NP_TAG_INT) return NP_E_TYPE;
    if (bits > limit) return NP_E_RANGE;
    *out = (uint32_t)bits;
    return NP_OK;
}

static np_status copy_text(np_context *ctx, const np_api_v1 *api, np_token value, char *out, uint32_t limit)
{
    const uint8_t *text;
    uint64_t bytes;
    np_status status = api->text(ctx, value, &text, &bytes);
    if (status != NP_OK) return status;
    if (bytes > limit || (bytes && memchr(text, 0, bytes)) || !nui_utf8_line((const char *)text, (uint32_t)bytes))
        return NP_E_RANGE;
    if (bytes) memcpy(out, text, (size_t)bytes);
    out[bytes] = 0;
    return NP_OK;
}

static np_status add_row(nui_document *document, uint32_t id, const char *text)
{
    if (document->addition_count == ROW_LIMIT) return NP_E_RESOURCE;
    row_change *change = &document->additions[document->addition_count++];
    *change = (row_change){.node = id};
    strcpy(change->text, text);
    return NP_OK;
}

static np_status initial_rows(nui_document *document, np_context *ctx, const np_api_v1 *api,
                              uint32_t id, np_token value)
{
    uint32_t rows;
    np_status status = api->length(ctx, value, &rows);
    if (status != NP_OK) return status;
    if (rows > ROW_LIMIT) return NP_E_RESOURCE;
    for (uint32_t r = 1; r <= rows; r++) {
        np_token row;
        status = api->at(ctx, value, r, &row);
        if (status != NP_OK) return status;
        uint32_t tag;
        uint64_t bits;
        status = api->inspect(ctx, row, &tag, &bits);
        if (status != NP_OK) return status;
        char line[ROW_BYTES + 1] = "";
        if (tag == NP_TAG_LIST) {
            uint32_t cells;
            status = api->length(ctx, row, &cells);
            if (status != NP_OK) return status;
            if (cells > 16u) return NP_E_RESOURCE;
            for (uint32_t c = 1; c <= cells; c++) {
                np_token cell;
                char text[ROW_BYTES + 1];
                status = api->at(ctx, row, c, &cell);
                if (status != NP_OK) return status;
                status = api->inspect(ctx, cell, &tag, &bits);
                if (status != NP_OK) return status;
                if (tag == NP_TAG_INT)
                    snprintf(text, sizeof(text), "%lld", (long long)(int64_t)bits);
                else {
                    status = copy_text(ctx, api, cell, text, ROW_BYTES);
                    if (status != NP_OK) return status;
                }
                size_t used = strlen(line);
                int written = snprintf(line + used, sizeof(line) - used, "%s%s", c > 1 ? "  │  " : "", text);
                if (written < 0 || (size_t)written >= sizeof(line) - used) return NP_E_RESOURCE;
            }
        } else {
            status = copy_text(ctx, api, row, line, ROW_BYTES);
            if (status != NP_OK) return status;
        }
        status = add_row(document, id, line);
        if (status != NP_OK) return status;
    }
    return NP_OK;
}

static np_status read_bitmap(np_context *ctx, const np_api_v1 *api, np_token value, bitmap *image)
{
    *image = (bitmap){0};
    np_status status = api->length(ctx, value, &image->height);
    if (status != NP_OK) return status;
    if (image->height > IMAGE_SIDE) return NP_E_RESOURCE;
    for (uint32_t y = 0; y < image->height; y++) {
        np_token row;
        uint32_t width;
        status = api->at(ctx, value, y + 1, &row);
        if (status == NP_OK) status = api->length(ctx, row, &width);
        if (status != NP_OK) return status;
        if (y == 0) image->width = width;
        if (!width || width > IMAGE_SIDE || width != image->width) return NP_E_RANGE;
        for (uint32_t x = 0; x < width; x++) {
            np_token pixel;
            status = api->at(ctx, row, x + 1, &pixel);
            if (status == NP_OK) status = integer(ctx, api, pixel, UINT32_MAX, &image->color[y * width + x]);
            if (status != NP_OK) return status;
        }
    }
    return NP_OK;
}

static np_status keep_unmodified(np_context *ctx, const np_api_v1 *api, np_token flags,
                                 const description *current, description *next)
{
    uint32_t *values[] = {&next->anchor, &next->width, &next->height, &next->effect, &next->visible, &next->value};
    const uint32_t previous[] = {current->anchor, current->width, current->height, current->effect,
                                 current->visible, current->value};
    uint32_t count;
    np_status status = api->length(ctx, flags, &count);
    if (status != NP_OK) return status;
    if (count != sizeof(values) / sizeof(values[0]) + 1) return NP_E_TYPE;
    for (uint32_t i = 0; i < count; i++) {
        np_token flag;
        uint32_t updated;
        status = api->at(ctx, flags, i + 1, &flag);
        if (status == NP_OK) status = integer(ctx, api, flag, 1, &updated);
        if (status != NP_OK) return status;
        if (updated) continue;
        if (i + 1 == count) memcpy(next->title, current->title, sizeof(next->title));
        else *values[i] = previous[i];
    }
    return NP_OK;
}

static np_status NP_CALL record_node(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t length;
    np_token list = call->explicit_args[0], fields[14];
    np_status status = api->length(ctx, list, &length);
    if (status != NP_OK) return status;
    if (length != sizeof(fields) / sizeof(fields[0])) return NP_E_TYPE;
    for (uint32_t i = 0; i < length; i++) {
        status = api->at(ctx, list, i + 1, &fields[i]);
        if (status != NP_OK) return status;
    }
    description node = {0};
    uint32_t id;
    uint32_t *dest[] = {&id, &node.parent, &node.kind, &node.anchor, &node.width, &node.height,
                        &node.effect, &node.visible, &node.events, &node.value};
    const uint32_t limits[] = {NODE_LIMIT, NODE_LIMIT, IMAGE, 7, DIM_LIMIT, DIM_LIMIT, 4, 1, 3, 1000};
    for (uint32_t i = 0; i < sizeof(dest) / sizeof(dest[0]); i++) {
        status = integer(ctx, api, fields[i], limits[i], dest[i]);
        if (status != NP_OK) return status;
    }
    if (id != document->next_count + 1 || node.kind == 0 || node.parent >= id ||
        (id == 1 ? node.parent != 0 || node.kind != WINDOW : node.parent == 0 || node.kind == WINDOW))
        return NP_E_RANGE;
    if (node.parent) {
        uint32_t kind = document->next[node.parent].kind;
        if (kind != WINDOW && kind != CARD && !(kind == TABS && node.kind == BUTTON)) return NP_E_TYPE;
    }
    if (document->count && (id > document->count || document->nodes[id].props.kind != node.kind ||
        document->nodes[id].props.parent != node.parent)) return NP_E_CONTEXT;
    if (node.kind == SWITCH && node.value > 1) return NP_E_RANGE;
    status = copy_text(ctx, api, fields[10], node.title, node.kind == BOX ? NUI_PLACEHOLDER_LIMIT : NUI_TEXT_LIMIT);
    if (status == NP_OK) status = copy_text(ctx, api, fields[11], node.label, LABEL_BYTES);
    if (status != NP_OK) return status;
    if (document->count) {
        /* Each VM run rebuilds the declaration. Preserve properties the handler didn't change. */
        const description *current = &document->nodes[id].props;
        if (current->events != node.events || strcmp(current->label, node.label)) return NP_E_CONTEXT;
        status = keep_unmodified(ctx, api, fields[13], current, &node);
        if (status != NP_OK) return status;
    }
    if (!document->count && (node.kind == TABLE || node.kind == LIST)) {
        status = initial_rows(document, ctx, api, id, fields[12]);
        if (status != NP_OK) return status;
    }
    if (node.kind == IMAGE) {
        bitmap *image = &document->next_images[id];
        status = read_bitmap(ctx, api, fields[12], image);
        if (status != NP_OK) return status;
        if (document->count && (image->width != document->images[id].width || image->height != document->images[id].height))
            return NP_E_RANGE;
    }
    document->next[id] = node;
    document->next_count = id;
    return NP_OK;
}

static np_status NP_CALL event_id(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    (void)call;
    nui_document *document = nopen_native_host_data(ctx);
    np_token value;
    np_status status = api->scalar(ctx, NP_TAG_INT, document->event, &value);
    return status == NP_OK ? api->emit(ctx, value) : status;
}

static np_status named_node(nui_document *document, np_context *ctx, const np_api_v1 *api, np_token token, uint32_t *out)
{
    char label[LABEL_BYTES + 1];
    np_status status = copy_text(ctx, api, token, label, LABEL_BYTES);
    if (status != NP_OK) return status;
    uint32_t match = 0;
    for (uint32_t i = 1; i <= document->count; i++) {
        if (strcmp(label, document->nodes[i].props.label)) continue;
        if (match) return NP_E_RANGE;
        match = i;
    }
    if (!match) return NP_E_NULL;
    *out = match;
    return NP_OK;
}

static np_status read_box(nui_document *document, np_context *ctx, const np_api_v1 *api, uint32_t id)
{
    uint32_t bytes;
    char text[NUI_TEXT_LIMIT + 1] = "";
    if (!id || document->nodes[id].props.kind != BOX) return NP_E_TYPE;
    if (document->clear[id]) bytes = 0;
    else if (nui_get_text(document->ui, document->nodes[id].control, text, sizeof(text), &bytes) != NUI_OK)
        return NP_E_CONTEXT;
    np_token value;
    np_status status = api->make_text(ctx, (const uint8_t *)text, bytes, &value);
    return status == NP_OK ? api->emit(ctx, value) : status;
}

static np_status NP_CALL input_text(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = integer(ctx, api, call->explicit_args[0], document->count, &id);
    return status == NP_OK ? read_box(document, ctx, api, id) : status;
}

static np_status NP_CALL input_named(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = named_node(document, ctx, api, call->explicit_args[0], &id);
    return status == NP_OK ? read_box(document, ctx, api, id) : status;
}

static np_status append_text(nui_document *document, np_context *ctx, const np_api_v1 *api, uint32_t id, np_token row)
{
    if (!id || !document->nodes[id].rows) return NP_E_TYPE;
    char text[ROW_BYTES + 1];
    np_status status = copy_text(ctx, api, row, text, ROW_BYTES);
    return status == NP_OK ? add_row(document, id, text) : status;
}

static np_status NP_CALL append_row(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = integer(ctx, api, call->explicit_args[0], document->count, &id);
    return status == NP_OK ? append_text(document, ctx, api, id, call->explicit_args[1]) : status;
}

static np_status NP_CALL append_named(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = named_node(document, ctx, api, call->explicit_args[0], &id);
    return status == NP_OK ? append_text(document, ctx, api, id, call->explicit_args[1]) : status;
}

static np_status clear_control(nui_document *document, uint32_t id)
{
    if (!id || (!document->nodes[id].rows && document->nodes[id].props.kind != BOX)) return NP_E_TYPE;
    document->clear[id] = true;
    for (uint32_t i = 0; i < document->addition_count; i++)
        if (document->additions[i].node == id) document->additions[i].node = 0;
    return NP_OK;
}

static np_status NP_CALL clear_node(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = integer(ctx, api, call->explicit_args[0], document->count, &id);
    return status == NP_OK ? clear_control(document, id) : status;
}

static np_status NP_CALL clear_named(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = named_node(document, ctx, api, call->explicit_args[0], &id);
    return status == NP_OK ? clear_control(document, id) : status;
}

static np_status NP_CALL refresh_node(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t id;
    np_status status = integer(ctx, api, call->explicit_args[0], document->count, &id);
    if (status != NP_OK) return status;
    if (!id) return NP_E_RANGE;
    document->repaint = true;
    return NP_OK;
}

#include "document_manifest.h"

static const np_module_v1 module = {
    sizeof(np_module_v1), 1, 1, sizeof(exports) / sizeof(exports[0]), manifest, sizeof(manifest), exports
};

static nui_status decorate(nui_context *ui, nui_handle control, const description *props)
{
    uint32_t flags = NUI_TEXT_FIT | (props->visible ? 0u : NUI_HIDDEN);
    nui_appearance style = {.version = NUI_MODERN_VERSION, .flags = flags};
    if (props->kind == CARD || props->kind == TABLE || props->kind == LIST) {
        style.tone = NUI_TONE_CARD;
        style.flags |= NUI_ROUND_CLIP;
        for (unsigned i = 0; i < 4; i++) style.corner[i] = 12;
    }
    if (props->effect == 1) {
        style.tone = NUI_TONE_SURFACE;
        style.flags |= NUI_HIGHLIGHT;
    }
    if (props->effect == 2) {
        style.flags |= NUI_ACCENT_GRADIENT;
        style.tone = NUI_TONE_ACCENT;
    }
    nui_status status = nui_set_appearance(ui, control, &style);
    if (status == NUI_OK) status = nui_glow(ui, control, props->effect == 2 ? NUI_CRIMSON_RED : 0,
                                           props->effect == 2 ? 5 : 0);
    return status;
}

static nui_status label_control(nui_context *ui, nui_handle control, const description *props)
{
    uint32_t bytes = (uint32_t)strlen(props->title);
    if (props->kind == BOX)
        return nui_set_placeholder(ui, control, props->title, bytes);
    if (props->kind == BUTTON || props->kind == TEXT)
        return nui_set_text(ui, control, props->title, bytes);
    return NUI_OK;
}

static nui_status mount(nui_document *document)
{
    const nui_kind kinds[] = {0, NUI_PANEL, NUI_PANEL, NUI_SCROLLVIEW, NUI_BUTTON, NUI_SCROLLVIEW,
                              NUI_TEXTBOX, NUI_TEXT, NUI_SWITCH, NUI_TABS, NUI_PROGRESS, NUI_GRID};
    for (uint32_t i = 1; i <= document->next_count; i++) {
        const description *props = &document->next[i];
        component *node = &document->nodes[i];
        nui_status status = nui_node_create(document->ui, kinds[props->kind], &node->control);
        if (status != NUI_OK) return status;
        if (props->parent)
            status = nui_append(document->ui, document->nodes[props->parent].control, node->control);
        else
            status = nui_set_root(document->ui, node->control);
        if (status != NUI_OK) return status;
        status = nui_set_access_label(document->ui, node->control, props->label, (uint32_t)strlen(props->label));
        if (status != NUI_OK) return status;
        if (props->kind == LIST || props->kind == TABLE) node->rows = node->control;
        if (props->kind == IMAGE) {
            const bitmap *image = &document->next_images[i];
            if (!image->width) continue;
            status = nui_set_layout(document->ui, node->control,
                                    &(nui_layout_options){.rows = image->height, .columns = image->width});
            if (status != NUI_OK) return status;
            for (uint32_t y = 0; y < image->height; y++)
                for (uint32_t x = 0; x < image->width; x++) {
                    nui_handle pixel;
                    status = nui_node_create(document->ui, NUI_PANEL, &pixel);
                    if (status == NUI_OK) status = nui_append(document->ui, node->control, pixel);
                    if (status == NUI_OK) status = nui_set_layout(document->ui, pixel,
                                                                  &(nui_layout_options){.row = y, .column = x});
                    if (status != NUI_OK) return status;
                }
        }
    }
    return NUI_OK;
}

static void paint_bitmap(nui_document *document, uint32_t id)
{
    const bitmap *next = &document->next_images[id];
    uint32_t parent = nui_slot(document->ui, document->nodes[id].control);
    uint32_t pixel = document->ui->nodes[parent].first;
    for (uint32_t i = 0; pixel; i++, pixel = document->ui->nodes[pixel].next)
        nui_set_style(document->ui, document->ui->nodes[pixel].id,
                      &(nui_style){.mask = NUI_STYLE_BACKGROUND, .background = next->color[i]});
    document->images[id] = *next;
}

static nui_status arrange_document(nui_document *document)
{
    const float heights[] = {0, 0, 150, 120, 40, 140, 38, 28, 34, 44, 18, 40};
    float flow[NODE_LIMIT + 1] = {0};
    for (uint32_t i = 2; i <= document->count; i++) {
        const component *node = &document->nodes[i];
        const description *props = &node->props;
        const component *parent = &document->nodes[props->parent];
        if (parent->props.kind != CARD && parent->props.kind != WINDOW) continue;
        nui_rect box;
        nui_status status = nui_bounds(document->ui, parent->control, &box);
        if (status != NUI_OK) return status;
        const float margin = 12;
        float width = props->width ? (float)props->width : fmaxf(0, box.width - 2 * margin);
        if (!props->width && (props->kind == BUTTON || props->kind == SWITCH)) width = fminf(width, 132);
        float height = props->height ? (float)props->height : heights[props->kind];
        width = fminf(width, fmaxf(0, box.width - 2 * margin));
        height = fminf(height, fmaxf(0, box.height - 2 * margin));
        float x = margin, y = margin;
        if (props->anchor == 1 || props->anchor == 3) x = box.width - width - margin;
        if (props->anchor >= 5) x = (box.width - width) / 2;
        if (props->anchor == 1 || props->anchor == 2 || props->anchor == 6) y = box.height - height - margin;
        if (props->anchor == 7) y = (box.height - height) / 2;
        if (!props->anchor) {
            y += flow[props->parent];
            if (props->visible) flow[props->parent] += height + 8;
        }
        status = nui_place(document->ui, node->control, &(nui_rect){fmaxf(0, x), fmaxf(0, y), width, height});
        if (status != NUI_OK) return status;
    }
    return NUI_OK;
}

static nui_status commit_rows(nui_document *document)
{
    uint32_t counts[NODE_LIMIT + 1];
    for (uint32_t i = 1; i <= document->count; i++)
        counts[i] = document->clear[i] ? 0 : document->nodes[i].row_count;
    for (uint32_t i = 0; i < document->addition_count; i++) {
        const row_change *change = &document->additions[i];
        if (change->node && (!document->nodes[change->node].rows || ++counts[change->node] > ROW_LIMIT))
            return NUI_LIMIT;
    }
    nui_status status = NUI_OK;
    for (uint32_t i = 0; i < document->addition_count; i++) {
        row_change *change = &document->additions[i];
        if (!change->node) continue;
        status = nui_node_create(document->ui, NUI_TEXT, &change->control);
        if (status == NUI_OK)
            status = nui_set_text(document->ui, change->control, change->text, (uint32_t)strlen(change->text));
        if (status != NUI_OK) {
            for (uint32_t j = 0; j <= i; j++)
                if (document->additions[j].control) nui_node_destroy(document->ui, document->additions[j].control);
            return status;
        }
    }
    for (uint32_t i = 1; i <= document->count; i++) {
        if (!document->clear[i]) continue;
        component *node = &document->nodes[i];
        while (node->row_count) nui_node_destroy(document->ui, node->row[--node->row_count]);
        if (node->props.kind == BOX) nui_set_text(document->ui, node->control, "", 0);
    }
    for (uint32_t i = 0; i < document->addition_count; i++) {
        const row_change *change = &document->additions[i];
        if (!change->node) continue;
        component *node = &document->nodes[change->node];
        status = nui_append(document->ui, node->rows, change->control);
        if (status != NUI_OK) return status;
        node->row[node->row_count++] = change->control;
    }
    return NUI_OK;
}

static nui_status evaluate(nui_document *document, uint32_t event)
{
    document->event = event;
    document->next_count = document->addition_count = 0;
    document->repaint = false;
    memset(document->clear, 0, sizeof(document->clear));
    if (!nopen_embed_run(document->runtime, NULL)) {
        snprintf(document->error, sizeof(document->error), "%s", nopen_embed_last_error(document->runtime));
        return NUI_RUNTIME_ERROR;
    }
    if (!document->next_count || (document->count && document->next_count != document->count))
        return NUI_INVALID;
    bool first = !document->count;
    nui_status status;
    if (first && (status = mount(document)) != NUI_OK) return status;
    document->count = document->next_count;
    status = commit_rows(document);
    if (status != NUI_OK) return status;
    bool layout = first;
    for (uint32_t i = 1; i <= document->count; i++) {
        component *node = &document->nodes[i];
        const description *next = &document->next[i];
        if (first || next->visible != node->props.visible || next->effect != node->props.effect) {
            status = decorate(document->ui, node->control, next);
            if (status != NUI_OK) return status;
            if (!first && next->effect != node->props.effect && next->effect >= 3)
                nui_shimmer(document->ui, node->control, next->effect == 3 ? 260 : 180);
        }
        if (first || strcmp(next->title, node->props.title)) {
            status = label_control(document->ui, node->control, next);
            if (status != NUI_OK) return status;
        }
        if (next->kind == IMAGE && (first || memcmp(&document->images[i], &document->next_images[i], sizeof(bitmap))))
            paint_bitmap(document, i);
        if ((first || next->value != node->props.value) && (next->kind == SWITCH || next->kind == PROGRESS)) {
            float value = (float)next->value / (next->kind == PROGRESS ? 1000.f : 1.f);
            status = nui_set_value(document->ui, node->control, value);
            if (status != NUI_OK) return status;
        }
        layout |= next->visible != node->props.visible || next->width != node->props.width ||
                  next->height != node->props.height || next->anchor != node->props.anchor;
        node->props = *next;
    }
    if (document->repaint) nui_invalidate(document->ui, 0);
    return layout ? arrange_document(document) : NUI_OK;
}

nui_status nui_document_open(const char *app_path, const char *library_path, nui_document **out,
                             char *diagnostic, uint32_t capacity)
{
    if (!app_path || !library_path || !out || (capacity && !diagnostic)) return NUI_INVALID;
    nui_document *document = calloc(1, sizeof(*document));
    if (!document) return NUI_NOMEM;
    nui_status status = nui_create(NUI_ABI_VERSION, &document->ui);
    if (status == NUI_OK) status = nui_set_tokens(document->ui, nui_crimson_tokens());
    if (status == NUI_OK) {
        document->runtime = nopen_embed_create(NULL);
        if (!document->runtime) status = NUI_NOMEM;
    }
    if (status == NUI_OK) {
        nopen_embed_set_limits(document->runtime, 60000, 4u * 1024u * 1024u, 64);
        if (!nopen_embed_register_native(document->runtime, "nopen.ui.tree", &module, document) ||
            !nopen_embed_add_lib_file(document->runtime, library_path) ||
            !nopen_embed_load_app_file(document->runtime, app_path)) {
            snprintf(document->error, sizeof(document->error), "%s", nopen_embed_last_error(document->runtime));
            status = NUI_RUNTIME_ERROR;
        } else status = evaluate(document, 0);
    }
    if (status != NUI_OK) {
        if (capacity) snprintf(diagnostic, capacity, "NopenUI (%u): %s", status, document->error);
        nui_document_close(document);
        return status;
    }
    *out = document;
    return NUI_OK;
}

void nui_document_close(nui_document *document)
{
    if (!document) return;
    nopen_embed_destroy(document->runtime);
    nui_destroy(document->ui);
    free(document);
}

nui_context *nui_document_ui(nui_document *document) { return document ? document->ui : NULL; }

nui_status nui_document_resize(nui_document *document, uint32_t width, uint32_t height, float scale)
{
    if (!document) return NUI_INVALID;
    nui_status status = nui_resize(document->ui, width, height, scale);
    return status == NUI_OK ? arrange_document(document) : status;
}

nui_status nui_document_input(nui_document *document, const nui_input *input)
{
    if (!document || !input) return NUI_INVALID;
    document->error[0] = 0;
    nui_status status = nui_dispatch(document->ui, input);
    if (status != NUI_OK) return status;
    nui_event event;
    while (nui_poll(document->ui, &event) == NUI_OK) {
        if (event.kind != NUI_CLICK && event.kind != NUI_CHANGED && event.kind != NUI_VALUE_CHANGED) continue;
        for (uint32_t i = 1; i <= document->count; i++) {
            if (document->nodes[i].control != event.source) continue;
            uint32_t change = event.kind != NUI_CLICK;
            if (!(document->nodes[i].props.events & (1u << change))) break;
            status = evaluate(document, i * 2 + change);
            if (status != NUI_OK) return status;
            break;
        }
    }
    return NUI_OK;
}

const char *nui_document_error(const nui_document *document) { return document ? document->error : ""; }
