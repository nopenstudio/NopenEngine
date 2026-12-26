#include "internal.h"
#include "utf8.h"

#include <math.h>
#include <stddef.h>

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

static void track_sizes(const nui_context *ui, const nui_node *node, float *rows, float *columns)
{
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        const nui_node *item = &ui->nodes[child];
        rows[item->layout.row] = fmaxf(rows[item->layout.row], item->desired.height);
        columns[item->layout.column] = fmaxf(columns[item->layout.column], item->desired.width);
    }
}

static float track_sum(const float *tracks, uint32_t count)
{
    float total = 0;
    for (uint32_t index = 0; index < count; ++index)
        total += tracks[index];
    return total;
}

static void measure(nui_context *ui, uint32_t index, nui_size available)
{
    nui_node *node = &ui->nodes[index];
    const nui_layout_options *layout = &node->layout;
    float width = layout->width > 0 ? fminf(available.width, layout->width) : available.width;
    float height = layout->height > 0 ? fminf(available.height, layout->height) : available.height;
    float padding = layout->padding;
    nui_size inner = {fmaxf(0, width - 2 * padding), fmaxf(0, height - 2 * padding)};
    nui_size wanted = {0};
    if (node->kind >= NUI_TEXT) {
        float font = nui_resolve_style(ui, index, 0).font_size;
        float text_padding = nui_interactive(node) ? 24 : 0;
        wanted.width = text_width(ui, node, font) + text_padding;
        wanted.height = font * 1.4f + text_padding / 2;
        if (node->kind == NUI_TEXTBOX)
            wanted.width = fmaxf(120, wanted.width);
    }
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        measure(ui, child, inner);
        nui_size size = ui->nodes[child].desired;
        if (node->kind == NUI_STACK && layout->direction == NUI_HORIZONTAL) {
            wanted.width += size.width + (child == node->first ? 0 : layout->gap);
            wanted.height = fmaxf(wanted.height, size.height);
        } else if (node->kind == NUI_STACK) {
            wanted.width = fmaxf(wanted.width, size.width);
            wanted.height += size.height + (child == node->first ? 0 : layout->gap);
        } else if (node->kind == NUI_PANEL) {
            wanted.width = fmaxf(wanted.width, size.width);
            wanted.height = fmaxf(wanted.height, size.height);
        }
    }
    if (node->kind == NUI_GRID) {
        float rows[NUI_TRACKS] = {0}, columns[NUI_TRACKS] = {0};
        track_sizes(ui, node, rows, columns);
        wanted = (nui_size){track_sum(columns, layout->columns) + (layout->columns - 1) * layout->gap,
                            track_sum(rows, layout->rows) + (layout->rows - 1) * layout->gap};
    }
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
    const nui_layout_options *options = &ui->nodes[child].layout;
    if (fit_width && options->width > 0)
        bounds.width = fminf(bounds.width, options->width);
    if (fit_height && options->height > 0)
        bounds.height = fminf(bounds.height, options->height);
    arrange(ui, child, bounds, clip);
}

static void arrange_stack(nui_context *ui, const nui_node *node, nui_rect inner, nui_rect clip)
{
    int horizontal = node->layout.direction == NUI_HORIZONTAL;
    float axis = horizontal ? inner.width : inner.height;
    float total = 0, growth = 0;
    uint32_t count = 0;
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        const nui_node *item = &ui->nodes[child];
        total += horizontal ? item->desired.width : item->desired.height;
        growth += item->layout.grow;
        ++count;
    }
    if (!count)
        return;
    float gap = count > 1 ? fminf(node->layout.gap, axis / (count - 1)) : 0;
    float room = axis - gap * (count - 1);
    float shrink = total > room ? room / total : 1;
    float extra = growth > 0 ? fmaxf(0, room - total) / growth : 0;
    float cursor = 0;
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        const nui_node *item = &ui->nodes[child];
        float desired = horizontal ? item->desired.width : item->desired.height;
        float length = fminf(fmaxf(0, axis - cursor), desired * shrink + item->layout.grow * extra);
        nui_rect box = inner;
        if (horizontal) {
            box.x += cursor;
            box.width = length;
        } else {
            box.y += cursor;
            box.height = length;
        }
        arrange_child(ui, child, box, clip, !horizontal, horizontal);
        cursor += length + gap;
    }
}

