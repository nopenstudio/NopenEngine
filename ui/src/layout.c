#include "internal.h"
#include "utf8.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

nui_rect nui_intersect(nui_rect a, nui_rect b)
{
    float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y);
    return (nui_rect){x, y, fmaxf(0, fminf(a.x + a.width, b.x + b.width) - x),
                          fmaxf(0, fminf(a.y + a.height, b.y + b.height) - y)};
}

nui_style nui_resolve_style(const nui_context *ui, uint32_t index, uint32_t states)
{
    const nui_node *node = &ui->nodes[index];
    int light = ui->theme == NUI_LIGHT;
    nui_style result = {
        .mask = NUI_STYLE_ALL,
        .foreground = light ? 0x192437ff : 0xf0f5ffff,
        .font_size = 16
    };
    if (index == ui->root)
        result.background = light ? 0xeaf0f8ff : 0x101826ff;
    if (node->kind == NUI_BUTTON || node->kind == NUI_TEXTBOX) {
        result.background = node->kind == NUI_BUTTON ?
            (light ? 0xdce9ffff : 0x233b5dff) : (light ? 0xffffffff : 0x131e30ff);
        result.border = light ? 0xa3b4ccff : 0x445977ff;
        result.border_width = 1;
        result.radius = 8;
    }
    const nui_style *style = &node->style;
    if (style->mask & NUI_STYLE_BACKGROUND)
        result.background = style->background;
    if (style->mask & NUI_STYLE_FOREGROUND)
        result.foreground = style->foreground;
    if (style->mask & NUI_STYLE_BORDER)
        result.border = style->border;
    if (style->mask & NUI_STYLE_BORDER_WIDTH)
        result.border_width = style->border_width;
    if (style->mask & NUI_STYLE_RADIUS)
        result.radius = style->radius;
    if (style->mask & NUI_STYLE_FONT_SIZE)
        result.font_size = style->font_size;
    if (states && nui_interactive(node)) {
        if (ui->hover == index && node->kind == NUI_BUTTON)
            result.background = light ? 0xc3dcffff : 0x30517eff;
        if (ui->capture == index && ui->hover == index && node->kind == NUI_BUTTON)
            result.background = light ? 0xa9cbffff : 0x3c6398ff;
        if (ui->focus == index) {
            result.border = light ? 0x245fc4ff : 0x7eb0ffff;
            result.border_width = fmaxf(result.border_width, 2);
        }
    }
    return result;
}

static float text_width(const nui_context *ui, const nui_node *node, float font_size)
{
    float width = 0;
    if (ui->measure && node->bytes)
        width = ui->measure(ui->metrics_user, node->text, node->bytes, font_size);
    else {
        uint32_t cursor = 0;
        while (cursor < node->bytes) {
            nui_utf8_next(node->text, node->bytes, &cursor);
            width += font_size * 0.6f;
        }
    }
    return isfinite(width) ? fminf(NUI_DIMENSION_LIMIT, fmaxf(0, width)) : 0;
}

static void contain_span(float *sizes, const nui_track *tracks, uint32_t start,
                         uint32_t count, float desired, float gap)
{
    float available = gap * (count - 1);
    uint32_t flexible = 0;
    for (uint32_t i = start; i < start + count; ++i) {
        available += sizes[i];
        flexible += !tracks || tracks[i].unit == NUI_TRACK_AUTO;
    }
    if (!flexible || desired <= available)
        return;
    float growth = (desired - available) / flexible;
    for (uint32_t i = start; i < start + count; ++i)
        if (!tracks || tracks[i].unit == NUI_TRACK_AUTO)
            sizes[i] += growth;
}

