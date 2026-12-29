#include "internal.h"
#include "utf8.h"

#include <math.h>
#include <string.h>

static float clamp(float v, float low, float high)
{
    return fminf(high, fmaxf(low, v));
}

nui_status nui_get_kind(const nui_context *ui, nui_handle handle, nui_kind *kind)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!kind)
        return NUI_INVALID;
    *kind = ui->nodes[slot].kind;
    return NUI_OK;
}

nui_status nui_set_appearance(nui_context *ui, nui_handle handle, const nui_appearance *style)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!style || style->version != NUI_MODERN_VERSION || style->tone > NUI_TONE_MUTED ||
        style->variant > NUI_DANGER || style->typography > NUI_LABEL || style->elevation > 3 ||
        style->align > NUI_ALIGN_END || (style->flags & ~(2u * NUI_CHECK_MARK - 1u)) ||
        !isfinite(style->shrink) || style->shrink < 0 || style->shrink > 16)
        return NUI_INVALID;
    for (unsigned corner = 0; corner < 4; ++corner)
        if (!isfinite(style->corner[corner]) || style->corner[corner] < 0 || style->corner[corner] > 256)
            return NUI_INVALID;
    nui_node *node = &ui->nodes[slot];
    if (!memcmp(&node->modern, style, sizeof(*style)))
        return NUI_OK;
    uint32_t affected = ui->focus;
    if (style->flags & NUI_HIDDEN)
        while (affected && affected != slot)
            affected = ui->nodes[affected].parent;
    if ((style->flags & (NUI_DISABLED | NUI_HIDDEN)) && affected == slot && ui->event_count == NUI_EVENTS)
        return NUI_LIMIT;
    node->modern = *style;
    if (style->flags & (NUI_DISABLED | NUI_HIDDEN)) {
        if (affected == slot)
            nui_focus(ui, 0);
        if (ui->capture == slot)
            ui->capture = 0;
        if (ui->hover == slot)
            ui->hover = 0;
    }
    nui_invalidate(ui, 1);
    return NUI_OK;
}

nui_status nui_set_visible(nui_context *ui, nui_handle handle, uint32_t visible)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (visible > 1)
        return NUI_INVALID;
    nui_appearance style = ui->nodes[slot].modern;
    if (!style.version) {
        style.version = NUI_MODERN_VERSION;
        style.shrink = 1;
    }
    style.flags = visible ? style.flags & ~NUI_HIDDEN : style.flags | NUI_HIDDEN;
    return nui_set_appearance(ui, handle, &style);
}

nui_status nui_set_placeholder(nui_context *ui, nui_handle handle, const char *text, uint32_t length)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    nui_node *node = &ui->nodes[slot];
    if (node->kind != NUI_TEXTBOX || length > NUI_PLACEHOLDER_LIMIT || !nui_utf8_line(text, length))
        return NUI_INVALID;
    if (node->placeholder_bytes != length || (length && memcmp(node->placeholder, text, length))) {
        if (length)
            memcpy(node->placeholder, text, length);
        node->placeholder[length] = 0;
        node->placeholder_bytes = length;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

static int value_kind(nui_kind kind)
{
    return kind == NUI_SWITCH || kind == NUI_SLIDER || kind == NUI_PROGRESS || kind == NUI_TABS;
}

nui_status nui_check_value(const nui_context *ui, nui_handle handle, float value)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    const nui_node *node = &ui->nodes[slot];
    if (!value_kind(node->kind) || !isfinite(value) || value < 0)
        return NUI_INVALID;
    if (node->kind == NUI_TABS) {
        if (value != floorf(value) || (value && value >= node->child_count))
            return NUI_INVALID;
    } else if (value > 1 || (node->kind == NUI_SWITCH && value != 0 && value != 1)) {
        return NUI_INVALID;
    }
    return NUI_OK;
}