static void distribute(float *tracks, float *offsets, uint32_t count, float gap, float available)
{
    float total = track_sum(tracks, count);
    float room = fmaxf(0, available - gap * (count - 1));
    float shrink = total > room ? room / total : 1;
    float extra = fmaxf(0, room - total) / count;
    float offset = 0;
    for (uint32_t index = 0; index < count; ++index) {
        offsets[index] = offset;
        tracks[index] = fminf(fmaxf(0, available - offset), tracks[index] * shrink + extra);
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
    distribute(columns, xs, layout->columns, xgap, inner.width);
    distribute(rows, ys, layout->rows, ygap, inner.height);
    for (uint32_t child = node->first; child; child = ui->nodes[child].next) {
        uint32_t row = ui->nodes[child].layout.row, column = ui->nodes[child].layout.column;
        nui_rect box = {inner.x + xs[column], inner.y + ys[row], columns[column], rows[row]};
        arrange_child(ui, child, box, clip, 1, 1);
    }
}

static void arrange(nui_context *ui, uint32_t index, nui_rect bounds, nui_rect clip)
{
    nui_node *node = &ui->nodes[index];
    node->bounds = bounds;
    node->clip = nui_intersect(bounds, clip);
    nui_rect inner = inset(bounds, node->layout.padding);
    clip = nui_intersect(inner, node->clip);
    if (node->kind == NUI_STACK)
        arrange_stack(ui, node, inner, clip);
    else if (node->kind == NUI_GRID)
        arrange_grid(ui, node, inner, clip);
    else
        for (uint32_t child = node->first; child; child = ui->nodes[child].next)
            arrange_child(ui, child, inner, clip, 1, 1);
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

static void paint(const nui_context *ui, uint32_t index, nui_paint_visitor visit,
                  nui_paint_visitor_v2 visit_v2, void *user)
{
    const nui_node *node = &ui->nodes[index];
    if (node->clip.width <= 0 || node->clip.height <= 0)
        return;
    uint32_t focused = index == ui->focus;
    nui_paint_item item = {
        .bounds = node->bounds, .clip = node->clip,
        .style = nui_resolve_style(ui, index, 1), .kind = node->kind,
        .text = node->text, .text_bytes = node->bytes, .caret_byte = node->caret,
        .preedit = focused ? ui->preedit : NULL,
        .preedit_bytes = focused ? ui->preedit_bytes : 0,
        .focused = focused
    };
    if (visit_v2) {
        uint32_t start = node->anchor < node->caret ? node->anchor : node->caret;
        uint32_t end = node->anchor > node->caret ? node->anchor : node->caret;
        nui_paint_item_v2 extended = {item, start, end};
        visit_v2(user, &extended);
    } else {
        visit(user, &item);
    }
    for (uint32_t child = node->first; child; child = ui->nodes[child].next)
        paint(ui, child, visit, visit_v2, user);
}

nui_status nui_visit(nui_context *ui, nui_paint_visitor visit, void *user)
{
    if (!ui || !visit)
        return NUI_INVALID;
    nui_update_layout(ui);
    if (ui->root)
        paint(ui, ui->root, visit, NULL, user);
    return NUI_OK;
}

nui_status nui_visit_v2(nui_context *ui, nui_paint_visitor_v2 visit, void *user)
{
    if (!ui || !visit)
        return NUI_INVALID;
    nui_update_layout(ui);
    if (ui->root)
        paint(ui, ui->root, NULL, visit, user);
    return NUI_OK;
}