static void track_sizes(const nui_context *ui, const nui_node *node, float *rows, float *columns)
{
    const nui_track *row_tracks = node->row_tracks ? node->rows : NULL;
    const nui_track *column_tracks = node->column_tracks ? node->columns : NULL;
    for (uint32_t i = 0; row_tracks && i < node->layout.rows; ++i)
        if (row_tracks[i].unit == NUI_TRACK_PX)
            rows[i] = row_tracks[i].size;
    for (uint32_t i = 0; column_tracks && i < node->layout.columns; ++i)
        if (column_tracks[i].unit == NUI_TRACK_PX)
            columns[i] = column_tracks[i].size;
    /* Establish intrinsic sizes before attributing spanning content to tracks. */
    for (uint32_t pass = 0; pass < 2; ++pass)
        for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
            const nui_node *item = &ui->nodes[child];
            if (item->modern.flags & NUI_HIDDEN)
                continue;
            if ((item->row_span > 1) == pass)
                contain_span(rows, row_tracks, item->layout.row, item->row_span,
                             item->desired.height, node->layout.gap);
            if ((item->column_span > 1) == pass)
                contain_span(columns, column_tracks, item->layout.column, item->column_span,
                             item->desired.width, node->layout.gap);
        }
}

static float track_sum(const float *tracks, uint32_t count)
{
    float total = 0;
    for (uint32_t index = 0; index < count; ++index)
        total += tracks[index];
    return total;
}

static int stack_kind(nui_kind kind)
{
    return kind == NUI_STACK || kind == NUI_FLEX || kind == NUI_CARD ||
           kind == NUI_SPLIT || kind == NUI_TABS || kind == NUI_SCROLLVIEW;
}

static int horizontal_stack(const nui_node *node)
{
    return node->kind == NUI_TABS || (node->kind != NUI_SCROLLVIEW && node->layout.direction == NUI_HORIZONTAL);
}

static void measure(nui_context *ui, uint32_t index, nui_size available)
{
    nui_node *node = &ui->nodes[index];
    const nui_layout_options *layout = &node->layout;
    if (node->modern.flags & NUI_HIDDEN) {
        node->desired = (nui_size){0};
        return;
    }
    float width = layout->width > 0 ? fminf(available.width, layout->width) : available.width;
    float height = layout->height > 0 ? fminf(available.height, layout->height) : available.height;
    float padding = layout->padding;
    nui_size inner = {fmaxf(0, width - 2 * padding), fmaxf(0, height - 2 * padding)};
    if (index == ui->root) {
        inner.width = fmaxf(0, inner.width - ui->safe.left - ui->safe.right);
        inner.height = fmaxf(0, inner.height - ui->safe.top - ui->safe.bottom);
    }
    nui_size wanted = {0};
    if (nui_textual(node->kind)) {
        const float roles[] = {16, 34, 22, 13};
        float font = node->modern.version ? roles[node->modern.typography] : nui_resolve_style(ui, index, 0).font_size;
        if (node->style.mask & NUI_STYLE_FONT_SIZE)
            font = node->style.font_size;
        float text_padding = nui_interactive(node) ? 24 : 0;
        wanted.width = text_width(ui, node, font) + text_padding;
        wanted.height = font * 1.4f + text_padding / 2;
        if (node->kind == NUI_TEXTBOX)
            wanted.width = fmaxf(120, wanted.width);
    }
    if (node->kind == NUI_SWITCH || node->kind == NUI_SLIDER || node->kind == NUI_PROGRESS)
        wanted = (nui_size){node->kind == NUI_SWITCH ? 50 : 140, node->kind == NUI_PROGRESS ? 10 : 30};
    uint32_t previous = 0;
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        if (ui->nodes[child].modern.flags & NUI_HIDDEN)
            continue;
        nui_size limit = inner;
        if (node->kind == NUI_SCROLLVIEW)
            limit.height = NUI_DIMENSION_LIMIT;
        measure(ui, child, limit);
        nui_size size = ui->nodes[child].desired;
        if (stack_kind(node->kind) && horizontal_stack(node)) {
            wanted.width += size.width + (previous ? layout->gap : 0);
            wanted.height = fmaxf(wanted.height, size.height);
        } else if (stack_kind(node->kind)) {
            wanted.width = fmaxf(wanted.width, size.width);
            wanted.height += size.height + (previous ? layout->gap : 0);
        } else if (node->kind == NUI_PANEL) {
            wanted.width = fmaxf(wanted.width, size.width);
            wanted.height = fmaxf(wanted.height, size.height);
        }
        previous = child;
    }
    if (node->kind == NUI_GRID) {
        float rows[NUI_TRACKS] = {0}, columns[NUI_TRACKS] = {0};
        track_sizes(ui, node, rows, columns);
        wanted = (nui_size){track_sum(columns, layout->columns) + (layout->columns - 1) * layout->gap,
                            track_sum(rows, layout->rows) + (layout->rows - 1) * layout->gap};
    }
    if (node->kind == NUI_SCROLLVIEW && layout->grow && !layout->height)
        wanted.height = fminf(wanted.height, 72);
    node->desired.width = layout->width > 0 ? width : fminf(width, wanted.width + 2 * padding);
    node->desired.height = layout->height > 0 ? height : fminf(height, wanted.height + 2 * padding);
}

