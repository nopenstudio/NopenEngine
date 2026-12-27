#include "internal.h"
#include "utf8.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static atomic_uint_fast64_t next_identity = 1;

uint32_t nui_abi_version(void) { return NUI_ABI_VERSION; }

nui_status nui_create(uint32_t requested_abi, nui_context **out)
{
    if (!out || requested_abi != NUI_ABI_VERSION)
        return NUI_INVALID;
    nui_context *ui = calloc(1, sizeof(*ui));
    if (!ui)
        return NUI_NOMEM;
    ui->scale = 1.0f;
    ui->revision = 1;
    *out = ui;
    return NUI_OK;
}

void nui_destroy(nui_context *ui)
{
    if (!ui)
        return;
    for (uint32_t index = 1; index < NUI_SLOTS; ++index)
        free(ui->nodes[index].text);
    free(ui);
}

uint32_t nui_slot(const nui_context *ui, nui_handle handle)
{
    uint32_t index = handle % NUI_SLOTS;
    return ui && index && ui->nodes[index].id == handle ? index : 0;
}

int nui_interactive(const nui_node *node)
{
    return !(node->modern.flags & NUI_DISABLED) &&
           (node->kind == NUI_BUTTON || node->kind == NUI_TEXTBOX ||
            node->kind == NUI_SWITCH || node->kind == NUI_SLIDER);
}

int nui_container(nui_kind kind)
{
    return (kind >= NUI_PANEL && kind <= NUI_GRID) || kind == NUI_TABS ||
           kind == NUI_SCROLLVIEW || kind == NUI_CARD || kind == NUI_FLEX || kind == NUI_SPLIT;
}

int nui_textual(nui_kind kind)
{
    return kind == NUI_TEXT || kind == NUI_BUTTON || kind == NUI_TEXTBOX || kind == NUI_BADGE;
}

void nui_invalidate(nui_context *ui, uint32_t layout)
{
    ui->layout_dirty |= layout;
    ++ui->revision;
}

uint64_t nui_revision(const nui_context *ui) { return ui ? ui->revision : 0; }

nui_status nui_node_create(nui_context *ui, nui_kind kind, nui_handle *out)
{
    if (!ui || !out || kind < NUI_PANEL || kind > NUI_SPLIT)
        return NUI_INVALID;
    for (uint32_t slot = 1; slot < NUI_SLOTS; ++slot) {
        if (ui->nodes[slot].id)
            continue;
        uint_fast64_t id = atomic_load_explicit(&next_identity, memory_order_relaxed);
        do {
            if (id > INT64_MAX / NUI_SLOTS)
                return NUI_LIMIT;
        } while (!atomic_compare_exchange_weak_explicit(&next_identity, &id, id + 1,
                                                        memory_order_relaxed, memory_order_relaxed));
        nui_node *node = &ui->nodes[slot];
        node->id = id * NUI_SLOTS + slot;
        node->kind = kind;
        node->layout.rows = node->layout.columns = 1;
        *out = node->id;
        return NUI_OK;
    }
    return NUI_LIMIT;
}

static void destroy_tree(nui_context *ui, uint32_t index)
{
    nui_node *node = &ui->nodes[index];
    while (node->first) {
        uint32_t child = node->first;
        node->first = ui->nodes[child].next;
        destroy_tree(ui, child);
    }
    if (ui->focus == index) {
        ui->focus = 0;
        ui->preedit_bytes = 0;
    }
    if (ui->hover == index)
        ui->hover = 0;
    if (ui->capture == index)
        ui->capture = 0;
    if (ui->drag_scroll == index)
        ui->drag_scroll = ui->drag_started = 0;
    free(node->text);
    *node = (nui_node){0};
}

nui_status nui_node_destroy(nui_context *ui, nui_handle handle)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    nui_node *node = &ui->nodes[index];
    if (node->parent) {
        nui_node *parent = &ui->nodes[node->parent];
        --parent->child_count;
        if (parent->kind == NUI_TABS && parent->value >= parent->child_count)
            parent->value = parent->child_count ? (float)(parent->child_count - 1) : 0;
        if (node->prev)
            ui->nodes[node->prev].next = node->next;
        else
            parent->first = node->next;
        if (node->next)
            ui->nodes[node->next].prev = node->prev;
        else
            parent->last = node->prev;
    }
    if (ui->root == index)
        ui->root = 0;
    destroy_tree(ui, index);
    nui_invalidate(ui, 1);
    return NUI_OK;
}

nui_status nui_set_root(nui_context *ui, nui_handle handle)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    if (ui->nodes[index].parent || (ui->root && ui->root != index))
        return NUI_INVALID;
    if (!ui->root) {
        ui->root = index;
        nui_invalidate(ui, 1);
    }
    return NUI_OK;
}

