#include "internal.h"
#include "utf8.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

void nui_event_push(nui_context *ui, nui_event_kind kind, uint32_t source)
{
    uint32_t index = (ui->event_read + ui->event_count) % NUI_EVENTS;
    ui->events[index] = (nui_event){kind, ui->nodes[source].id};
    ++ui->event_count;
}

nui_status nui_poll(nui_context *ui, nui_event *out)
{
    if (!ui || !out)
        return NUI_INVALID;
    while (ui->event_count) {
        nui_event event = ui->events[ui->event_read];
        ui->event_read = (ui->event_read + 1) % NUI_EVENTS;
        --ui->event_count;
        if (nui_slot(ui, event.source)) {
            *out = event;
            return NUI_OK;
        }
    }
    return NUI_EMPTY;
}

nui_handle nui_focused(const nui_context *ui) { return ui ? ui->nodes[ui->focus].id : 0; }

void nui_focus(nui_context *ui, uint32_t index)
{
    if (ui->focus == index)
        return;
    if (ui->focus)
        nui_event_push(ui, NUI_FOCUS_OUT, ui->focus);
    ui->focus = index;
    ui->caret_epoch = index ? ui->now + 1 : 0;
    ui->preedit_bytes = 0;
    if (index)
        nui_event_push(ui, NUI_FOCUS_IN, index);
    nui_invalidate(ui, 0);
}

uint32_t nui_scope_slot(const nui_context *ui)
{
    uint32_t scope = nui_slot(ui, ui->scope);
    return scope ? scope : ui->root;
}

static int in_scope(const nui_context *ui, uint32_t index, uint32_t scope)
{
    for (; index; index = ui->nodes[index].parent) {
        if (ui->nodes[index].modern.flags & (NUI_HIDDEN | NUI_DISABLED))
            return 0;
        if (index == scope)
            return 1;
    }
    return 0;
}

nui_status nui_focus_control(nui_context *ui, nui_handle handle)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!nui_interactive(&ui->nodes[slot]) || !in_scope(ui, slot, nui_scope_slot(ui)))
        return NUI_INVALID;
    if (ui->focus != slot && NUI_EVENTS - ui->event_count < 2)
        return NUI_LIMIT;
    nui_focus(ui, slot);
    return NUI_OK;
}

nui_status nui_input_scope(nui_context *ui, nui_handle handle)
{
    if (!ui)
        return NUI_INVALID;
    if (handle && !nui_slot(ui, handle))
        return NUI_INVALID_HANDLE;
    if (ui->scope == handle)
        return NUI_OK;
    uint32_t scope = handle ? nui_slot(ui, handle) : ui->root;
    if (ui->focus && !in_scope(ui, ui->focus, scope)) {
        if (ui->event_count == NUI_EVENTS)
            return NUI_LIMIT;
        nui_focus(ui, 0);
    }
    ui->scope = handle;
    ui->capture = ui->drag_scroll = ui->hover = 0;
    nui_invalidate(ui, 0);
    return NUI_OK;
}

static uint32_t hit(const nui_context *ui, uint32_t index, float x, float y)
{
    const nui_node *node = &ui->nodes[index];
    nui_rect box = node->clip;
    y -= nui_offset(node);
    if ((node->modern.flags & NUI_HIDDEN) || x < box.x || y < box.y || x >= box.x + box.width || y >= box.y + box.height)
        return 0;
    if ((node->modern.flags & NUI_ROUND_CLIP) || node->kind == NUI_SCROLLVIEW) {
        float dx = x - node->bounds.x, dy = y - node->bounds.y;
        float half_w = node->bounds.width / 2, half_h = node->bounds.height / 2;
        unsigned corner = dy < half_h ? (dx < half_w ? 0 : 1) : (dx < half_w ? 3 : 2);
        float radius = node->modern.version ? node->modern.corner[corner] : 10;
        radius = fminf(radius, fminf(half_w, half_h));
        float qx = fmaxf(0, fabsf(dx - half_w) - half_w + radius);
        float qy = fmaxf(0, fabsf(dy - half_h) - half_h + radius);
        if (qx*qx + qy*qy > radius*radius)
            return 0;
    }
    for (uint32_t child = node->paint_last; child; child = ui->nodes[child].paint_prev) {
        uint32_t match = hit(ui, child, x, y);
        if (match)
            return match;
    }
    return nui_interactive(node) ? index : 0;
}