static nui_rect inset(nui_rect box, float padding)
{
    float x = fminf(padding, box.width / 2), y = fminf(padding, box.height / 2);
    return (nui_rect){box.x + x, box.y + y, box.width - 2 * x, box.height - 2 * y};
}

static void arrange(nui_context *ui, uint32_t index, nui_rect bounds, nui_rect clip);

static void arrange_child(nui_context *ui, uint32_t child, nui_rect bounds, nui_rect clip,
                          int fit_width, int fit_height)
{
    const nui_node *item = &ui->nodes[child];
    const nui_layout_options *options = &item->layout;
    uint32_t alignment = item->modern.align;
    if (alignment != NUI_ALIGN_STRETCH) {
        if (fit_width) {
            float size = fminf(bounds.width, item->desired.width);
            bounds.x += (bounds.width - size) * (alignment == NUI_ALIGN_END ? 1 : alignment == NUI_ALIGN_CENTER ? .5f : 0);
            bounds.width = size;
        }
        if (fit_height) {
            float size = fminf(bounds.height, item->desired.height);
            bounds.y += (bounds.height - size) * (alignment == NUI_ALIGN_END ? 1 : alignment == NUI_ALIGN_CENTER ? .5f : 0);
            bounds.height = size;
        }
    }
    if (fit_width && options->width > 0)
        bounds.width = fminf(bounds.width, options->width);
    if (fit_height && options->height > 0)
        bounds.height = fminf(bounds.height, options->height);
    arrange(ui, child, bounds, clip);
}

static void arrange_stack(nui_context *ui, nui_node *node, nui_rect inner, nui_rect clip)
{
    int horizontal = horizontal_stack(node);
    float axis = horizontal ? inner.width : inner.height;
    float total = 0, growth = 0, shrink_weight = 0;
    uint32_t count = 0;
    for (uint32_t child = node->first; child; child = ui->nodes[child].next)
        count += !(ui->nodes[child].modern.flags & NUI_HIDDEN);
    if (!count) {
        node->scroll_limit = 0;
        return;
    }
    float gap = count > 1 ? fminf(node->layout.gap, axis / (count - 1)) : 0;
    float room = fmaxf(0, axis - gap * (count - 1));
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        const nui_node *item = &ui->nodes[child];
        if (item->modern.flags & NUI_HIDDEN)
            continue;
        float desired = horizontal ? item->desired.width : item->desired.height;
        total += desired;
        growth += item->layout.grow;
        shrink_weight += desired * (item->modern.version ? item->modern.shrink : 1);
    }
    float deficit = fmaxf(0, total - room);
    float extra = growth > 0 ? fmaxf(0, room - total) / growth : 0;
    float cursor = 0;
    if (node->kind == NUI_SCROLLVIEW) {
        node->scroll_limit = deficit;
        node->scroll_target = fminf(node->scroll_target, deficit);
        cursor = -fminf(deficit + 20, fmaxf(-20, node->scroll.current));
        if (!deficit)
            cursor = 0;
    }
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        const nui_node *item = &ui->nodes[child];
        if (item->modern.flags & NUI_HIDDEN)
            continue;
        float desired = horizontal ? item->desired.width : item->desired.height;
        float weight = desired * (item->modern.version ? item->modern.shrink : 1);
        float length = desired;
        if (node->kind == NUI_TABS)
            length = room / count;
        else if (node->kind == NUI_SPLIT && count > 1)
            length = child == node->first ? fminf(desired, room * .65f) : fmaxf(0, axis - cursor);
        else if (node->kind != NUI_SCROLLVIEW)
            length = fmaxf(0, desired - (shrink_weight ? deficit * weight / shrink_weight : 0) + item->layout.grow * extra);
        if (node->kind != NUI_SCROLLVIEW)
            length = fminf(fmaxf(0, axis - cursor), length);
        nui_rect box = inner;
        if (horizontal) {
            box.x += cursor;
            box.width = length;
        } else {
            box.y += cursor;
            box.height = length;
        }
        if (node->kind == NUI_SCROLLVIEW && item->sticky)
            box.y = fmaxf(box.y, inner.y);
        arrange_child(ui, child, box, clip, !horizontal, horizontal);
        cursor += length + gap;
    }
}

