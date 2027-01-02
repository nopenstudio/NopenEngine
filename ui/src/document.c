#define _POSIX_C_SOURCE 200809L
#include "nopenui/document.h"
#include "nopenui/crimson.h"
#include "nopenui/icon.h"
#include "internal.h"
#include "utf8.h"
#include "napp_native.h"
#include "nopen_native_context.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { NODE_LIMIT = 256, ROW_LIMIT = 64, ROW_BYTES = 256, LABEL_BYTES = 96, DIM_LIMIT = 8192, IMAGE_SIDE = NUI_TRACKS };
enum {
    WINDOW = 1, CARD, TABLE, BUTTON, LIST, BOX, TEXT, SWITCH, TABS, PROGRESS, IMAGE,
    ROW, COLUMN, GRID, SIDEBAR, TOPBAR, DIVIDER, SCROLL_LIST, TEXT_ENTRY, PASSWORD,
    SLIDER, CHECKBOX, SELECT, PROGRESS_BAR, BADGE, ICON, MODAL, TOAST, CONFIRM,
    SETTINGS, EXPLORER, DASHBOARD, FORM, TAB_PANEL, FIELD_ACTION, PASTE, REVEAL
};
enum { GAP, PADDING, COLUMNS, ROWS, MINIMUM, MAXIMUM, STEP, ROLE, COLOR, DISABLED, THEME, OPTION_COUNT };
enum { STEP_LIMIT = 60000, SELECT_LIMIT = 12, TOAST_MS = 2800 };

typedef struct {
    uint32_t parent, kind, anchor, width, height, effect, visible, events;
    int32_t value, option[OPTION_COUNT];
    uint32_t focus, scroll, scroll_at;
    bool effect_set, visible_set, value_set, custom_palette;
    nui_tokens palette;
    char icon[LABEL_BYTES + 1];
    char title[NUI_TEXT_LIMIT + 1], label[LABEL_BYTES + 1];
} description;

typedef struct {
    uint32_t width, height, color[IMAGE_SIDE * IMAGE_SIDE];
} bitmap;