nui_status nui_set_value(nui_context *ui, nui_handle handle, float value)
{
    nui_status status = nui_check_value(ui, handle, value);
    if (status != NUI_OK)
        return status;
    nui_node *node = &ui->nodes[nui_slot(ui, handle)];
    if (node->value != value) {
        node->value = value;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

nui_status nui_get_value(const nui_context *ui, nui_handle handle, float *value)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!value || !value_kind(ui->nodes[slot].kind))
        return NUI_INVALID;
    *value = ui->nodes[slot].value;
    return NUI_OK;
}

nui_status nui_get_animated_value(const nui_context *ui, nui_handle handle, float *value)
{
    nui_status status = nui_get_value(ui, handle, value);
    if (status == NUI_OK) {
        const nui_node *node = &ui->nodes[nui_slot(ui, handle)];
        if (node->initialized)
            *value = node->motion.current;
    }
    return status;
}

nui_status nui_change_value(nui_context *ui, uint32_t slot, float value)
{
    nui_node *node = &ui->nodes[slot];
    if (node->value == value)
        return NUI_OK;
    if (ui->event_count == NUI_EVENTS)
        return NUI_LIMIT;
    nui_status status = nui_set_value(ui, node->id, value);
    if (status == NUI_OK)
        nui_event_push(ui, NUI_VALUE_CHANGED, slot);
    return status;
}

/* A finite critically damped step. The terminal sample snaps exactly to target
 * so that an idle host never keeps scheduling a vanishing tail. */
static int sample(nui_motion *motion, float target, uint64_t now, uint32_t time, int spring, int init)
{
    float previous = motion->current;
    if (init || !time) {
        *motion = (nui_motion){target, target, target, now, 0};
        return previous != target;
    }
    if (motion->duration) {
        uint64_t age = now - motion->epoch;
        if (age >= motion->duration) {
            motion->current = motion->target;
            motion->duration = 0;
        } else {
            float t = (float)age / motion->duration;
            float progress = spring ? 1 - (1 + 8 * t) * expf(-8 * t) : t * t * (3 - 2 * t);
            motion->current = motion->start + (motion->target - motion->start) * progress;
        }
    }
    if (target != motion->target) {
        motion->start = motion->current;
        motion->target = target;
        motion->epoch = now;
        motion->duration = time;
    }
    return previous != motion->current;
}

float nui_scrollbar(const nui_context *ui, const nui_node *node)
{
    if (node->kind != NUI_SCROLLVIEW || !node->scroll_limit || !node->scroll_epoch)
        return 0;
    uint64_t age = ui->now - (node->scroll_epoch - 1);
    return clamp((660 - (float)age) / 180, 0, 1);
}

uint32_t nui_scroll_target(const nui_context *ui, uint32_t slot, float x, float y)
{
    const nui_node *node = &ui->nodes[slot];
    nui_rect b = node->clip;
    if (!slot || (node->modern.flags & NUI_HIDDEN) || x < b.x || y < b.y || x >= b.x + b.width || y >= b.y + b.height)
        return 0;
    for (uint32_t child = node->last; child; child = ui->nodes[child].prev) {
        uint32_t found = nui_scroll_target(ui, child, x, y);
        if (found)
            return found;
    }
    return node->kind == NUI_SCROLLVIEW && node->scroll_limit ? slot : 0;
}

void nui_scroll_impulse(nui_context *ui, uint32_t slot, float delta)
{
    nui_node *node = &ui->nodes[slot];
    float requested = node->scroll_target + clamp(delta, -720, 720);
    node->scroll_target = clamp(requested, 0, node->scroll_limit);
    node->overshoot = clamp((requested - node->scroll_target) * 0.3f, -20, 20);
    node->scroll_epoch = ui->now + 1;
    if (!ui->active_clock)
        node->scroll.current = node->scroll_target;
    nui_invalidate(ui, 1);
}

nui_status nui_scroll(nui_context *ui, float x, float y, float delta)
{
    if (!ui || !isfinite(x) || !isfinite(y) || !isfinite(delta))
        return NUI_INVALID;
    nui_update_layout(ui);
    uint32_t slot = nui_scroll_target(ui, nui_scope_slot(ui), x / ui->scale, y / ui->scale);
    if (slot && delta)
        nui_scroll_impulse(ui, slot, delta);
    return NUI_OK;
}