static void place_caret(nui_context *ui, uint32_t index, float x, int select)
{
    nui_node *node = &ui->nodes[index];
    if (node->kind != NUI_TEXTBOX || ui->preedit_bytes)
        return;
    float font = nui_resolve_style(ui, index, 0).font_size;
    float target = x - node->bounds.x - 12;
    if (node->modern.flags & NUI_MASK_TEXT) {
        float step = ui->measure ? ui->measure(ui->metrics_user, "*", 1, font) : font * .6f;
        uint32_t offset = 0, count = 0;
        while (offset < node->caret) {
            nui_utf8_next(node->text, node->bytes, &offset);
            ++count;
        }
        target += fmaxf(0, step * count + 2 - fmaxf(0, node->bounds.width - 24));
        offset = 0;
        for (float edge = step / 2; edge < target && offset < node->bytes; edge += step)
            nui_utf8_next(node->text, node->bytes, &offset);
        if (node->caret != offset || (!select && node->anchor != offset)) {
            node->caret = offset;
            if (!select) node->anchor = offset;
            nui_invalidate(ui, 0);
        }
        return;
    }
    if (ui->measure && node->caret) {
        float prefix = ui->measure(ui->metrics_user, node->text, node->caret, font);
        target += fmaxf(0, prefix + 2 - fmaxf(0, node->bounds.width - 24));
    }
    uint32_t caret = 0, high = node->bytes;
    if (ui->measure) {
        while (caret < high) {
            uint32_t start = (caret + high) / 2;
            if (start && ((unsigned char)node->text[start] & 0xc0u) == 0x80u)
                start = nui_utf8_previous(node->text, start + 1);
            uint32_t end = start;
            nui_utf8_next(node->text, node->bytes, &end);
            float before = start ? ui->measure(ui->metrics_user, node->text, start, font) : 0;
            float after = ui->measure(ui->metrics_user, node->text, end, font);
            if (target <= (before + after) / 2)
                high = start;
            else
                caret = end;
        }
    } else {
        float edge = font * 0.3f;
        while (caret < high && edge < target) {
            nui_utf8_next(node->text, node->bytes, &caret);
            edge += font * 0.6f;
        }
    }
    if (node->caret != caret || (!select && node->anchor != caret)) {
        node->caret = caret;
        if (!select)
            node->anchor = caret;
        nui_invalidate(ui, 0);
    }
}

static nui_status activate(nui_context *ui, uint32_t slot)
{
    nui_node *node = &ui->nodes[slot];
    nui_node *parent = &ui->nodes[node->parent];
    if (node->kind == NUI_SWITCH)
        return nui_change_value(ui, slot, 1 - node->value);
    if (parent->kind == NUI_TABS) {
        uint32_t index = 0;
        for (uint32_t tab = parent->first; tab != slot; tab = ui->nodes[tab].next)
            ++index;
        return nui_change_value(ui, node->parent, (float)index);
    }
    if (ui->event_count == NUI_EVENTS)
        return NUI_LIMIT;
    nui_event_push(ui, NUI_CLICK, slot);
    return NUI_OK;
}

static nui_status position_slider(nui_context *ui, uint32_t slot, float x)
{
    const nui_rect box = ui->nodes[slot].bounds;
    float value = (x - box.x - 10) / fmaxf(1, box.width - 20);
    float step = ui->nodes[slot].slider_step;
    value = fmaxf(0, fminf(1, value));
    value = value == 1 ? 1 : fminf(1, step > 0 ? roundf(value / step) * step : roundf(value * 1000) / 1000);
    return nui_change_value(ui, slot, value);
}

