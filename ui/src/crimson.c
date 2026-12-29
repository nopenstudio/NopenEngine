#include "nopenui/crimson.h"

#include <stddef.h>

const nui_tokens *nui_crimson_tokens(void)
{
    static const nui_tokens tokens = {
        .canvas = 0x0b0c10ffu, .surface = NUI_CRIMSON_CARD, .elevated = 0x191c25ffu,
        .card = NUI_CRIMSON_CARD, .accent = NUI_CRIMSON_RED, .danger = NUI_CRIMSON_RED,
        .success = 0x77db98ffu, .text = NUI_CRIMSON_INK, .muted = NUI_CRIMSON_SILVER,
        .line = NUI_CRIMSON_LINE, .on_accent = NUI_CRIMSON_INK
    };
    return &tokens;
}

nui_status nui_crimson_style(nui_context *ui, nui_handle node, enum nui_crimson_surface surface, float radius)
{
    static const struct { uint32_t fill, edge, flags; } styles[] = {
        [NUI_CRIMSON_PANEL] = {NUI_CRIMSON_CARD, NUI_CRIMSON_LINE, 0},
        [NUI_CRIMSON_ACTIVE] = {NUI_CRIMSON_RED, NUI_CRIMSON_RED_EDGE, NUI_ACCENT_GRADIENT},
        [NUI_CRIMSON_ACTION] = {0x301419f5u, NUI_CRIMSON_RED_EDGE, 0},
        [NUI_CRIMSON_DONE] = {0x13261ce6u, 0x34764cffu, 0},
        [NUI_CRIMSON_IN_PROGRESS] = {0x2a1318e6u, 0xa52a38ffu, 0},
        [NUI_CRIMSON_WAITING] = {0x1c2029e6u, 0x494f60ffu, 0}
    };
    if ((unsigned)surface >= sizeof(styles) / sizeof(*styles))
        return NUI_INVALID;
    nui_status status = nui_set_appearance(ui, node, &(nui_appearance){
        .version = NUI_MODERN_VERSION, .flags = styles[surface].flags,
        .corner = {radius, radius, radius, radius}
    });
    if (status != NUI_OK)
        return status;
    return nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH,
        .background = styles[surface].fill, .border = styles[surface].edge, .border_width = 1
    });
}