nui_status nui_enter(nui_context *ui, nui_handle handle, uint32_t effect)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (effect < NUI_ENTER_FADE || effect > NUI_ENTER_SPRING)
        return NUI_INVALID;
    nui_node *node = &ui->nodes[slot];
    node->entrance = effect;
    node->entering = 1;
    node->entrance_progress = 0;
    nui_invalidate(ui, 0);
    return NUI_OK;
}

float nui_offset(const nui_node *node)
{
    if (!node->entering || node->entrance == NUI_ENTER_FADE)
        return 0;
    return -(node->entrance == NUI_ENTER_SLIDE ? 18.f : 12.f) * (1 - node->entrance_progress);
}

float nui_opacity(const nui_context *ui, nui_handle handle)
{
    float opacity = 1;
    for (uint32_t slot = nui_slot(ui, handle); slot; slot = ui->nodes[slot].parent)
        if (ui->nodes[slot].entering)
            opacity *= ui->nodes[slot].entrance_progress;
    return opacity;
}

static int sample_entrance(nui_node *node, uint64_t now)
{
    if (!node->entering)
        return 0;
    if (node->entering == 1) {
        node->entrance_epoch = now;
        node->entering = 2;
    }
    const unsigned duration[] = {0, 160, 184, 200};
    float t = (float)(now - node->entrance_epoch) / duration[node->entrance];
    if (t >= 1) {
        node->entering = 0;
        node->entrance_progress = 1;
    } else if (node->entrance == NUI_ENTER_SPRING) {
        node->entrance_progress = 1 - (1 + 8 * t) * expf(-8 * t);
    } else {
        float k = 1 - t;
        node->entrance_progress = 1 - k * k * k;
    }
    return 1;
}

nui_status nui_slider_step(nui_context *ui, nui_handle handle, float step)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (ui->nodes[slot].kind != NUI_SLIDER || !isfinite(step) || step < 0 || step > 1)
        return NUI_INVALID;
    ui->nodes[slot].slider_step = step;
    return NUI_OK;
}

nui_status nui_scroll_to(nui_context *ui, nui_handle handle, float position)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    nui_node *node = &ui->nodes[slot];
    if (node->kind != NUI_SCROLLVIEW || !isfinite(position))
        return NUI_INVALID;
    nui_update_layout(ui);
    node->scroll_target = clamp(position, 0, node->scroll_limit);
    node->overshoot = 0;
    if (!ui->active_clock)
        node->scroll.current = node->scroll_target;
    node->scroll_epoch = ui->now + 1;
    nui_invalidate(ui, 1);
    return NUI_OK;
}