static nui_status pointer_input(nui_context *ui, const nui_input *input)
{
    if (!isfinite(input->x) || !isfinite(input->y))
        return NUI_INVALID;
    float x = input->x / ui->scale, y = input->y / ui->scale;
    uint32_t index = hit(ui, nui_scope_slot(ui), x, y);
    if (input->action == NUI_POINTER_DOWN &&
        NUI_EVENTS - ui->event_count < (index && ui->nodes[index].kind == NUI_SLIDER ? 3u : 2u) &&
        (index != ui->focus || (index && ui->nodes[index].kind == NUI_SLIDER)))
        return NUI_LIMIT;
    if (ui->hover != index) {
        ui->hover = index;
        nui_invalidate(ui, 0);
    }
    if (input->action == NUI_POINTER_DOWN) {
        nui_focus(ui, index);
        if (index)
            place_caret(ui, index, x, 0);
        if (ui->capture != index) {
            ui->capture = index;
            nui_invalidate(ui, 0);
        }
        ui->drag_scroll = nui_scroll_target(ui, nui_scope_slot(ui), x, y);
        ui->drag_y = y;
        ui->drag_epoch = ui->now;
        ui->drag_velocity = 0;
        ui->drag_started = 0;
        if (index && ui->nodes[index].kind == NUI_SLIDER) {
            ui->drag_scroll = 0;
            return position_slider(ui, index, x);
        }
    } else if (input->action == NUI_POINTER_MOVE) {
        if (ui->drag_scroll && (ui->drag_started || fabsf(ui->drag_y - y) > 5)) {
            float delta = ui->drag_y - y;
            ui->drag_started = 1;
            ui->drag_velocity = delta / fmaxf(8, (float)(ui->now - ui->drag_epoch));
            ui->drag_epoch = ui->now;
            ui->drag_y = y;
            nui_scroll_impulse(ui, ui->drag_scroll, delta);
        } else if (ui->capture && ui->nodes[ui->capture].kind == NUI_SLIDER) {
            return position_slider(ui, ui->capture, x);
        } else if (ui->capture == ui->focus && ui->capture) {
            place_caret(ui, ui->capture, x, 1);
        }
    } else if (input->action == NUI_POINTER_UP) {
        uint32_t captured = ui->capture;
        if (captured) {
            ui->capture = 0;
            nui_invalidate(ui, 0);
        }
        int click = !ui->drag_started && captured && captured == index &&
                    (ui->nodes[index].kind == NUI_BUTTON || ui->nodes[index].kind == NUI_SWITCH);
        if (ui->drag_scroll && ui->drag_started && ui->now - ui->drag_epoch < 90)
            nui_scroll_impulse(ui, ui->drag_scroll, ui->drag_velocity * 90);
        ui->drag_scroll = ui->drag_started = 0;
        if (click) {
            if (ui->nodes[ui->nodes[index].parent].kind == NUI_TABS) nui_focus(ui, 0);
            return activate(ui, index);
        }
    }
    return NUI_OK;
}

static void focus_order(const nui_context *ui, uint32_t index, uint32_t *order, uint32_t *count)
{
    const nui_node *node = &ui->nodes[index];
    if ((node->modern.flags & NUI_HIDDEN) || node->clip.width <= 0 || node->clip.height <= 0)
        return;
    if (nui_interactive(node))
        order[(*count)++] = index;
    for (uint32_t child = node->first; child; child = ui->nodes[child].next)
        focus_order(ui, child, order, count);
}