static uint32_t tree_depth(const nui_context *ui, uint32_t index)
{
    uint32_t max_child = 0;
    for (uint32_t child = ui->nodes[index].first; child; child = ui->nodes[child].next) {
        uint32_t depth = tree_depth(ui, child);
        if (depth > max_child)
            max_child = depth;
    }
    return max_child + 1;
}

nui_status nui_append(nui_context *ui, nui_handle parent_handle, nui_handle child_handle)
{
    uint32_t p = nui_slot(ui, parent_handle), c = nui_slot(ui, child_handle);
    if (!p || !c)
        return NUI_INVALID_HANDLE;
    nui_node *parent = &ui->nodes[p], *child = &ui->nodes[c];
    if (!nui_container(parent->kind) || child->parent || ui->root == c)
        return NUI_INVALID;
    if ((parent->kind == NUI_TABS && child->kind != NUI_BUTTON) ||
        (parent->kind == NUI_SPLIT && parent->child_count >= 2))
        return NUI_INVALID;
    if (parent->kind == NUI_GRID &&
        (child->layout.row >= parent->layout.rows || child->layout.column >= parent->layout.columns))
        return NUI_INVALID;
    uint32_t ancestors = 0;
    for (uint32_t ix = p; ix; ix = ui->nodes[ix].parent) {
        if (ix == c)
            return NUI_INVALID;
        ++ancestors;
    }
    if (ancestors + tree_depth(ui, c) > NUI_DEPTH)
        return NUI_LIMIT;
    child->parent = p;
    child->prev = parent->last;
    if (parent->last)
        ui->nodes[parent->last].next = c;
    else
        parent->first = c;
    parent->last = c;
    ++parent->child_count;
    nui_invalidate(ui, 1);
    return NUI_OK;
}

static int valid_dimension(float value)
{
    return isfinite(value) && value >= 0.0f && value <= NUI_DIMENSION_LIMIT;
}

nui_status nui_set_layout(nui_context *ui, nui_handle handle, const nui_layout_options *value)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    if (!value || !valid_dimension(value->width) || !valid_dimension(value->height) ||
        !valid_dimension(value->padding) || !valid_dimension(value->gap) ||
        !valid_dimension(value->grow) || value->direction > NUI_HORIZONTAL ||
        value->rows > NUI_TRACKS || value->columns > NUI_TRACKS ||
        value->row >= NUI_TRACKS || value->column >= NUI_TRACKS)
        return NUI_INVALID;
    nui_layout_options next = *value;
    if (!next.rows)
        next.rows = 1;
    if (!next.columns)
        next.columns = 1;
    nui_node *node = &ui->nodes[index], *parent = &ui->nodes[node->parent];
    if (parent->kind == NUI_GRID &&
        (next.row >= parent->layout.rows || next.column >= parent->layout.columns))
        return NUI_INVALID;
    if (node->kind == NUI_GRID)
        for (uint32_t child = node->first; child; child = ui->nodes[child].next)
            if (ui->nodes[child].layout.row >= next.rows || ui->nodes[child].layout.column >= next.columns)
                return NUI_INVALID;
    const nui_layout_options *old = &node->layout;
    if (old->width != next.width || old->height != next.height || old->padding != next.padding ||
        old->gap != next.gap || old->grow != next.grow || old->direction != next.direction ||
        old->rows != next.rows || old->columns != next.columns || old->row != next.row ||
        old->column != next.column) {
        node->layout = next;
        nui_invalidate(ui, 1);
    }
    return NUI_OK;
}

nui_status nui_set_style(nui_context *ui, nui_handle handle, const nui_style *style)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    if (!style || (style->mask & ~NUI_STYLE_ALL))
        return NUI_INVALID;
    nui_style value = {.mask = style->mask};
    if (value.mask & NUI_STYLE_BACKGROUND)
        value.background = style->background;
    if (value.mask & NUI_STYLE_FOREGROUND)
        value.foreground = style->foreground;
    if (value.mask & NUI_STYLE_BORDER)
        value.border = style->border;
    if (value.mask & NUI_STYLE_BORDER_WIDTH)
        value.border_width = style->border_width;
    if (value.mask & NUI_STYLE_RADIUS)
        value.radius = style->radius;
    if (value.mask & NUI_STYLE_FONT_SIZE)
        value.font_size = style->font_size;
    if (!valid_dimension(value.border_width) || !valid_dimension(value.radius) ||
        ((value.mask & NUI_STYLE_FONT_SIZE) &&
         (!isfinite(value.font_size) || value.font_size < 8 || value.font_size > 80)))
        return NUI_INVALID;
    nui_style *old = &ui->nodes[index].style;
    if (old->mask != value.mask || old->background != value.background ||
        old->foreground != value.foreground || old->border != value.border ||
        old->border_width != value.border_width || old->radius != value.radius ||
        old->font_size != value.font_size) {
        *old = value;
        nui_invalidate(ui, 1);
    }
    return NUI_OK;
}