uint32_t nui_animate(nui_context *ui, uint64_t now)
{
    if (!ui)
        return 0;
    if (now < ui->now)
        now = ui->now;
    if (now == UINT64_MAX)
        --now;
    uint64_t previous = ui->now;
    ui->now = now;
    int init = !ui->active_clock;
    ui->active_clock = 1;
    int repaint = sample(&ui->theme_motion, (float)ui->theme, now, 200, 0, init), relayout = 0;
    uint32_t active = ui->theme_motion.duration != 0;
    for (uint32_t slot = 1; slot < NUI_SLOTS; ++slot) {
        nui_node *node = &ui->nodes[slot];
        if (!node->id)
            continue;
        repaint |= sample_entrance(node, now);
        active |= node->entering != 0;
        if (node->burst_duration || node->shimmer_duration) {
            if (node->burst_duration && now - node->burst_start >= node->burst_duration)
                node->burst_duration = 0;
            if (node->shimmer_duration && now - node->shimmer_start >= node->shimmer_duration)
                node->shimmer_duration = 0;
            active |= node->burst_duration != 0 || node->shimmer_duration != 0;
            repaint = 1;
        }
        if (!node->modern.version && node->kind <= NUI_TEXTBOX)
            continue;
        int fresh = !node->initialized, tween = init || fresh;
        node->initialized = 1;
        repaint |= sample(&node->hover, ui->hover == slot, now, 150, 0, tween);
        repaint |= sample(&node->pressed, ui->capture == slot, now, 120, 0, tween);
        repaint |= sample(&node->focus, ui->focus == slot, now, 155, 0, tween);
        repaint |= sample(&node->enabled, !(node->modern.flags & NUI_DISABLED), now, 155, 0, tween);
        repaint |= sample(&node->motion, node->value, now, 220, 1, tween);
        active |= (node->hover.duration | node->pressed.duration | node->focus.duration |
                   node->enabled.duration | node->motion.duration) != 0;
        if (node->kind == NUI_SCROLLVIEW && node->scroll_epoch) {
            uint64_t age = now - (node->scroll_epoch - 1);
            uint64_t old_age = previous < node->scroll_epoch - 1 ? 0 : previous - (node->scroll_epoch - 1);
            float target = node->scroll_target + (age < 120 ? node->overshoot : 0);
            relayout |= sample(&node->scroll, target, now, 220, 1, tween);
            repaint |= (age >= 480 && old_age < 660);
            active |= node->scroll.duration != 0 || age < 660;
            if (age >= 660 && !node->scroll.duration)
                node->scroll_epoch = 0;
        }
    }
    float alpha = 1;
    if (ui->focus && ui->nodes[ui->focus].kind == NUI_TEXTBOX && ui->caret_epoch) {
        uint64_t age = now - (ui->caret_epoch - 1);
        if (age >= 420 && age <= 840)
            alpha = 1 - .8f * sinf((float)(age - 420) * 3.14159265f / 420);
        active |= age < 840;
    }
    repaint |= ui->caret_alpha != alpha;
    ui->caret_alpha = alpha;
    if (repaint || relayout)
        nui_invalidate(ui, relayout);
    return active;
}

static uint32_t mix(uint32_t from, uint32_t to, float t)
{
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        float a = (float)((from >> shift) & 255u), b = (float)((to >> shift) & 255u);
        result |= (uint32_t)(a + (b - a) * t + .5f) << shift;
    }
    return result;
}

nui_status nui_place(nui_context *ui,nui_handle handle,const nui_rect *box)
{
    uint32_t slot=nui_slot(ui,handle);
    if (!slot) return NUI_INVALID_HANDLE;
    if (box && (!isfinite(box->x) || !isfinite(box->y) || !isfinite(box->width) ||
        !isfinite(box->height) || box->width<0 || box->height<0 ||
        fabsf(box->x)>NUI_DIMENSION_LIMIT || fabsf(box->y)>NUI_DIMENSION_LIMIT ||
        box->width>NUI_DIMENSION_LIMIT || box->height>NUI_DIMENSION_LIMIT))
        return NUI_INVALID;
    nui_node *node=&ui->nodes[slot];
    if (box && ui->nodes[node->parent].kind!=NUI_PANEL)
        return NUI_INVALID;
    if (node->positioned!=(box!=NULL) || (box && memcmp(box,&node->position,sizeof(*box)))) {
        node->positioned=box!=NULL;
        if (box) node->position=*box;
        nui_invalidate(ui,1);
    }
    return NUI_OK;
}

nui_status nui_set_tokens(nui_context *ui,const nui_tokens *tokens)
{
    if (!ui) return NUI_INVALID;
    if (ui->custom_tokens!=(tokens!=NULL) || (tokens && memcmp(tokens,&ui->tokens,sizeof(*tokens)))) {
        ui->custom_tokens=tokens!=NULL;
        if (tokens) ui->tokens=*tokens;
        nui_invalidate(ui,0);
    }
    return NUI_OK;
}

