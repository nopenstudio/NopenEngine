#include "internal.h"
#include "utf8.h"

#include <math.h>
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
    ui->preedit_bytes = 0;
    if (index)
        nui_event_push(ui, NUI_FOCUS_IN, index);
    nui_invalidate(ui, 0);
}

static uint32_t hit(const nui_context *ui, uint32_t index, float x, float y)
{
    const nui_node *node = &ui->nodes[index];
    nui_rect box = node->clip;
    if (x < box.x || y < box.y || x >= box.x + box.width || y >= box.y + box.height)
        return 0;
    for (uint32_t child = node->last; child; child = ui->nodes[child].prev) {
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

static nui_status pointer_input(nui_context *ui, const nui_input *input)
{
    if (!isfinite(input->x) || !isfinite(input->y))
        return NUI_INVALID;
    uint32_t index = hit(ui, ui->root, input->x / ui->scale, input->y / ui->scale);
    if (input->action == NUI_POINTER_DOWN && index != ui->focus && NUI_EVENTS - ui->event_count < 2)
        return NUI_LIMIT;
    int click = input->action == NUI_POINTER_UP && ui->capture && ui->capture == index &&
                ui->nodes[index].kind == NUI_BUTTON;
    if (click && ui->event_count == NUI_EVENTS)
        return NUI_LIMIT;
    if (ui->hover != index) {
        ui->hover = index;
        nui_invalidate(ui, 0);
    }
    if (input->action == NUI_POINTER_DOWN) {
        nui_focus(ui, index);
        if (index)
            place_caret(ui, index, input->x / ui->scale, 0);
        if (ui->capture != index) {
            ui->capture = index;
            nui_invalidate(ui, 0);
        }
    } else if (input->action == NUI_POINTER_MOVE && ui->capture == ui->focus && ui->capture) {
        place_caret(ui, ui->capture, input->x / ui->scale, 1);
    } else if (input->action == NUI_POINTER_UP) {
        if (ui->capture) {
            ui->capture = 0;
            nui_invalidate(ui, 0);
        }
        if (click)
            nui_event_push(ui, NUI_CLICK, index);
    }
    return NUI_OK;
}

static void focus_order(const nui_context *ui, uint32_t index, uint32_t *order, uint32_t *count)
{
    const nui_node *node = &ui->nodes[index];
    if (node->clip.width <= 0 || node->clip.height <= 0)
        return;
    if (nui_interactive(node))
        order[(*count)++] = index;
    for (uint32_t child = node->first; child; child = ui->nodes[child].next)
        focus_order(ui, child, order, count);
}

static nui_status tab(nui_context *ui, uint32_t modifiers)
{
    uint32_t order[NUI_SLOTS], count = 0;
    focus_order(ui, ui->root, order, &count);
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
    if (node->kind == NUI_BUTTON &&
        (input->key == NUI_KEY_ENTER || input->key == NUI_KEY_SPACE) &&
        !(input->modifiers & NUI_MOD_REPEAT)) {
        if (ui->event_count == NUI_EVENTS)
            return NUI_LIMIT;
        nui_event_push(ui, NUI_CLICK, ui->focus);
    }
    if (node->kind != NUI_TEXTBOX || ui->preedit_bytes)
        return NUI_OK;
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