static void distribute(float *tracks, float *offsets, const nui_track *spec,
                       uint32_t count, float gap, float available)
{
    float total = track_sum(tracks, count);
    float room = fmaxf(0, available - gap * (count - 1));
    float shrink = !spec && total > room ? room / total : 1;
    float weight = spec ? 0 : (float)count;
    for (uint32_t i = 0; spec && i < count; ++i)
        if (spec[i].unit == NUI_TRACK_FR)
            weight += spec[i].size;
    float extra = weight > 0 ? fmaxf(0, room - total) / weight : 0;
    float offset = 0;
    for (uint32_t index = 0; index < count; ++index) {
        offsets[index] = offset;
        float part = !spec ? 1 : spec[index].unit == NUI_TRACK_FR ? spec[index].size : 0;
        tracks[index] = fminf(fmaxf(0, available - offset), tracks[index] * shrink + part * extra);
        offset += tracks[index] + gap;
    }
}

static void arrange_grid(nui_context *ui, const nui_node *node, nui_rect inner, nui_rect clip)
{
    const nui_layout_options *layout = &node->layout;
    float rows[NUI_TRACKS] = {0}, columns[NUI_TRACKS] = {0};
    float xs[NUI_TRACKS], ys[NUI_TRACKS];
    track_sizes(ui, node, rows, columns);
    float xgap = layout->columns > 1 ? fminf(layout->gap, inner.width / (layout->columns - 1)) : 0;
    float ygap = layout->rows > 1 ? fminf(layout->gap, inner.height / (layout->rows - 1)) : 0;
    distribute(columns, xs, node->column_tracks ? node->columns : NULL, layout->columns, xgap, inner.width);
    distribute(rows, ys, node->row_tracks ? node->rows : NULL, layout->rows, ygap, inner.height);
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        uint32_t row = ui->nodes[child].layout.row, column = ui->nodes[child].layout.column;
        uint32_t end_row = row + ui->nodes[child].row_span - 1;
        uint32_t end_column = column + ui->nodes[child].column_span - 1;
        nui_rect box = {inner.x + xs[column], inner.y + ys[row],
                        xs[end_column] + columns[end_column] - xs[column],
                        ys[end_row] + rows[end_row] - ys[row]};
        arrange_child(ui, child, box, clip, 1, 1);
    }
}

static int layer_after(const nui_node *a, const nui_node *b)
{
    return a->sticky == b->sticky ? a->z_index > b->z_index : a->sticky > b->sticky;
}

static void order_paint(nui_context *ui, nui_node *parent)
{
    parent->paint_first = parent->paint_last = 0;
    for (uint32_t i = parent->first; i; i = ui->nodes[i].next) {
        nui_node *node = &ui->nodes[i];
        uint32_t previous = parent->paint_last;
        while (previous && layer_after(&ui->nodes[previous], node))
            previous = ui->nodes[previous].paint_prev;
        uint32_t next = previous ? ui->nodes[previous].paint_next : parent->paint_first;
        node->paint_prev = previous;
        node->paint_next = next;
        if (previous)
            ui->nodes[previous].paint_next = i;
        else
            parent->paint_first = i;
        if (next)
            ui->nodes[next].paint_prev = i;
        else
            parent->paint_last = i;
    }
}