static nui_status tab(nui_context *ui, uint32_t modifiers)
{
    uint32_t order[NUI_SLOTS], count = 0;
    focus_order(ui, nui_scope_slot(ui), order, &count);
    if (!count)
        return NUI_OK;
    uint32_t current = 0;
    while (current < count && order[current] != ui->focus)
        ++current;
    int previous = (modifiers & NUI_MOD_SHIFT) != 0;
    uint32_t next = previous ? (current ? current - 1 : count - 1) :
                               (current >= count - 1 ? 0 : current + 1);
    if (order[next] != ui->focus && NUI_EVENTS - ui->event_count < 2)
        return NUI_LIMIT;
    nui_focus(ui, order[next]);
    return NUI_OK;
}

static nui_status edit(nui_context *ui, uint32_t start, uint32_t end,
                       const char *text, uint32_t bytes)
{
    nui_node *node = &ui->nodes[ui->focus];
    uint32_t length = node->bytes - (end - start) + bytes;
    if (length > NUI_TEXT_LIMIT || ui->event_count == NUI_EVENTS)
        return NUI_LIMIT;
    char buffer[NUI_TEXT_LIMIT];
    if (start)
        memcpy(buffer, node->text, start);
    if (bytes)
        memcpy(buffer + start, text, bytes);
    if (end < node->bytes)
        memcpy(buffer + start + bytes, node->text + end, node->bytes - end);
    uint64_t revision = ui->revision;
    uint32_t old_caret = node->caret, old_anchor = node->anchor;
    nui_status result = nui_set_text(ui, node->id, buffer, length);
    if (result == NUI_OK) {
        node->caret = node->anchor = start + bytes;
        if (revision != ui->revision)
            nui_event_push(ui, NUI_CHANGED, ui->focus);
        else if (ui->preedit_bytes || old_caret != node->caret || old_anchor != node->anchor) {
            ui->preedit_bytes = 0;
            nui_invalidate(ui, 0);
        }
    }
    return result;
}