nui_status nui_set_text(nui_context *ui, nui_handle handle, const char *text, uint32_t bytes)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    nui_node *node = &ui->nodes[index];
    if (!nui_textual(node->kind))
        return NUI_INVALID;
    if (bytes > NUI_TEXT_LIMIT)
        return NUI_LIMIT;
    if (!nui_utf8_line(text, bytes))
        return NUI_INVALID;
    if (node->bytes == bytes && (!bytes || !memcmp(text, node->text, bytes)))
        return NUI_OK;
    char *copy = NULL;
    if (bytes) {
        copy = malloc(bytes + 1);
        if (!copy)
            return NUI_NOMEM;
        memcpy(copy, text, bytes);
        copy[bytes] = 0;
    }
    free(node->text);
    node->text = copy;
    node->bytes = node->caret = node->anchor = bytes;
    if (ui->focus == index)
        ui->preedit_bytes = 0;
    nui_invalidate(ui, 1);
    return NUI_OK;
}

nui_status nui_get_text(nui_context *ui, nui_handle handle, char *buffer,
                        uint32_t capacity, uint32_t *bytes)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    const nui_node *node = &ui->nodes[index];
    if (!nui_textual(node->kind) || !bytes || (!buffer && capacity))
        return NUI_INVALID;
    *bytes = node->bytes;
    if (capacity <= node->bytes)
        return NUI_SMALL_BUFFER;
    if (node->bytes)
        memcpy(buffer, node->text, node->bytes);
    buffer[node->bytes] = 0;
    return NUI_OK;
}

nui_status nui_set_theme(nui_context *ui, nui_theme theme)
{
    if (!ui || theme > NUI_LIGHT)
        return NUI_INVALID;
    if (ui->theme != theme) {
        ui->theme = theme;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

nui_theme nui_get_theme(const nui_context *ui) { return ui ? ui->theme : NUI_DARK; }

void nui_set_text_metrics(nui_context *ui, nui_text_metrics measure, void *user)
{
    if (ui && (ui->measure != measure || ui->metrics_user != user)) {
        ui->measure = measure;
        ui->metrics_user = user;
        nui_invalidate(ui, 1);
    }
}

nui_status nui_resize(nui_context *ui, uint32_t width, uint32_t height, float scale)
{
    if (!ui || width > NUI_DIMENSION_LIMIT || height > NUI_DIMENSION_LIMIT ||
        !isfinite(scale) || scale < 0.5f || scale > 4.0f)
        return NUI_INVALID;
    float logical_width = width / scale, logical_height = height / scale;
    if (ui->scale != scale || ui->width != logical_width || ui->height != logical_height) {
        ui->scale = scale;
        ui->width = logical_width;
        ui->height = logical_height;
        nui_invalidate(ui, 1);
    }
    return NUI_OK;
}

nui_status nui_bounds(nui_context *ui, nui_handle handle, nui_rect *out)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    if (!out)
        return NUI_INVALID;
    nui_update_layout(ui);
    *out = ui->nodes[index].bounds;
    return NUI_OK;
}

nui_view_policy nui_viewport(nui_view_policy preferred, float logical_width)
{
    if (preferred >= NUI_VIEW_PC && preferred <= NUI_VIEW_PHONE)
        return preferred;
    if (logical_width >= 840)
        return NUI_VIEW_PC;
    return logical_width >= 540 ? NUI_VIEW_TABLET : NUI_VIEW_PHONE;
}

nui_status nui_set_access_label(nui_context *ui, nui_handle handle, const char *text, uint32_t bytes)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    if (bytes > NUI_ACCESS_LABEL_LIMIT)
        return NUI_LIMIT;
    if (!nui_utf8_line(text, bytes))
        return NUI_INVALID;
    nui_node *node = &ui->nodes[index];
    if (bytes)
        memcpy(node->label, text, bytes);
    node->label[bytes] = 0;
    node->label_bytes = bytes;
    return NUI_OK;
}

nui_status nui_get_access_label(const nui_context *ui, nui_handle handle, char *buffer, uint32_t capacity,
                                uint32_t *bytes)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    if (!bytes || (!buffer && capacity))
        return NUI_INVALID;
    const nui_node *node = &ui->nodes[index];
    *bytes = node->label_bytes;
    if (capacity <= node->label_bytes)
        return NUI_SMALL_BUFFER;
    memcpy(buffer, node->label, node->label_bytes + 1);
    return NUI_OK;
}

nui_status nui_get_selection(const nui_context *ui, nui_handle handle, uint32_t *start, uint32_t *end)
{
    uint32_t index = nui_slot(ui, handle);
    if (!index)
        return NUI_INVALID_HANDLE;
    const nui_node *node = &ui->nodes[index];
    if (!start || !end || node->kind != NUI_TEXTBOX)
        return NUI_INVALID;
    *start = node->caret < node->anchor ? node->caret : node->anchor;
    *end = node->caret > node->anchor ? node->caret : node->anchor;
    return NUI_OK;
}