static void arrange(nui_context *ui, uint32_t index, nui_rect bounds, nui_rect clip)
{
    nui_node *node = &ui->nodes[index];
    node->bounds = bounds;
    node->parent_clip = clip;
    node->clip = nui_intersect(bounds, clip);
    nui_rect inner = inset(bounds, node->layout.padding);
    if (index == ui->root) {
        float left = fminf(inner.width, ui->safe.left);
        float top = fminf(inner.height, ui->safe.top);
        inner.x += left;
        inner.y += top;
        inner.width = fmaxf(0, inner.width - left - ui->safe.right);
        inner.height = fmaxf(0, inner.height - top - ui->safe.bottom);
    }
    order_paint(ui, node);
    clip = nui_intersect(inner, node->clip);
    if (stack_kind(node->kind))
        arrange_stack(ui, node, inner, clip);
    else if (node->kind == NUI_GRID)
        arrange_grid(ui, node, inner, clip);
    else
        for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
            if (ui->nodes[child].positioned && node->kind==NUI_PANEL) {
                nui_rect placed=ui->nodes[child].position;
                placed.x+=inner.x;
                placed.y+=inner.y;
                arrange(ui,child,placed,clip);
            } else {
                arrange_child(ui, child, inner, clip, 1, 1);
            }
        }
}

void nui_update_layout(nui_context *ui)
{
    if (!ui->layout_dirty)
        return;
    if (ui->root) {
        nui_rect bounds = {0, 0, ui->width, ui->height};
        measure(ui, ui->root, (nui_size){ui->width, ui->height});
        arrange(ui, ui->root, bounds, bounds);
    }
    ui->layout_dirty = 0;
}

static uint32_t masked_length(const char *text, uint32_t bytes)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < bytes; ++i)
        count += ((unsigned char)text[i] & 0xc0u) != 0x80u;
    return count;
}

static nui_rect offset_y(nui_rect box, float offset)
{
    box.y += offset;
    return box;
}