static nui_status keyboard(nui_context *ui, const nui_input *input)
{
    if (input->key == NUI_KEY_TAB)
        return tab(ui, input->modifiers);
    nui_node *node = &ui->nodes[ui->focus];
    if (ui->nodes[node->parent].kind == NUI_TABS &&
        (input->key == NUI_KEY_LEFT || input->key == NUI_KEY_RIGHT)) {
        const uint32_t parent = node->parent;
        const bool right = input->key == NUI_KEY_RIGHT;
        uint32_t target = ui->focus;
        do {
            target = right ? ui->nodes[target].next : ui->nodes[target].prev;
            if (!target) target = right ? ui->nodes[parent].first : ui->nodes[parent].last;
            if (target == ui->focus) return NUI_OK;
        } while (!in_scope(ui, target, nui_scope_slot(ui)));
        const nui_status status = nui_focus_control(ui, ui->nodes[target].id);
        return status == NUI_OK ? activate(ui, target) : status;
    }
    if (node->kind == NUI_SLIDER &&
        (input->key == NUI_KEY_LEFT || input->key == NUI_KEY_RIGHT ||
         input->key == NUI_KEY_HOME || input->key == NUI_KEY_END)) {
        float step = node->slider_step > 0 ? node->slider_step : .025f;
        if (input->key == NUI_KEY_LEFT) step = -step;
        float target = input->key == NUI_KEY_HOME ? 0 : input->key == NUI_KEY_END ? 1 : node->value + step;
        return nui_change_value(ui, ui->focus, fminf(1, fmaxf(0, target)));
    }
    if ((node->kind == NUI_BUTTON || node->kind == NUI_SWITCH) &&
        (input->key == NUI_KEY_ENTER || input->key == NUI_KEY_SPACE) &&
        !(input->modifiers & NUI_MOD_REPEAT))
        return activate(ui, ui->focus);
    if (node->kind != NUI_TEXTBOX || ui->preedit_bytes)
        return NUI_OK;
    if (input->key == NUI_KEY_ENTER && !(input->modifiers & NUI_MOD_REPEAT)) {
        if (ui->event_count == NUI_EVENTS) return NUI_LIMIT;
        nui_event_push(ui, NUI_SUBMIT, ui->focus);
        return NUI_OK;
    }
    ui->caret_epoch = ui->now + 1;
    uint32_t caret = node->caret, next = caret;
    uint32_t start = caret < node->anchor ? caret : node->anchor;
    uint32_t end = caret > node->anchor ? caret : node->anchor;
    int select = (input->modifiers & NUI_MOD_SHIFT) != 0;
    if (input->key == NUI_KEY_SELECT_ALL) {
        if (node->anchor || caret != node->bytes) {
            node->anchor = 0;
            node->caret = node->bytes;
            nui_invalidate(ui, 0);
        }
        return NUI_OK;
    }
    if ((input->key == NUI_KEY_BACKSPACE || input->key == NUI_KEY_DELETE) && start != end)
        return edit(ui, start, end, NULL, 0);
    if (input->key == NUI_KEY_LEFT)
        next = !select && start != end ? start : nui_utf8_previous(node->text, caret);
    else if (input->key == NUI_KEY_BACKSPACE)
        next = nui_utf8_previous(node->text, caret);
    else if (input->key == NUI_KEY_RIGHT && !select && start != end)
        next = end;
    else if (input->key == NUI_KEY_RIGHT || input->key == NUI_KEY_DELETE)
        nui_utf8_next(node->text, node->bytes, &next);
    else if (input->key == NUI_KEY_HOME)
        next = 0;
    else if (input->key == NUI_KEY_END)
        next = node->bytes;
    else
        return NUI_OK;
    if (input->key == NUI_KEY_BACKSPACE || input->key == NUI_KEY_DELETE) {
        if (next != caret)
            return next < caret ? edit(ui, next, caret, NULL, 0) : edit(ui, caret, next, NULL, 0);
        return NUI_OK;
    }
    if (next != caret || (!select && node->anchor != next)) {
        node->caret = next;
        if (!select)
            node->anchor = next;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

static nui_status text_input(nui_context *ui, const nui_input *input)
{
    if (input->text_bytes > NUI_TEXT_LIMIT)
        return NUI_LIMIT;
    if (!nui_utf8_line(input->text, input->text_bytes))
        return NUI_INVALID;
    const nui_node *node = &ui->nodes[ui->focus];
    if (node->kind != NUI_TEXTBOX)
        return NUI_OK;
    ui->caret_epoch = ui->now + 1;
    if (input->action == NUI_TEXT_COMMIT && input->text_bytes) {
        uint32_t start = node->caret < node->anchor ? node->caret : node->anchor;
        uint32_t end = node->caret > node->anchor ? node->caret : node->anchor;
        return edit(ui, start, end, input->text, input->text_bytes);
    }
    if (ui->preedit_bytes != input->text_bytes ||
        (input->text_bytes && memcmp(ui->preedit, input->text, input->text_bytes))) {
        if (input->text_bytes)
            memcpy(ui->preedit, input->text, input->text_bytes);
        ui->preedit_bytes = input->text_bytes;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

nui_status nui_dispatch(nui_context *ui, const nui_input *input)
{
    if (!ui || !input)
        return NUI_INVALID;
    nui_update_layout(ui);
    switch (input->action) {
    case NUI_POINTER_MOVE:
    case NUI_POINTER_DOWN:
    case NUI_POINTER_UP:
        return pointer_input(ui, input);
    case NUI_WINDOW_BLUR:
        ui->drag_scroll = ui->drag_started = 0;
        if (ui->focus && ui->event_count == NUI_EVENTS)
            return NUI_LIMIT;
        nui_focus(ui, 0);
        if (ui->hover || ui->capture) {
            ui->hover = ui->capture = 0;
            nui_invalidate(ui, 0);
        }
        return NUI_OK;
    case NUI_KEY_DOWN:
        return keyboard(ui, input);
    case NUI_TEXT_COMMIT:
    case NUI_TEXT_PREEDIT:
        return text_input(ui, input);
    default:
        return NUI_INVALID;
    }
}