void nui_get_tokens(const nui_context *ui, nui_tokens *out)
{
    if (!ui || !out)
        return;
    if (ui->custom_tokens) {
        *out=ui->tokens;
        return;
    }
    const nui_tokens dark = {0x101321ff,0x171b2dff,0x232941ff,0x1c2135ff,0xb1a1ffff,
                             0xff8eabff,0x68dab6ff,0xf3f2ffff,0xb6bfd8ff,0x39435fff,0x19132dff};
    const nui_tokens light = {0xeff1f9ff,0xf8faffff,0xe8ebfaff,0xffffffff,0x5e48cbff,
                              0xaa2046ff,0x15765eff,0x20263bff,0x535f7aff,0xc6cee3ff,0xffffffff};
    float t = ui->active_clock ? ui->theme_motion.current : (float)ui->theme;
    *out = (nui_tokens){
        mix(dark.canvas, light.canvas, t), mix(dark.surface, light.surface, t),
        mix(dark.elevated, light.elevated, t), mix(dark.card, light.card, t),
        mix(dark.accent, light.accent, t), mix(dark.danger, light.danger, t),
        mix(dark.success, light.success, t), mix(dark.text, light.text, t),
        mix(dark.muted, light.muted, t), mix(dark.line, light.line, t),
        mix(dark.on_accent, light.on_accent, t)
    };
}


nui_status nui_visual_read(const nui_context *ui, nui_handle handle, nui_visual *out)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!out)
        return NUI_INVALID;
    const nui_node *node = &ui->nodes[slot];
    *out = (nui_visual){
        .spread = node->glow_spread, .glow = node->glow_color, .graph_count = node->graph_count,
        .shimmer = node->shimmer_duration ? (float)(ui->now - node->shimmer_start) / node->shimmer_duration : -1,
        .burst_start = node->burst_start, .burst_duration = node->burst_duration,
        .burst_seed = node->burst_seed, .now = ui->now, .power_save = ui->power_save
    };
    memcpy(out->graph, node->graph, node->graph_count * sizeof(float));
    return NUI_OK;
}

nui_status nui_glow(nui_context *ui, nui_handle handle, uint32_t color, float spread)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!isfinite(spread) || spread < 0 || spread > 32)
        return NUI_INVALID;
    nui_node *node = &ui->nodes[slot];
    if (node->glow_color != color || node->glow_spread != spread) {
        node->glow_color = color;
        node->glow_spread = spread;
        nui_invalidate(ui, 0);
    }
    return NUI_OK;
}

nui_status nui_graph_push(nui_context *ui, nui_handle handle, float value)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!isfinite(value) || value < 0 || value > 1)
        return NUI_INVALID;
    nui_node *node = &ui->nodes[slot];
    if (node->graph_count && node->graph[node->graph_count - 1] == value)
        return NUI_OK;
    if (node->graph_count == NUI_GRAPH_SAMPLES) {
        memmove(node->graph, node->graph + 1, (NUI_GRAPH_SAMPLES - 1) * sizeof(float));
        --node->graph_count;
    }
    node->graph[node->graph_count++] = value;
    nui_invalidate(ui, 0);
    return NUI_OK;
}

nui_status nui_burst(nui_context *ui, nui_handle handle, uint32_t milliseconds, uint32_t seed)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (milliseconds < 250 || milliseconds > 450)
        return NUI_INVALID;
    nui_node *node = &ui->nodes[slot];
    node->burst_duration = milliseconds;
    node->burst_start = ui->now;
    node->burst_seed = seed;
    nui_invalidate(ui, 0);
    return NUI_OK;
}

nui_status nui_shimmer(nui_context *ui, nui_handle handle, uint32_t milliseconds)
{
    uint32_t slot = nui_slot(ui, handle);
    if (!slot)
        return NUI_INVALID_HANDLE;
    if (!milliseconds || milliseconds > 3000)
        return NUI_INVALID;
    nui_node *node = &ui->nodes[slot];
    node->shimmer_duration = milliseconds;
    node->shimmer_start = ui->now;
    nui_invalidate(ui, 0);
    return NUI_OK;
}

void nui_power_save(nui_context *ui, uint32_t enabled)
{
    if (ui && ui->power_save != (enabled != 0)) {
        ui->power_save = enabled != 0;
        nui_invalidate(ui, 0);
    }
}