static void paint_node(const nui_context *ui, uint32_t index, float offset, nui_rect clip, nui_rect parent_clip,
                       nui_paint_visitor visit, nui_paint_visitor_v2 visit_v2, nui_paint_visitor_v3 visit_v3, void *user)
{
    const nui_node *node = &ui->nodes[index];
    uint32_t focused = index == ui->focus;
    nui_paint_item item = {
        .bounds = offset_y(node->bounds, offset), .clip = clip,
        .style = nui_resolve_style(ui, index, 1), .kind = node->kind,
        .text = node->bytes ? node->text : NULL, .text_bytes = node->bytes, .caret_byte = node->caret,
        .preedit = focused ? ui->preedit : NULL,
        .preedit_bytes = focused ? ui->preedit_bytes : 0,
        .focused = focused
    };
    uint32_t start = node->anchor < node->caret ? node->anchor : node->caret;
    uint32_t end = node->anchor > node->caret ? node->anchor : node->caret;
    char mask[NUI_TEXT_LIMIT + 1], preedit[NUI_TEXT_LIMIT];
    if (node->modern.flags & NUI_MASK_TEXT) {
        start = masked_length(node->text, start);
        end = masked_length(node->text, end);
        item.caret_byte = masked_length(node->text, node->caret);
        item.text_bytes = masked_length(node->text, node->bytes);
        item.preedit_bytes = masked_length(ui->preedit, item.preedit_bytes);
        memset(mask, '*', item.text_bytes);
        mask[item.text_bytes] = 0;
        memset(preedit, '*', item.preedit_bytes);
        item.text = mask;
        item.preedit = preedit;
    }
    if (visit_v2 || visit_v3) {
        nui_paint_item_v2 extended = {item, start, end};
        if (!visit_v3) {
            visit_v2(user, &extended);
        } else {
            nui_paint_item_v3 modern = {
                .base = extended, .handle = node->id, .appearance = node->modern, .explicit_style = node->style,
                .parent_clip = parent_clip, .placeholder = node->placeholder,
                .placeholder_bytes = node->placeholder_bytes, .child_count = node->child_count,
                .selected = node->kind == NUI_TABS ? (uint32_t)node->value : 0,
                .hover = node->initialized ? node->hover.current : (float)(ui->hover == index),
                .pressed = node->initialized ? node->pressed.current : (float)(ui->capture == index),
                .focus = node->initialized ? node->focus.current : (float)focused,
                .enabled = node->initialized ? node->enabled.current : (float)!(node->modern.flags & NUI_DISABLED),
                .value = node->initialized ? node->motion.current : node->value,
                .scroll = node->scroll.current, .scroll_limit = node->scroll_limit,
                .scrollbar = nui_scrollbar(ui, node), .caret = ui->active_clock ? ui->caret_alpha : 1
            };
            for (uint32_t ancestor = node->parent; ancestor && modern.rounded_count < 2;
                 ancestor = ui->nodes[ancestor].parent) {
                const nui_node *parent = &ui->nodes[ancestor];
                if ((parent->modern.flags & NUI_ROUND_CLIP) || parent->kind == NUI_SCROLLVIEW) {
                    nui_rounded_clip *rounded = &modern.rounded[modern.rounded_count++];
                    float ancestor_offset = 0;
                    for (uint32_t owner = ancestor; owner; owner = ui->nodes[owner].parent)
                        ancestor_offset += nui_offset(&ui->nodes[owner]);
                    rounded->bounds = offset_y(parent->bounds, ancestor_offset);
                    for (unsigned c = 0; c < 4; ++c)
                        rounded->corner[c] = parent->modern.version ? parent->modern.corner[c] : 10;
                }
            }
            visit_v3(user, &modern);
        }
    } else {
        visit(user, &item);
    }
}

static void paint(const nui_context *ui, uint32_t index, float offset, nui_rect limit,
                  nui_paint_visitor visit, nui_paint_visitor_v2 visit_v2, nui_paint_visitor_v3 visit_v3, void *user)
{
    const nui_node *node = &ui->nodes[index];
    if (node->modern.flags & NUI_HIDDEN)
        return;
    nui_rect parent = offset_y(node->parent_clip, offset);
    if (offset || nui_offset(node))
        parent = nui_intersect(limit, parent);
    offset += nui_offset(node);
    nui_rect clip = nui_intersect(parent, offset_y(node->clip, offset));
    if (clip.width <= 0 || clip.height <= 0)
        return;
    paint_node(ui, index, offset, clip, parent, visit, visit_v2, visit_v3, user);
    for (uint32_t child = node->paint_first; child; child = ui->nodes[child].paint_next)
        paint(ui, child, offset, clip, visit, visit_v2, visit_v3, user);
}

nui_status nui_visit(nui_context *ui, nui_paint_visitor visit, void *user)
{
    if (!ui || !visit)
        return NUI_INVALID;
    nui_update_layout(ui);
    if (ui->root)
        paint(ui, ui->root, 0, ui->nodes[ui->root].clip, visit, NULL, NULL, user);
    return NUI_OK;
}

nui_status nui_visit_v2(nui_context *ui, nui_paint_visitor_v2 visit, void *user)
{
    if (!ui || !visit)
        return NUI_INVALID;
    nui_update_layout(ui);
    if (ui->root)
        paint(ui, ui->root, 0, ui->nodes[ui->root].clip, NULL, visit, NULL, user);
    return NUI_OK;
}

nui_status nui_visit_v3(nui_context *ui, nui_paint_visitor_v3 visit, void *user)
{
    if (!ui || !visit)
        return NUI_INVALID;
    nui_update_layout(ui);
    if (ui->root)
        paint(ui, ui->root, 0, ui->nodes[ui->root].clip, NULL, NULL, visit, user);
    return NUI_OK;
}