typedef struct {
    description props;
    nui_handle control, rows, backdrop, heading, explanation, popup, field_frame;
    bool revealed;
    uint64_t toast_until;
    bool toast_pending;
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
    bool clear[NODE_LIMIT + 1], input_override;
    uint8_t visibility[NODE_LIMIT + 1];
    uint16_t tab_selection[NODE_LIMIT + 1];
    bool write_title[NODE_LIMIT + 1];
    char titles[NODE_LIMIT + 1][NUI_TEXT_LIMIT + 1];
    uint32_t modal, select, input_node;
    int32_t input_value;
    nui_handle restore_focus;
    uint32_t event, count, next_count, addition_count;
    bool repaint, mask_passwords;
    char error[512];
    nui_document_diagnostic diagnostic;
    uint64_t step_limit;
    nui_document_clipboard clipboard;
    void *clipboard_context;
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

static bool text_entry(uint32_t kind)
{
    return kind == BOX || kind == TEXT_ENTRY || kind == PASSWORD;
}

static bool field_action(uint32_t kind)
{
    return kind >= FIELD_ACTION && kind <= REVEAL;
}

static bool scroll_list(uint32_t kind)
{
    return kind == LIST || kind == TABLE || kind == SCROLL_LIST;
}

static bool is_window(uint32_t kind)
{
    return kind == WINDOW || (kind >= SETTINGS && kind <= FORM);
}

static bool is_modal(uint32_t kind)
{
    return kind == MODAL || kind == CONFIRM;
}

static bool is_panel(uint32_t kind)
{
    return is_window(kind) || kind == CARD || kind == TAB_PANEL || (kind >= ROW && kind <= TOPBAR) || is_modal(kind);
}

static bool scalar_control(uint32_t kind)
{
    return kind == SWITCH || kind == CHECKBOX || kind == PROGRESS || kind == PROGRESS_BAR ||
           kind == SLIDER || kind == SELECT || kind == TABS;
}

static np_status signed_integer(np_context *ctx, const np_api_v1 *api, np_token token,
                                int32_t minimum, int32_t maximum, int32_t *out)
{
    uint32_t tag;
    uint64_t bits;
    np_status status = api->inspect(ctx, token, &tag, &bits);
    if (status != NP_OK) return status;
    if (tag != NP_TAG_INT) return NP_E_TYPE;
    int64_t span = (int64_t)bits;
    if (span < minimum || span > maximum) return NP_E_RANGE;
    *out = (int32_t)span;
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
    uint32_t *values[] = {&next->anchor, &next->width, &next->height, &next->effect, &next->visible};
    const uint32_t previous[] = {current->anchor, current->width, current->height, current->effect,
                                 current->visible};
    uint32_t count;
    np_status status = api->length(ctx, flags, &count);
    if (status != NP_OK) return status;
    if (count != sizeof(values) / sizeof(values[0]) + 2) return NP_E_TYPE;
    for (uint32_t i = 0; i < count; i++) {
        np_token flag;
        uint32_t updated;
        status = api->at(ctx, flags, i + 1, &flag);
        if (status == NP_OK) status = integer(ctx, api, flag, 1, &updated);
        if (status != NP_OK) return status;
        if (updated) {
            if (i == 3) next->effect_set = true;
            if (i == 4) next->visible_set = true;
            if (i == 5) next->value_set = true;
            continue;
        }
        if (i + 1 == count) memcpy(next->title, current->title, sizeof(next->title));
        else if (i + 2 == count) next->value = current->value;
        else *values[i] = previous[i];
    }
    return NP_OK;
}

static np_status read_options(np_context *ctx, const np_api_v1 *api, np_token options,
                              const description *previous, description *next)
{
    enum { OPTION_FIELDS = OPTION_COUNT + 5 };
    const int32_t limits[OPTION_COUNT] = {128, 128, 16, 16, 100000, 100000, 200000, 6, 0xffffff, 1, 2};
    np_token fields[OPTION_FIELDS + 1];
    uint32_t count;
    np_status status = api->length(ctx, options, &count);
    if (status != NP_OK) return status;
    if (count != OPTION_FIELDS && count != OPTION_FIELDS + 1) return NP_E_TYPE;
    bool has_palette_field = count == OPTION_FIELDS + 1;
    for (uint32_t i = 0; i < count; i++) {
        status = api->at(ctx, options, i + 1, &fields[i]);
        if (status != NP_OK) return status;
    }
    status = api->length(ctx, fields[OPTION_COUNT + 1], &count);
    if (status != NP_OK) return status;
    if (count != OPTION_COUNT + 1) return NP_E_TYPE;
    for (uint32_t i = 0; i < count; i++) {
        np_token flag;
        uint32_t changed;
        status = api->at(ctx, fields[OPTION_COUNT + 1], i + 1, &flag);
        if (status == NP_OK) status = integer(ctx, api, flag, 1, &changed);
        if (status != NP_OK) return status;
        if (!i) {
            if (previous && !changed) memcpy(next->icon, previous->icon, sizeof(next->icon));
            else status = copy_text(ctx, api, fields[i], next->icon, LABEL_BYTES);
        } else if (previous && !changed) {
            next->option[i - 1] = previous->option[i - 1];
        } else {
            uint32_t option_index = i - 1;
            int32_t minimum = option_index == MINIMUM || option_index == MAXIMUM ? -100000 :
                              option_index == GAP || option_index == PADDING ? -1 : 0;
            status = signed_integer(ctx, api, fields[i], minimum, limits[i - 1], &next->option[i - 1]);
        }
        if (status != NP_OK) return status;
    }
    status = integer(ctx, api, fields[OPTION_COUNT + 2], 1, &next->focus);
    if (status == NP_OK) status = integer(ctx, api, fields[OPTION_COUNT + 3], 1, &next->scroll);
    if (status == NP_OK) status = integer(ctx, api, fields[OPTION_COUNT + 4], DIM_LIMIT, &next->scroll_at);
    if (status != NP_OK || !has_palette_field) return status;
    status = api->length(ctx, fields[OPTION_FIELDS], &count);
    if (status != NP_OK || count == 0) return status;
    if (count != 11 || next->parent != 0) return NP_E_RANGE;
    uint32_t colors[11];
    for (uint32_t i = 0; i < count; i++) {
        np_token color;
        status = api->at(ctx, fields[OPTION_FIELDS], i + 1, &color);
        if (status == NP_OK) status = integer(ctx, api, color, 0xffffffu, &colors[i]);
        if (status != NP_OK) return status;
        colors[i] = (colors[i] << 8) | 255u;
    }
    next->palette = (nui_tokens){colors[0], colors[1], colors[2], colors[3], colors[4], colors[5],
                                 colors[6], colors[7], colors[8], colors[9], colors[10]};
    next->custom_palette = true;
    return NP_OK;
}

static np_status named_node(nui_document *, np_context *, const np_api_v1 *, np_token, uint32_t *);

static np_status record_named_update(nui_document *document, np_context *ctx, const np_api_v1 *api, np_token list)
{
    np_token field;
    uint32_t id, visible;
    np_status status = api->at(ctx, list, 1, &field);
    if (status == NP_OK) status = named_node(document, ctx, api, field, &id);
    if (status == NP_OK) status = api->at(ctx, list, 2, &field);
    uint32_t tag;
    uint64_t bits;
    if (status == NP_OK) status = api->inspect(ctx, field, &tag, &bits);
    if (status == NP_OK && tag == NP_TAG_LIST) {
        if (document->nodes[id].props.kind != TABS) return NP_E_TYPE;
        uint32_t count, selected;
        status = api->length(ctx, field, &count);
        if (status != NP_OK) return status;
        if (count != 1) return NP_E_RANGE;
        status = api->at(ctx, field, 1, &field);
        if (status == NP_OK) status = integer(ctx, api, field, NODE_LIMIT - 1, &selected);
        if (status != NP_OK) return status;
        if (nui_check_value(document->ui, document->nodes[id].control, (float)selected) != NUI_OK) return NP_E_RANGE;
        document->tab_selection[id] = (uint16_t)(selected + 1);
        return NP_OK;
    }
    if (status == NP_OK && tag == NP_TAG_TEXT) {
        if (document->nodes[id].props.kind != TEXT) return NP_E_TYPE;
        status = copy_text(ctx, api, field, document->titles[id], NUI_TEXT_LIMIT);
        if (status == NP_OK) document->write_title[id] = true;
        return status;
    }
    if (status == NP_OK) status = integer(ctx, api, field, 1, &visible);
    if (status == NP_OK) document->visibility[id] = (uint8_t)(visible + 1);
    return status;
}

static np_status NP_CALL record_node(np_context *ctx, const np_api_v1 *api, const np_call_v1 *call)
{
    nui_document *document = nopen_native_host_data(ctx);
    uint32_t length;
    np_token list = call->explicit_args[0], fields[15];
    np_status status = api->length(ctx, list, &length);
    if (status != NP_OK) return status;
    if (length == 2) return record_named_update(document, ctx, api, list);
    if (length != 14 && length != 15) return NP_E_TYPE;
    for (uint32_t i = 0; i < length; i++) {
        status = api->at(ctx, list, i + 1, &fields[i]);
        if (status != NP_OK) return status;
    }
    description node = {.option = {[GAP] = -1, [PADDING] = -1}};
    uint32_t id;
    uint32_t *dest[] = {&id, &node.parent, &node.kind, &node.anchor, &node.width, &node.height,
                        &node.effect, &node.visible, &node.events};
    const uint32_t limits[] = {NODE_LIMIT, NODE_LIMIT, length == 14 ? IMAGE : REVEAL, 7, DIM_LIMIT, DIM_LIMIT, 5, 1, 7};
    for (uint32_t i = 0; i < sizeof(dest) / sizeof(dest[0]); i++) {
        status = integer(ctx, api, fields[i], limits[i], dest[i]);
        if (status != NP_OK) return status;
    }
    status = signed_integer(ctx, api, fields[9], node.kind == SLIDER ? -100000 : 0,
                            node.kind == SLIDER ? 100000 : 1000, &node.value);
    if (status != NP_OK) return status;
    if (id != document->next_count + 1 || node.kind == 0 || node.parent >= id ||
        (id == 1 ? node.parent != 0 || !is_window(node.kind) : node.parent == 0 || (is_window(node.kind) && node.kind != FORM)))
        return NP_E_RANGE;
    if (node.parent) {
        uint32_t kind = document->next[node.parent].kind;
        if (node.kind == TAB_PANEL && kind != TABS) return NP_E_TYPE;
        if (field_action(node.kind) &&
            (!text_entry(kind) || (node.kind == REVEAL && kind != PASSWORD))) return NP_E_TYPE;
        if (!is_panel(kind) && !(kind == TABS && (node.kind == BUTTON || node.kind == TAB_PANEL)) &&
            !(text_entry(kind) && field_action(node.kind))) return NP_E_TYPE;
    }
    if (document->count && (id > document->count || document->nodes[id].props.kind != node.kind ||
        document->nodes[id].props.parent != node.parent)) return NP_E_CONTEXT;
    if ((node.kind == SWITCH || node.kind == CHECKBOX) && node.value > 1) return NP_E_RANGE;
    status = copy_text(ctx, api, fields[10], node.title, text_entry(node.kind) ? NUI_PLACEHOLDER_LIMIT : NUI_TEXT_LIMIT);
    if (status == NP_OK) status = copy_text(ctx, api, fields[11], node.label, LABEL_BYTES);
    if (status != NP_OK) return status;
    if (document->count) {
        /* Each VM run rebuilds the declaration. Preserve properties the handler didn't change. */
        const description *current = &document->nodes[id].props;
        if (current->events != node.events || strcmp(current->label, node.label)) return NP_E_CONTEXT;
        status = keep_unmodified(ctx, api, fields[13], current, &node);
        if (status != NP_OK) return status;
    }
    if (length == 15) {
        status = read_options(ctx, api, fields[14], document->count ? &document->nodes[id].props : NULL, &node);
        if (status != NP_OK) return status;
    }
    if (document->write_title[id])
        memcpy(node.title, document->titles[id], sizeof(node.title));
    if (document->visibility[id]) {
        node.visible = document->visibility[id] - 1;
        node.visible_set = true;
    }
    if (document->tab_selection[id]) {
        node.value = document->tab_selection[id] - 1;
        node.value_set = true;
    }
    if (document->input_override && document->input_node == id &&
        !node.value_set) node.value = document->input_value;
    if (node.kind == SELECT && document->count && (uint32_t)node.value > document->nodes[id].row_count)
        return NP_E_RANGE;
    if (node.kind == SLIDER) {
        int32_t min = node.option[MINIMUM], max = node.option[MAXIMUM];
        if (min >= max || node.option[STEP] < 1 || node.option[STEP] > max - min) return NP_E_RANGE;
        if (node.value < min) node.value = min;
        if (node.value > max) node.value = max;
    }
    if (!document->count && (scroll_list(node.kind) || node.kind == SELECT || node.kind == CONFIRM)) {
        if (node.kind == SELECT || node.kind == CONFIRM) {
            uint32_t count;
            status = api->length(ctx, fields[12], &count);
            if (status != NP_OK) return status;
            if (count > (node.kind == CONFIRM ? 1 : SELECT_LIMIT) || node.value > (int32_t)count) return NP_E_RANGE;
        }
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
    if (!match) return NP_E_NOT_FOUND;
    *out = match;
    return NP_OK;
}

static np_status read_box(nui_document *document, np_context *ctx, const np_api_v1 *api, uint32_t id)
{
    uint32_t bytes;
    char text[NUI_TEXT_LIMIT + 1] = "";
    if (!id) return NP_E_TYPE;
    const component *node = &document->nodes[id];
    if (scalar_control(node->props.kind)) {
        np_token value;
        int32_t number = document->input_override && id == document->input_node ?
                         document->input_value : node->props.value;
        np_status status = api->scalar(ctx, NP_TAG_INT, (uint64_t)(int64_t)number, &value);
        return status == NP_OK ? api->emit(ctx, value) : status;
    }
    if (!text_entry(node->props.kind)) return NP_E_TYPE;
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
    if (!id || (!document->nodes[id].rows && !text_entry(document->nodes[id].props.kind))) return NP_E_TYPE;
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

static nui_status decorate(nui_context *ui, nui_handle control, const description *props, bool mask_passwords)
{
    uint32_t flags = NUI_TEXT_FIT | (props->visible ? 0u : NUI_HIDDEN);
    nui_appearance style = {.version = NUI_MODERN_VERSION, .flags = flags};
    if (props->option[DISABLED] || (mask_passwords && props->kind == REVEAL)) style.flags |= NUI_DISABLED;
    if (props->kind == PASSWORD) style.flags |= NUI_MASK_TEXT;
    if (props->kind == CHECKBOX) style.flags |= NUI_CHECK_MARK | NUI_TEXT_START;
    if (props->kind == BUTTON || props->kind == SELECT || field_action(props->kind)) {
        const uint32_t variants[] = {NUI_PRIMARY, NUI_PRIMARY, NUI_SECONDARY, NUI_GHOST,
                                     NUI_DANGER, NUI_SECONDARY, NUI_SECONDARY};
        style.variant = variants[props->option[ROLE]];
    }
    const uint32_t tones[] = {NUI_TONE_AUTO, NUI_TONE_ACCENT, NUI_TONE_ELEVATED, NUI_TONE_AUTO,
                              NUI_TONE_DANGER, NUI_TONE_SUCCESS, NUI_TONE_ELEVATED};
    style.tone = tones[props->option[ROLE]];
    if (props->kind == CARD || scroll_list(props->kind) || props->kind == SIDEBAR ||
        props->kind == TOPBAR || props->kind == TOAST || is_modal(props->kind)) {
        style.tone = NUI_TONE_CARD;
        style.flags |= NUI_ROUND_CLIP;
        for (unsigned i = 0; i < 4; i++) style.corner[i] = 12;
    } else if (props->kind == BUTTON || props->kind == SELECT || props->kind == TEXT_ENTRY ||
               props->kind == PASSWORD || props->kind == BADGE || field_action(props->kind)) {
        for (unsigned i = 0; i < 4; i++) style.corner[i] = 8;
    }
    if ((props->kind >= SETTINGS && props->kind <= FORM) ||
        (props->kind == WINDOW && props->custom_palette)) style.tone = NUI_TONE_CANVAS;
    if (props->kind == SELECT || props->kind == CHECKBOX) style.flags |= NUI_TEXT_START;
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
    if (status != NUI_OK) return status;
    nui_style colors = {0};
    if (is_modal(props->kind) || props->kind == TOAST || props->kind == DIVIDER) {
        colors.mask |= NUI_STYLE_BACKGROUND;
        colors.background = props->kind == DIVIDER ? nui_crimson_tokens()->line : 0x20191cff;
        if (props->kind == TOAST) {
            colors.mask |= NUI_STYLE_FOREGROUND;
            colors.foreground = props->option[ROLE] == 5 ? nui_crimson_tokens()->success : nui_crimson_tokens()->text;
        }
    }
    if (props->option[ROLE] == 6 || (props->kind == BUTTON && props->option[ROLE] == 5)) {
        colors.mask |= NUI_STYLE_FOREGROUND;
        colors.foreground = props->option[ROLE] == 6 ? 0xffc36aff : nui_crimson_tokens()->success;
    }
    if (props->option[COLOR]) {
        colors.mask |= NUI_STYLE_FOREGROUND;
        colors.foreground = ((uint32_t)props->option[COLOR] << 8) | 255u;
    }
    return nui_set_style(ui, control, &colors);
}

static nui_status label_control(nui_context *ui, nui_handle control, const description *props)
{
    uint32_t bytes = (uint32_t)strlen(props->title);
    if (text_entry(props->kind))
        return nui_set_placeholder(ui, control, props->title, bytes);
    if (props->kind == REVEAL) return NUI_OK;
    if (props->kind == BUTTON || props->kind == TEXT || props->kind == BADGE ||
        props->kind == CHECKBOX || props->kind == SWITCH || props->kind == TOAST || props->kind == ICON || props->kind == SELECT || field_action(props->kind))
        return nui_set_text(ui, control, props->title, bytes);
    return NUI_OK;
}

static nui_status create_child(nui_context *ui, nui_handle parent, nui_kind kind, nui_handle *child)
{
    nui_status status = nui_node_create(ui, kind, child);
    if (status != NUI_OK) return status;
    return parent ? nui_append(ui, parent, *child) : nui_set_root(ui, *child);
}

static enum nui_path_icon document_icon(const char *name)
{
    const struct { const char *name, *stem; } aliases[] = {
        {"ayarlar", "settings"}, {"klasör", "folder"}, {"ara", "search"},
        {"bilgi", "info"}, {"uyarı", "warning"}, {"onay", "check"},
        {"kilit", "lock"}, {"ev", "home"}, {"dosya", "document"}, {"ızgara", "grid"}
    };
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++)
        if (!strcmp(name, aliases[i].name)) return nui_icon_find_v1(aliases[i].stem);
    return nui_icon_find_v1(name);
}

static nui_status mount_popup(nui_document *document, component *node, uint32_t id)
{
    nui_context *ui = document->ui;
    nui_status status = create_child(ui, document->nodes[1].control, NUI_SCROLLVIEW, &node->popup);
    if (status == NUI_OK) status = nui_layer(ui, node->popup, 40, 0);
    if (status == NUI_OK) status = nui_set_appearance(ui, node->popup, &(nui_appearance){
        .version = NUI_MODERN_VERSION, .tone = NUI_TONE_ELEVATED,
        .flags = NUI_HIDDEN | NUI_ROUND_CLIP, .corner = {8, 8, 8, 8}
    });
    for (uint32_t i = 0; status == NUI_OK && i < document->addition_count; i++) {
        row_change *row = &document->additions[i];
        if (row->node != id) continue;
        nui_handle option = 0;
        status = create_child(ui, node->popup, NUI_BUTTON, &option);
        if (status == NUI_OK) status = nui_set_layout(ui, option, &(nui_layout_options){.height = 36});
        if (status == NUI_OK) status = nui_set_appearance(ui, option, &(nui_appearance){
            .version = NUI_MODERN_VERSION, .variant = NUI_SECONDARY, .flags = NUI_TEXT_START | NUI_TEXT_FIT
        });
        if (status == NUI_OK) status = nui_set_text(ui, option, row->text, (uint32_t)strlen(row->text));
        if (status == NUI_OK) node->row[node->row_count++] = option;
        row->node = 0;
    }
    return status;
}

static nui_status mount(nui_document *document)
{
    const nui_kind kinds[] = {0, NUI_PANEL, NUI_PANEL, NUI_SCROLLVIEW, NUI_BUTTON, NUI_SCROLLVIEW,
                              NUI_TEXTBOX, NUI_TEXT, NUI_SWITCH, NUI_TABS, NUI_PROGRESS, NUI_GRID,
                              NUI_PANEL, NUI_PANEL, NUI_PANEL, NUI_PANEL, NUI_PANEL, NUI_PANEL,
                              NUI_SCROLLVIEW, NUI_TEXTBOX, NUI_TEXTBOX, NUI_SLIDER, NUI_SWITCH, NUI_BUTTON,
                              NUI_PROGRESS, NUI_BADGE, NUI_TEXT, NUI_PANEL, NUI_BADGE, NUI_PANEL,
                              NUI_PANEL, NUI_PANEL, NUI_PANEL, NUI_PANEL, NUI_PANEL, NUI_BUTTON, NUI_BUTTON, NUI_BUTTON};
    for (uint32_t i = 1; i <= document->next_count; i++) {
        const description *props = &document->next[i];
        component *node = &document->nodes[i];
        nui_context *ui = document->ui;
        nui_handle parent = props->parent ? document->nodes[props->parent].control : 0;
        if (is_modal(props->kind) || props->kind == TOAST) parent = document->nodes[1].control;
        nui_status status = NUI_OK;
        if (props->kind == TAB_PANEL) parent = document->nodes[document->next[props->parent].parent].control;
        if (field_action(props->kind)) parent = document->nodes[props->parent].field_frame;
        if (text_entry(props->kind)) {
            for (uint32_t child = i + 1; child <= document->next_count; child++) {
                if (document->next[child].parent != i || !field_action(document->next[child].kind)) continue;
                status = create_child(ui, parent, NUI_PANEL, &node->field_frame);
                if (status != NUI_OK) return status;
                status = nui_set_appearance(ui, node->field_frame, &(nui_appearance){
                    .version = NUI_MODERN_VERSION, .tone = NUI_TONE_CANVAS,
                    .flags = NUI_ROUND_CLIP, .corner = {8,8,8,8}});
                if (status != NUI_OK) return status;
                parent = node->field_frame;
                break;
            }
        }
        if (is_modal(props->kind)) {
            status = create_child(ui, parent, NUI_PANEL, &node->backdrop);
            if (status == NUI_OK) status = nui_layer(ui, node->backdrop, 20, 0);
            if (status == NUI_OK) status = nui_set_style(ui, node->backdrop, &(nui_style){
                .mask = NUI_STYLE_BACKGROUND, .background = 0x070509bf
            });
        }
        if (status == NUI_OK) status = create_child(ui, parent, kinds[props->kind], &node->control);
        if (status == NUI_OK && is_modal(props->kind)) {
            status = nui_layer(ui, node->control, 30, 0);
            if (status == NUI_OK) status = create_child(ui, node->control, NUI_TEXT, &node->heading);
            if (status == NUI_OK) status = nui_set_appearance(ui, node->heading, &(nui_appearance){
                .version = NUI_MODERN_VERSION, .typography = NUI_HEADING,
                .flags = NUI_TEXT_START | NUI_TEXT_BOLD | NUI_TEXT_FIT
            });
            if (status == NUI_OK) status = nui_set_style(ui, node->heading, &(nui_style){
                .mask = NUI_STYLE_FOREGROUND, .foreground = nui_crimson_tokens()->text
            });
            if (status == NUI_OK && props->kind == CONFIRM) {
                status = create_child(ui, node->control, NUI_TEXT, &node->explanation);
                if (status == NUI_OK) status = nui_set_style(ui, node->explanation, &(nui_style){
                    .mask = NUI_STYLE_FOREGROUND, .foreground = nui_crimson_tokens()->text
                });
                for (uint32_t r = 0; status == NUI_OK && r < document->addition_count; r++)
                    if (document->additions[r].node == i) {
                        const char *content = document->additions[r].text;
                        status = nui_set_text(ui, node->explanation, content, (uint32_t)strlen(content));
                        document->additions[r].node = 0;
                    }
            }
        }
        if (status == NUI_OK && props->kind == SELECT) status = mount_popup(document, node, i);
        if (status == NUI_OK && props->kind == TOAST) status = nui_layer(ui, node->control, 50, 0);
        if (status != NUI_OK) return status;
        status = nui_set_access_label(document->ui, node->control, props->label, (uint32_t)strlen(props->label));
        if (status != NUI_OK) return status;
        if (scroll_list(props->kind)) node->rows = node->control;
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

static float preferred_height(const description *props)
{
    static const float heights[] = {
        0, 0, 150, 120, 40, 140, 38, 28, 34, 44, 18, 40,
        48, 144, 144, 240, 48, 1, 180, 40, 40, 38, 38, 40,
        18, 30, 32, 276, 42, 228, 0, 0, 0, 168, 186, 44, 44, 44
    };
    return props->height ? (float)props->height : heights[props->kind];
}

static nui_status check_forms(nui_document *document)
{
    uint16_t buttons[NODE_LIMIT + 1] = {0}, panels[NODE_LIMIT + 1] = {0};
    uint8_t actions[NODE_LIMIT + 1] = {0};
    for (uint32_t i = 2; i <= document->next_count; i++) {
        const description *node = &document->next[i];
        if (node->kind == TAB_PANEL) panels[node->parent]++;
        else if (node->kind == BUTTON && document->next[node->parent].kind == TABS) buttons[node->parent]++;
        else if (field_action(node->kind) && ++actions[node->parent] != 1) return NUI_INVALID;
    }
    for (uint32_t i = 1; i <= document->next_count; i++)
        if (panels[i] && (buttons[i] != panels[i] || document->next[i].value >= panels[i])) return NUI_INVALID;
    return NUI_OK;
}

static nui_status sync_forms(nui_document *document)
{
    nui_context *ui = document->ui;
    uint16_t buttons[NODE_LIMIT + 1] = {0}, panels[NODE_LIMIT + 1] = {0};
    bool managed[NODE_LIMIT + 1] = {false};
    for (uint32_t i = 2; i <= document->count; i++)
        if (document->nodes[i].props.kind == TAB_PANEL) managed[document->nodes[i].props.parent] = true;
    for (uint32_t i = 2; i <= document->count; i++) {
        component *node = &document->nodes[i];
        const uint32_t parent = node->props.parent;
        const component *owner = &document->nodes[parent];
        nui_status status = NUI_OK;
        if (node->props.kind == TAB_PANEL)
            status = nui_set_visible(ui, node->control, owner->props.visible &&
                (int32_t)panels[parent]++ == owner->props.value);
        else if (managed[parent] && node->props.kind == BUTTON) {
            const uint32_t slot = nui_slot(ui, node->control);
            nui_appearance paint = ui->nodes[slot].modern;
            const bool selected = (int32_t)buttons[parent]++ == owner->props.value;
            paint.variant = selected ? NUI_PRIMARY : NUI_GHOST;
            paint.tone = NUI_TONE_AUTO;
            paint.flags |= NUI_TEXT_BOLD;
            status = nui_set_appearance(ui, node->control, &paint);
        }
        if (node->field_frame)
            status = nui_set_visible(ui, node->field_frame, node->props.visible);
        if (status != NUI_OK) return status;
    }
    return NUI_OK;
}

static bool page_sidebar(uint32_t kind)
{
    return kind == SETTINGS || kind == EXPLORER;
}

static uint32_t flow_items(const nui_document *document, uint32_t parent)
{
    uint32_t count = 0;
    for (uint32_t i = parent + 1; i <= document->count; i++) {
        const description *props = &document->nodes[i].props;
        if (props->parent == parent && props->visible && !props->anchor &&
            !is_modal(props->kind) && props->kind != TOAST) count++;
    }
    return count;
}

static nui_status arrange_overlay(nui_document *document, const component *node, const nui_rect *root)
{
    const description *props = &node->props;
    const bool modal = is_modal(props->kind);
    float width = fminf(fmaxf(0, root->width - 32),
                        props->width ? (float)props->width : modal ? 480 : 340);
    float height = fminf(fmaxf(0, root->height - 32), preferred_height(props));
    float x = modal ? (root->width - width) * .5f : fmaxf(0, root->width - width - 20);
    float y = modal ? (root->height - height) * .5f : fmaxf(0, root->height - height - 20);
    nui_status status = NUI_OK;
    if (modal) status = nui_place(document->ui, node->backdrop, root);
    if (status == NUI_OK)
        status = nui_place(document->ui, node->control, &(nui_rect){x, y, width, height});
    float inner = fmaxf(0, width - 36);
    if (status == NUI_OK && node->heading)
        status = nui_place(document->ui, node->heading, &(nui_rect){18, 12, inner, 30});
    if (status == NUI_OK && node->explanation)
        status = nui_place(document->ui, node->explanation, &(nui_rect){18, 48, inner, 30});
    return status;
}

static nui_status arrange_popup(nui_document *document, uint32_t id)
{
    const component *node = &document->nodes[id];
    nui_rect root, field;
    nui_status status = nui_bounds(document->ui, document->nodes[1].control, &root);
    if (status == NUI_OK) status = nui_bounds(document->ui, node->control, &field);
    if (status != NUI_OK) return status;
    float below = fmaxf(0, root.height - field.y - field.height - 4);
    float above = fmaxf(0, field.y - 4);
    float height = fminf(216, node->row_count * 36.f);
    bool on_top = height > below && above > below;
    height = fminf(height, on_top ? above : below);
    float y = on_top ? field.y - height - 4 : field.y + field.height + 4;
    return nui_place(document->ui, node->popup, &(nui_rect){field.x, y, field.width, height});
}

static nui_status arrange_document(nui_document *document)
{
    nui_rect root;
    nui_status status = nui_bounds(document->ui, document->nodes[1].control, &root);
    if (status != NUI_OK) return status;
    float flow[NODE_LIMIT + 1] = {0};
    uint32_t placed[NODE_LIMIT + 1] = {0};
    float dashboard_top = 0;
    float tab_body[NODE_LIMIT + 1] = {0};
    for (uint32_t i = 2; i <= document->count; i++) {
        const description *node = &document->nodes[i].props;
        if (node->kind == TAB_PANEL)
            tab_body[node->parent] = fmaxf(tab_body[node->parent], preferred_height(node));
    }
    for (uint32_t i = 2; i <= document->count; i++) {
        const component *node = &document->nodes[i];
        const description *props = &node->props;
        if (is_modal(props->kind) || props->kind == TOAST) {
            status = arrange_overlay(document, node, &root);
            if (status != NUI_OK) return status;
            continue;
        }
        const component *parent = &document->nodes[props->parent];
        uint32_t kind = parent->props.kind;
        if (props->kind == TAB_PANEL) {
            const nui_node *header = &document->ui->nodes[nui_slot(document->ui, parent->control)];
            nui_rect panel = header->position;
            panel.y += panel.height + 6;
            panel.height = tab_body[props->parent];
            status = nui_place(document->ui, node->control, &panel);
            if (status != NUI_OK) return status;
            continue;
        }
        if (field_action(props->kind)) {
            nui_rect frame;
            status = nui_bounds(document->ui, parent->field_frame, &frame);
            if (status != NUI_OK) return status;
            const float action = fminf(frame.width * .44f, props->kind == REVEAL ? 48 : 88);
            status = nui_place(document->ui, parent->control, &(nui_rect){0, 0, frame.width - action, frame.height});
            if (status == NUI_OK) status = nui_place(document->ui, node->control,
                &(nui_rect){frame.width - action, 0, action, frame.height});
            if (status != NUI_OK) return status;
            continue;
        }
        if (!is_panel(kind)) continue;
        nui_rect box;
        status = nui_bounds(document->ui, parent->control, &box);
        if (status != NUI_OK) return status;
        const float margin = parent->props.option[PADDING] >= 0 ? (float)parent->props.option[PADDING] :
                             is_modal(kind) || kind == FORM ? 18 : kind == ROW || kind == COLUMN ? 0 : 12;
        const float gap = parent->props.option[GAP] >= 0 ? (float)parent->props.option[GAP] : 8;
        float inner = fmaxf(0, box.width - 2 * margin), body = fmaxf(0, box.height - 2 * margin);
        float width = props->width ? (float)props->width : inner;
        float height = preferred_height(props);
        float x = margin, y = margin;
        if (page_sidebar(kind)) {
            bool has_sidebar = false;
            for (uint32_t j = props->parent + 1; j <= document->count && !has_sidebar; j++) {
                const description *candidate = &document->nodes[j].props;
                has_sidebar = candidate->parent == props->parent && candidate->kind == SIDEBAR &&
                              candidate->visible;
            }
            if (has_sidebar) {
                float side = fminf(220, inner * .27f);
                if (props->kind == SIDEBAR) {
                    width = side;
                    if (!props->height) height = body;
                } else {
                    x += side + gap;
                    inner = fmaxf(0, inner - side - gap);
                    if (!props->width) width = inner;
                }
            }
        }
        if (!props->width && (props->kind == BUTTON || props->kind == SWITCH) &&
            (kind == WINDOW || kind == CARD)) width = fminf(width, 132);
        if (kind == FORM) {
            inner = fminf(inner, 560);
            x = (box.width - inner) * .5f;
        }
        if (!props->anchor) {
            if (kind == DASHBOARD && props->kind == TOPBAR) {
                if (props->visible) dashboard_top = height + gap;
            } else if (kind == ROW || kind == TOPBAR || kind == GRID || kind == DASHBOARD) {
                uint32_t count = flow_items(document, props->parent);
                uint32_t columns = (uint32_t)parent->props.option[COLUMNS];
                if (!columns && parent->props.option[ROWS])
                    columns = (count + (uint32_t)parent->props.option[ROWS] - 1) /
                              (uint32_t)parent->props.option[ROWS];
                if (!columns) columns = kind == GRID || kind == DASHBOARD ? 2 : count ? count : 1;
                uint32_t row = placed[props->parent] / columns, col = placed[props->parent] % columns;
                float cell = fmaxf(0, (inner - gap * (columns - 1)) / columns);
                width = fminf(width, cell);
                x += col * (cell + gap);
                float row_height = kind == GRID || kind == DASHBOARD ? 60 : body;
                if (kind == DASHBOARD) row_height = 148;
                if (parent->props.option[ROWS])
                    row_height = fmaxf(0, (body - gap * (parent->props.option[ROWS] - 1)) / parent->props.option[ROWS]);
                y += row * (row_height + gap);
                if (kind == DASHBOARD) y += dashboard_top;
                height = fminf(height, row_height);
                if (props->visible) placed[props->parent]++;
            } else if (!(page_sidebar(kind) && props->kind == SIDEBAR)) {
                y += flow[props->parent];
                if (kind == CONFIRM) y += 68;
                else if (kind == MODAL && parent->props.title[0]) y += 34;
                if (props->visible) flow[props->parent] += height + gap +
                    (tab_body[i] ? tab_body[i] + 6 : 0);
            }
        }
        width = fminf(width, inner);
        height = fminf(height, body);
        if (props->anchor == 1 || props->anchor == 3) x = box.width - width - margin;
        if (props->anchor >= 5) x = (box.width - width) * .5f;
        if (props->anchor == 1 || props->anchor == 2 || props->anchor == 6) y = box.height - height - margin;
        if (props->anchor == 7) y = (box.height - height) * .5f;
        status = nui_place(document->ui, node->field_frame ? node->field_frame : node->control,
                           &(nui_rect){fmaxf(0, x), fmaxf(0, y), width, height});
        if (status != NUI_OK) return status;
    }
    return document->select ? arrange_popup(document, document->select) : NUI_OK;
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
        if (text_entry(node->props.kind)) nui_set_text(document->ui, node->control, "", 0);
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

static nui_status apply_theme(nui_document *document, int32_t theme)
{
    static const nui_tokens light = {
        .canvas = 0xf9f3f4ff, .surface = 0xf2e8ebff, .elevated = 0xfffafbff,
        .card = 0xeee0e4ff, .accent = 0xb6183cff, .danger = 0xaa1530ff,
        .success = 0x287042ff, .text = 0x2b2025ff, .muted = 0x69565fff,
        .line = 0xcbb7beff, .on_accent = 0xffffffff
    };
    return nui_set_tokens(document->ui, theme == 2 ? &light : nui_crimson_tokens());
}

static nui_status update_label(nui_document *document, component *node, const description *props)
{
    nui_context *ui = document->ui;
    if (node->heading)
        return nui_set_text(ui, node->heading, props->title, (uint32_t)strlen(props->title));
    if (props->kind == SELECT && props->value > 0) {
        if ((uint32_t)props->value > node->row_count) return NUI_INVALID;
        char label[NUI_TEXT_LIMIT + 1];
        uint32_t bytes;
        nui_status status = nui_get_text(ui, node->row[props->value - 1], label, sizeof(label), &bytes);
        return status == NUI_OK ? nui_set_text(ui, node->control, label, bytes) : status;
    }
    return label_control(ui, node->control, props);
}

static nui_status update_scope(nui_document *document)
{
    nui_context *ui = document->ui;
    uint32_t modal = 0;
    for (uint32_t i = 1; i <= document->count; i++)
        if (is_modal(document->nodes[i].props.kind) && document->nodes[i].props.visible) modal = i;
    if (!document->modal && modal) document->restore_focus = nui_focused(ui);
    bool changed = modal != document->modal;
    document->modal = modal;
    nui_handle scope = document->select ? document->nodes[document->select].popup :
                       modal ? document->nodes[modal].control : 0;
    nui_status status = nui_input_scope(ui, scope);
    if (status == NUI_OK && changed && !modal && document->restore_focus) {
        nui_focus_control(ui, document->restore_focus);
        document->restore_focus = 0;
    }
    return status;
}

static nui_status update_value(nui_document *document, component *node, const description *next)
{
    if (!scalar_control(next->kind) || next->kind == SELECT) return NUI_OK;
    float value = (float)next->value;
    if (next->kind == SLIDER) {
        float range = (float)(next->option[MAXIMUM] - next->option[MINIMUM]);
        value = (value - next->option[MINIMUM]) / range;
        nui_status status = nui_slider_step(document->ui, node->control, next->option[STEP] / range);
        if (status != NUI_OK) return status;
    } else if (next->kind == PROGRESS || next->kind == PROGRESS_BAR) {
        value /= 1000.f;
    } else if (next->kind == TABS) {
        uint32_t slot = nui_slot(document->ui, node->control);
        if (!document->ui->nodes[slot].first) return NUI_OK;
    }
    return nui_set_value(document->ui, node->control, value);
}

static uint64_t monotonic_ns(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) return 0;
    return (uint64_t)time.tv_sec * UINT64_C(1000000000) + (uint64_t)time.tv_nsec;
}

static const char *diagnostic_code(const nopen_runtime_t *runtime)
{
    switch (nopen_embed_last_code(runtime)) {
    case NOPEN_EMBED_ERROR_NONE: return "OK";
    case NOPEN_EMBED_ERROR_STEP_LIMIT: return "E_VM_STEP_LIMIT";
    case NOPEN_EMBED_ERROR_VERIFY_LIMIT: return "E_VERIFY_LIMIT";
    default: return "E_UI_RUNTIME";
    }
}

static void diagnostic_counts(nui_document *document)
{
    bool visible[NODE_LIMIT + 1] = {true};
    document->diagnostic.total_nodes = document->count;
    document->diagnostic.visible_nodes = 0;
    for (uint32_t i = 1; i <= document->count; i++) {
        const description *node = &document->nodes[i].props;
        const uint32_t slot = nui_slot(document->ui, document->nodes[i].control);
        visible[i] = visible[node->parent] && slot &&
            !(document->ui->nodes[slot].modern.flags & NUI_HIDDEN);
        document->diagnostic.visible_nodes += visible[i];
    }
}

static nui_status evaluate(nui_document *document, uint32_t event)
{
    document->event = event;
    document->next_count = document->addition_count = 0;
    document->repaint = false;
    memset(document->clear, 0, sizeof(document->clear));
    memset(document->visibility, 0, sizeof(document->visibility));
    memset(document->tab_selection, 0, sizeof(document->tab_selection));
    memset(document->write_title, 0, sizeof(document->write_title));
    nui_document_diagnostic *diag = &document->diagnostic;
    nopen_embed_stats_t stats;
    const uint64_t start = monotonic_ns();
    bool ran = nopen_embed_run(document->runtime, &stats);
    const uint64_t end = monotonic_ns();
    diag->code = diagnostic_code(document->runtime);
    diag->runtime_status = nopen_embed_last_status(document->runtime);
    nopen_embed_app_module(document->runtime, diag->module, sizeof(diag->module));
    diag->steps = stats.steps_executed;
    diag->step_limit = document->step_limit;
    diag->elapsed_ns = end >= start ? end - start : 0;
    diag->peak_heap_bytes = stats.peak_heap_bytes;
    diag->peak_frames = stats.peak_frames;
    diag->source_line = nopen_embed_last_source_line(document->runtime);
    diagnostic_counts(document);
    if (!ran) {
        snprintf(document->error, sizeof(document->error), "%s", diag->code);
        return NUI_RUNTIME_ERROR;
    }
    if (!document->next_count || (document->count && document->next_count != document->count))
        return NUI_INVALID;
    bool first = !document->count;
    nui_status status = check_forms(document);
    if (status != NUI_OK) return status;
    if (first && (status = mount(document)) != NUI_OK) return status;
    document->count = document->next_count;
    status = commit_rows(document);
    if (status != NUI_OK) return status;
    bool layout = first, scope = first;
    bool was_visible_at[NODE_LIMIT + 1] = {[0] = true};
    for (uint32_t i = 1; i <= document->count; i++) {
        const description *old = &document->nodes[i].props;
        was_visible_at[i] = old->visible && was_visible_at[old->parent];
    }
    const uint32_t entry[] = {0, 0, 0, NUI_ENTER_SLIDE, NUI_ENTER_FADE, NUI_ENTER_SPRING};
    for (uint32_t i = 1; i <= document->count; i++) {
        component *node = &document->nodes[i];
        const description *next = &document->next[i];
        const description *old = &node->props;
        bool visibility = next->visible != old->visible;
        bool options = memcmp(next->option, old->option, sizeof(next->option)) != 0;
        if (first || visibility || options || next->effect != old->effect) {
            status = decorate(document->ui, node->control, next, document->mask_passwords);
            if (status != NUI_OK) return status;
        }
        if (node->backdrop && (first || visibility)) {
            status = nui_set_visible(document->ui, node->backdrop, next->visible);
            if (status != NUI_OK) return status;
            scope = true;
        }
        bool visible = next->visible;
        for (uint32_t parent = next->parent; parent; parent = document->next[parent].parent) {
            visible &= document->next[parent].visible != 0;
        }
        if (visible && entry[next->effect] &&
            (first || !was_visible_at[i] || next->effect != old->effect || next->effect_set)) {
            status = nui_enter(document->ui, node->control, entry[next->effect]);
            if (status != NUI_OK) return status;
        }
        if (next->kind == TOAST && (first || visibility || next->visible_set)) {
            node->toast_pending = next->visible;
            node->toast_until = 0;
        }
        if (i == 1) {
            if (next->custom_palette &&
                (!old->custom_palette || memcmp(&next->palette, &old->palette, sizeof(next->palette))))
                status = nui_set_tokens(document->ui, &next->palette);
            else if (!next->custom_palette &&
                     (old->custom_palette || next->option[THEME] != old->option[THEME]))
                status = apply_theme(document, next->option[THEME]);
            else
                status = NUI_OK;
            if (status != NUI_OK) return status;
        }
        if (first || strcmp(next->title, old->title) || (next->kind == SELECT && next->value != old->value)) {
            status = update_label(document, node, next);
            if (status != NUI_OK) return status;
        }
        if (first || (next->kind != REVEAL && strcmp(next->icon, old->icon))) {
            enum nui_path_icon icon = next->kind == REVEAL ? NUI_PATH_ICON_EYE : document_icon(next->icon);
            if (next->kind != REVEAL && next->icon[0] && icon == NUI_PATH_ICON_COUNT) return NUI_INVALID;
            status = nui_set_icon_v1(document->ui, node->control, icon);
            if (status != NUI_OK) return status;
        }
        if (next->kind == IMAGE && (first || memcmp(&document->images[i], &document->next_images[i], sizeof(bitmap))))
            paint_bitmap(document, i);
        if (first || options || next->value != old->value) {
            status = update_value(document, node, next);
            if (status != NUI_OK) return status;
        }
        layout |= visibility || options || next->width != old->width || next->height != old->height ||
                  next->anchor != old->anchor || (node->heading && strcmp(next->title, old->title));
        if (node->revealed && next->kind == PASSWORD) {
            const uint32_t slot = nui_slot(document->ui, node->control);
            nui_appearance appearance = document->ui->nodes[slot].modern;
            appearance.flags &= ~NUI_MASK_TEXT;
            nui_set_appearance(document->ui, node->control, &appearance);
        }
        node->props = *next;
    }
    if ((status = sync_forms(document)) != NUI_OK) return status;
    if (document->repaint) nui_invalidate(document->ui, 0);
    if (layout && (status = arrange_document(document)) != NUI_OK) return status;
    if (scope && (status = update_scope(document)) != NUI_OK) return status;
    for (uint32_t i = 1; i <= document->count; i++) {
        component *node = &document->nodes[i];
        if (node->props.focus) {
            status = nui_focus_control(document->ui, node->control);
            if (status != NUI_OK) return status;
        }
        if (node->props.scroll) {
            status = nui_scroll_to(document->ui, node->control, (float)node->props.scroll_at);
            if (status != NUI_OK) return status;
        }
    }
    diagnostic_counts(document);
    return NUI_OK;
}

static nui_status open_document(nui_document **out)
{
    nui_document *document = calloc(1, sizeof(*document));
    if (!document) return NUI_NOMEM;
    nui_status status = nui_create(NUI_ABI_VERSION, &document->ui);
    if (status == NUI_OK) status = nui_set_tokens(document->ui, nui_crimson_tokens());
    if (status == NUI_OK) {
        document->runtime = nopen_embed_create(NULL);
        if (!document->runtime) status = NUI_NOMEM;
    }
    if (status == NUI_OK) {
        nui_document_step_limit(document, STEP_LIMIT);
        if (!nopen_embed_allow_policy(document->runtime, "ne", "ekran", 1) ||
            !nopen_embed_register_native(document->runtime, "nopen.ui.tree", &module, document))
            status = NUI_RUNTIME_ERROR;
    }
    *out = document;
    return status;
}

static nui_status finish_open(nui_document *document, bool loaded, nui_status status,
                              nui_document **out, char *diagnostic, uint32_t capacity)
{
    if (status == NUI_OK) status = loaded ? evaluate(document, 0) : NUI_RUNTIME_ERROR;
    if (status == NUI_RUNTIME_ERROR && document->runtime && !document->error[0]) {
        snprintf(document->error, sizeof(document->error), "%s", diagnostic_code(document->runtime));
    }
    if (status != NUI_OK) {
        if (capacity) snprintf(diagnostic, capacity, "NopenUI (%u): %s", status,
                               document ? document->error : "");
        nui_document_close(document);
        return status;
    }
    *out = document;
    return NUI_OK;
}

nui_status nui_document_open(const char *app_path, const char *library_path, nui_document **out,
                             char *diagnostic, uint32_t capacity)
{
    if (!app_path || !library_path || !out || (capacity && !diagnostic)) return NUI_INVALID;
    nui_document *document = NULL;
    nui_status status = open_document(&document);
    bool loaded = status == NUI_OK && nopen_embed_add_lib_file(document->runtime, library_path) &&
                  nopen_embed_load_app_file(document->runtime, app_path);
    return finish_open(document, loaded, status, out, diagnostic, capacity);
}

nui_status nui_document_open_memory(nui_document_package app, const nui_document_package *libraries,
                                    size_t count, nui_document **out, char *diagnostic, uint32_t capacity)
{
    return nui_document_open_hosted(app, libraries, count, NULL, NULL, out, diagnostic, capacity);
}

nui_status nui_document_open_hosted(nui_document_package app, const nui_document_package *libraries,
                                    size_t count, nui_document_host configure, void *context,
                                    nui_document **out, char *diagnostic, uint32_t capacity)
{
    if (!app.bytes || !app.length || (count && !libraries) || !out || (capacity && !diagnostic))
        return NUI_INVALID;
    nui_document *document = NULL;
    nui_status status = open_document(&document);
    if (status == NUI_OK && configure && !configure(document->runtime, context))
        status = NUI_RUNTIME_ERROR;
    bool loaded = status == NUI_OK;
    for (size_t i = 0; i < count && loaded; i++) {
        loaded = libraries[i].bytes && libraries[i].length &&
            nopen_embed_add_lib_bytes(document->runtime, libraries[i].bytes, libraries[i].length);
    }
    if (loaded) loaded = nopen_embed_load_app_bytes(document->runtime, app.bytes, app.length);
    return finish_open(document, loaded, status, out, diagnostic, capacity);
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

static nui_status dismiss(nui_document *document, uint32_t id)
{
    component *node = &document->nodes[id];
    node->props.visible = 0;
    node->toast_pending = false;
    node->toast_until = 0;
    nui_status status = nui_set_visible(document->ui, node->control, 0);
    if (status == NUI_OK && node->backdrop)
        status = nui_set_visible(document->ui, node->backdrop, 0);
    if (status == NUI_OK && node->backdrop) status = update_scope(document);
    return status;
}

uint32_t nui_document_animate(nui_document *document, uint64_t now)
{
    if (!document) return 0;
    uint32_t active = nui_animate(document->ui, now);
    const uint64_t clock = document->ui->now;
    for (uint32_t i = 1; i <= document->count; i++) {
        component *node = &document->nodes[i];
        if (node->toast_pending) {
            node->toast_pending = false;
            node->toast_until = clock > UINT64_MAX - TOAST_MS ? UINT64_MAX : clock + TOAST_MS;
        }
        if (!node->toast_until) continue;
        if (clock >= node->toast_until) dismiss(document, i);
    }
    return active;
}

uint32_t nui_document_wake_ms(const nui_document *document)
{
    uint64_t delay = UINT32_MAX;
    if (!document) return (uint32_t)delay;
    for (uint32_t i = 1; i <= document->count; i++) {
        const component *node = &document->nodes[i];
        if (node->toast_pending) return 0;
        if (node->toast_until)
            delay = node->toast_until <= document->ui->now ? 0 :
                    delay < node->toast_until - document->ui->now ? delay : node->toast_until - document->ui->now;
    }
    return (uint32_t)delay;
}

static nui_status choose_popup(nui_document *document, uint32_t id)
{
    const uint32_t previous = document->select;
    if (previous == id) return NUI_OK;
    nui_status status = NUI_OK;
    if (previous) status = nui_set_visible(document->ui, document->nodes[previous].popup, 0);
    document->select = id;
    if (status == NUI_OK && id) status = arrange_popup(document, id);
    if (status == NUI_OK && id) status = nui_set_visible(document->ui, document->nodes[id].popup, 1);
    if (status == NUI_OK) status = update_scope(document);
    if (status == NUI_OK && id) status = nui_focus_control(document->ui, document->nodes[id].row[0]);
    if (status == NUI_OK && previous && !id)
        status = nui_focus_control(document->ui, document->nodes[previous].control);
    return status;
}

static bool point_in(nui_document *document, nui_handle handle, const nui_input *input)
{
    nui_rect bounds;
    if (nui_bounds(document->ui, handle, &bounds) != NUI_OK) return false;
    float x = input->x / document->ui->scale, y = input->y / document->ui->scale;
    return x >= bounds.x && y >= bounds.y && x < bounds.x + bounds.width && y < bounds.y + bounds.height;
}

static int32_t input_value(nui_document *document, const component *node)
{
    float value = 0;
    nui_get_value(document->ui, node->control, &value);
    const int32_t *option = node->props.option;
    if (node->props.kind == SLIDER)
        return option[MINIMUM] + (int32_t)lroundf(value * (option[MAXIMUM] - option[MINIMUM]));
    return (int32_t)lroundf(value);
}

static nui_status run_event(nui_document *document, uint32_t id, uint32_t change, bool scalar, int32_t value)
{
    component *node = &document->nodes[id];
    if (!(node->props.events & (1u << change))) {
        if (!scalar || node->props.value == value) return NUI_OK;
        node->props.value = value;
        if (node->props.kind == SELECT) return update_label(document, node, &node->props);
        return node->props.kind == TABS ? sync_forms(document) : NUI_OK;
    }
    document->input_override = scalar;
    document->input_node = id;
    document->input_value = value;
    document->diagnostic.component = id;
    document->diagnostic.event = change + NUI_DOCUMENT_CLICK;
    const uint32_t event = id <= 96u ? (change == 2u ? 257u + id : id * 2u + change) :
                                      1024u + id * 4u + change;
    nui_status status = evaluate(document, event);
    document->input_override = false;
    if (status != NUI_OK && scalar) update_value(document, node, &node->props);
    return status;
}

static bool visible_control(const nui_context *ui, nui_handle handle)
{
    for (uint32_t slot = nui_slot(ui, handle); slot; slot = ui->nodes[slot].parent)
        if (ui->nodes[slot].modern.flags & (NUI_HIDDEN | NUI_DISABLED)) return false;
    return true;
}

static void wipe_text(char *text, size_t length)
{
    volatile char *secret = text;
    while (length--) *secret++ = 0;
}

static nui_status input_action(nui_document *document, uint32_t id)
{
    component *action = &document->nodes[id];
    if (action->props.kind == REVEAL && document->mask_passwords) return NUI_OK;
    component *field = &document->nodes[action->props.parent];
    nui_context *ui = document->ui;
    nui_status status = nui_focus_control(ui, field->control);
    if (status != NUI_OK) return status;
    if (action->props.kind == REVEAL) {
        const uint32_t slot = nui_slot(ui, field->control);
        nui_appearance appearance = ui->nodes[slot].modern;
        field->revealed = !field->revealed;
        appearance.flags ^= NUI_MASK_TEXT;
        status = nui_set_appearance(ui, field->control, &appearance);
        if (status == NUI_OK)
            status = nui_set_icon_v1(ui, action->control, field->revealed ? NUI_PATH_ICON_EYE_OFF : NUI_PATH_ICON_EYE);
        return status;
    }
    if (!document->clipboard) return NUI_OK;
    char text[NUI_TEXT_LIMIT];
    const size_t bytes = document->clipboard(document->clipboard_context, text, sizeof(text));
    status = bytes && bytes <= sizeof(text) ? nui_document_input(document, &(nui_input){
        .action = NUI_TEXT_COMMIT, .text = text, .text_bytes = (uint32_t)bytes
    }) : NUI_OK;
    wipe_text(text, sizeof(text));
    return status;
}

static nui_status dispatch_document_input(nui_document *document, const nui_input *input)
{
    if (!document || !input) return NUI_INVALID;
    document->error[0] = 0;
    if (input->action == NUI_KEY_DOWN && input->key == NUI_KEY_ESCAPE) {
        if (document->select) return choose_popup(document, 0);
        uint32_t modal = document->modal;
        if (!modal) return NUI_OK;
        if (document->nodes[modal].props.kind == CONFIRM) {
            for (uint32_t i = modal + 1; i <= document->count; i++) {
                const description *button = &document->nodes[i].props;
                if (button->kind == BUTTON && button->parent > modal &&
                    document->nodes[button->parent].props.parent == modal &&
                    !strcmp(button->label, "İptal") && (button->events & 1))
                    return run_event(document, i, 0, false, 0);
            }
        }
        return dismiss(document, modal);
    }
    if (document->select && input->action == NUI_POINTER_DOWN &&
        !point_in(document, document->nodes[document->select].popup, input))
        return choose_popup(document, 0);
    nui_status status = nui_dispatch(document->ui, input);
    if (status != NUI_OK) return status;
    nui_event event;
    while (nui_poll(document->ui, &event) == NUI_OK) {
        if (event.kind != NUI_CLICK && event.kind != NUI_CHANGED &&
            event.kind != NUI_VALUE_CHANGED && event.kind != NUI_SUBMIT) continue;
        uint32_t selection = document->select;
        if (selection && event.kind == NUI_CLICK) {
            const component *list = &document->nodes[selection];
            for (uint32_t j = 0; j < list->row_count; j++)
                if (list->row[j] == event.source) {
                    status = choose_popup(document, 0);
                    if (status == NUI_OK) status = run_event(document, selection, 1, true, (int32_t)j + 1);
                    if (status != NUI_OK) return status;
                    break;
                }
        }
        for (uint32_t i = 1; i <= document->count; i++) {
            const component *node = &document->nodes[i];
            if (node->control != event.source) continue;
            if (event.kind == NUI_CLICK && (node->props.kind == PASTE || node->props.kind == REVEAL)) {
                status = input_action(document, i);
                if (status != NUI_OK) return status;
                break;
            }
            if (node->props.kind == SELECT && event.kind == NUI_CLICK && node->row_count)
                status = choose_popup(document, i);
            uint32_t change = event.kind == NUI_SUBMIT ? 2u : event.kind != NUI_CLICK;
            bool scalar = event.kind == NUI_VALUE_CHANGED && scalar_control(node->props.kind);
            if (status == NUI_OK)
                status = run_event(document, i, change, scalar, scalar ? input_value(document, node) : 0);
            if (status != NUI_OK) return status;
            break;
        }
    }
    return NUI_OK;
}

const char *nui_document_error(const nui_document *document) { return document ? document->error : ""; }


bool nui_document_last_diagnostic(const nui_document *document, nui_document_diagnostic *out)
{
    if (!document || !out || !document->diagnostic.code) return false;
    *out = document->diagnostic;
    return true;
}

nui_status nui_document_step_limit(nui_document *document, uint64_t limit)
{
    if (!document || !document->runtime) return NUI_INVALID;
    document->step_limit = limit ? limit : STEP_LIMIT;
    nopen_embed_set_limits(document->runtime, document->step_limit, 4u * 1024u * 1024u, 64);
    return NUI_OK;
}


nui_status nui_document_input(nui_document *document, const nui_input *input)
{
    if (!document || !input) return NUI_INVALID;
    nui_context *ui = document->ui;
    const nui_handle focus = nui_focused(ui);
    const uint32_t slot = nui_slot(ui, focus);
    const bool editing = slot && ui->nodes[slot].kind == NUI_TEXTBOX &&
        (input->action == NUI_TEXT_COMMIT || input->action == NUI_KEY_DOWN);
    char old[NUI_TEXT_LIMIT + 1];
    uint32_t bytes = 0, caret = 0, anchor = 0;
    if (editing) {
        const nui_node *node = &ui->nodes[slot];
        bytes = node->bytes;
        caret = node->caret;
        anchor = node->anchor;
        memcpy(old, node->text, bytes + 1);
    }
    nui_status status = dispatch_document_input(document, input);
    if (editing && status != NUI_OK && nui_slot(ui, focus)) {
        nui_set_text(ui, focus, old, bytes);
        ui->nodes[slot].caret = caret;
        ui->nodes[slot].anchor = anchor;
    }
    if (editing) wipe_text(old, sizeof(old));
    return status;
}

void nui_document_set_clipboard(nui_document *document, nui_document_clipboard reader, void *context)
{
    if (!document) return;
    document->clipboard = reader;
    document->clipboard_context = context;
}

nui_status nui_document_keep_passwords_masked(nui_document *document)
{
    if (!document) return NUI_INVALID;
    document->mask_passwords = true;
    nui_context *ui = document->ui;
    for (uint32_t i = 1; i <= document->count; ++i) {
        component *node = &document->nodes[i];
        if (node->props.kind != PASSWORD && node->props.kind != REVEAL) continue;
        const uint32_t slot = nui_slot(ui, node->control);
        nui_appearance appearance = ui->nodes[slot].modern;
        appearance.flags |= node->props.kind == PASSWORD ? NUI_MASK_TEXT : NUI_DISABLED;
        nui_status status = nui_set_appearance(ui, node->control, &appearance);
        if (status != NUI_OK) return status;
        node->revealed = false;
        if (node->props.kind == REVEAL) {
            status = nui_set_icon_v1(ui, node->control, NUI_PATH_ICON_EYE);
            if (status != NUI_OK) return status;
        }
    }
    return NUI_OK;
}

size_t nui_document_controls(nui_document *document, nui_document_control *out, size_t capacity)
{
    if (!document || (!out && capacity)) return 0;
    nui_context *ui = document->ui;
    size_t size = 0;
    uint16_t index[NODE_LIMIT + 1] = {0};
    for (uint32_t i = 1; i <= document->count; i++) {
        const component *node = &document->nodes[i];
        const description *props = &node->props;
        const description *parent = &document->nodes[props->parent].props;
        const bool tab = parent->kind == TABS && props->kind == BUTTON;
        const bool selected = tab && index[props->parent] == parent->value;
        if (tab) index[props->parent]++;
        if (!visible_control(ui, node->control)) continue;
        const bool control = text_entry(props->kind) || props->kind == BUTTON ||
                             field_action(props->kind) || props->kind == TEXT;
        if (!control) continue;
        const bool focused = node->control == nui_focused(ui);
        const uint32_t slot = nui_slot(ui, node->control);
        nui_rect bounds;
        if (!slot || nui_bounds(ui, node->control, &bounds) != NUI_OK) continue;
        bounds = ui->nodes[slot].clip;
        if (!bounds.width || !bounds.height) continue;
        if (size == capacity) break;
        nui_document_control *item = &out[size++];
        *item = (nui_document_control){.id=i, .kind=tab ? NUI_TABS : ui->nodes[slot].kind,
            .selected=selected, .focused=focused, .ime=text_entry(props->kind) ? (uint32_t)props->value : 0,
            .password=props->kind == PASSWORD, .bounds=bounds};
        const char *name = props->title[0] ? props->title : props->label;
        if (props->kind == REVEAL && document->nodes[props->parent].revealed) name = "Parolayı gizle";
        size_t count = strlen(name);
        if (count > NUI_ACCESS_LABEL_LIMIT)
            {
            count = NUI_ACCESS_LABEL_LIMIT;
            while (((unsigned char)name[count] & 0xc0u) == 0x80u) count--;
        }
        memcpy(item->name, name, count);
    }
    return size;
}

nui_status nui_document_activate(nui_document *document, uint32_t id)
{
    if (!document || !id || id > document->count) return NUI_INVALID;
    const component *node = &document->nodes[id];
    if (!visible_control(document->ui, node->control)) return NUI_INVALID;
    nui_status status = nui_focus_control(document->ui, node->control);
    if (status == NUI_OK && !text_entry(node->props.kind))
        status = nui_document_input(document, &(nui_input){.action=NUI_KEY_DOWN, .key=NUI_KEY_ENTER});
    return status;
}

uint32_t nui_document_focused_field(const nui_document *document, bool *password, uint32_t *ime)
{
    if (!document) return 0;
    const nui_handle focus = nui_focused(document->ui);
    for (uint32_t i = 1; focus && i <= document->count; i++) {
        const component *node = &document->nodes[i];
        if (node->control != focus || !text_entry(node->props.kind)) continue;
        if (password) *password = node->props.kind == PASSWORD;
        if (ime) *ime = (uint32_t)node->props.value;
        return i;
    }
    return 0;
}

nui_status nui_document_field_text(const nui_document *document, uint32_t field, char *text,
                                   uint32_t capacity, uint32_t *bytes, uint32_t *anchor, uint32_t *caret)
{
    if (!field || field != nui_document_focused_field(document, NULL, NULL) || !anchor || !caret)
        return NUI_INVALID;
    const nui_handle handle = document->nodes[field].control;
    const nui_node *node = &document->ui->nodes[nui_slot(document->ui, handle)];
    *anchor = node->anchor;
    *caret = node->caret;
    return nui_get_text(document->ui, handle, text, capacity, bytes);
}

nui_status nui_document_edit(nui_document *document, uint32_t field, const char *text,
                             uint32_t bytes, uint32_t anchor, uint32_t caret)
{
    if (!field || field != nui_document_focused_field(document, NULL, NULL) ||
        bytes > NUI_TEXT_LIMIT || anchor > bytes || caret > bytes || !nui_utf8_line(text, bytes) ||
        (anchor < bytes && ((unsigned char)text[anchor] & 0xc0u) == 0x80u) ||
        (caret < bytes && ((unsigned char)text[caret] & 0xc0u) == 0x80u)) return NUI_INVALID;
    nui_context *ui = document->ui;
    nui_node *node = &ui->nodes[nui_slot(ui, document->nodes[field].control)];
    if (node->bytes != bytes || (bytes && memcmp(node->text, text, bytes))) {
        uint32_t before_caret = node->caret, before_anchor = node->anchor;
        node->anchor = 0;
        node->caret = node->bytes;
        const nui_status status = nui_document_input(document, &(nui_input){
            .action=NUI_TEXT_COMMIT, .text=text, .text_bytes=bytes});
        if (status != NUI_OK) {
            node->anchor = before_anchor;
            node->caret = before_caret;
            return status;
        }
    }
    if (node->anchor != anchor || node->caret != caret) {
        node->anchor = anchor <= node->bytes ? anchor : node->bytes;
        node->caret = caret <= node->bytes ? caret : node->bytes;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}
