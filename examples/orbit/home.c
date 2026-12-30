#define _POSIX_C_SOURCE 200809L
#include "orbit.h"
#include "utf8.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define INK NUI_CRIMSON_INK
#define MUTED NUI_CRIMSON_SILVER
#define RED NUI_CRIMSON_RED
#define LINE NUI_CRIMSON_LINE

enum {
    SIDE = 22, GAP = 16, TASK_TOP = 72, ROW_HEIGHT = 51, NAV_TOP = 57,
    QUICK_GAP = 10, HEADER_GAP = 16, DOCK_WIDTH = 744,
    STRIP_HEIGHT = 58, STRIP_BOTTOM = 23, STRIP_GAP = 14,
    CARD_PAD = 22, NAV_TEXT = 58, ICON_SIZE = 20, BUTTON_ICON = 18
};

static float width(const orbit_host *a) { return a->width / orbit_ui_scale(a); }
static float height(const orbit_host *a) { return a->height / orbit_ui_scale(a); }
static float top(const orbit_host *a) { return roundf(height(a) * 84 / 720); }
static float sidebar(const orbit_host *a) { return fminf(252, width(a) * .20f); }

nui_rect orbit_home_dashboard(const orbit_host *a)
{
    float x = SIDE + sidebar(a) + GAP;
    return (nui_rect){x, top(a), width(a) - x - SIDE, roundf(height(a) * 473 / 720)};
}

static nui_rect dashboard(const orbit_host *a)
{
    return orbit_home_dashboard(a);
}

static float top_height(const orbit_host *a)
{
    return roundf(dashboard(a).height * 274 / 473);
}

static float top_gap(const orbit_host *a) { return height(a) < 620 ? 14 : 20; }

static nui_rect hardware_box(const orbit_host *a)
{
    nui_rect box = dashboard(a);
    return (nui_rect){box.x, box.y, roundf((box.width - top_gap(a)) * 466 / 960), top_height(a)};
}

nui_rect orbit_home_list(const orbit_host *a)
{
    nui_rect area = dashboard(a), box = hardware_box(a);
    float x = box.x + box.width + top_gap(a);
    return (nui_rect){x, area.y, area.x + area.width - x, box.height};
}

static float task_step(const orbit_host *a)
{
    return fminf(ROW_HEIGHT, (top_height(a) - TASK_TOP - 10) / 3);
}

unsigned orbit_home_rows(const orbit_host *a)
{
    return (unsigned)floorf((top_height(a) - TASK_TOP) / task_step(a));
}

static nui_rect lower_card(const orbit_host *a, unsigned column)
{
    nui_rect area = dashboard(a);
    const float available = area.width - 2 * GAP;
    const float first = roundf(available * 292 / 948), second = roundf(available * 326 / 948);
    const float offsets[] = {0, first + GAP, first + second + 2 * GAP};
    const float widths[] = {first, second, available - first - second};
    const float dy = top_height(a) + top_gap(a);
    return (nui_rect){area.x + offsets[column], area.y + dy, widths[column], area.height - dy};
}

static float sidebar_step(const orbit_host *a)
{
    return fminf(39, (dashboard(a).height - NAV_TOP - 106) / 7);
}

nui_rect orbit_home_sidebar_item(const orbit_host *a, unsigned index)
{
    float step = sidebar_step(a);
    return (nui_rect){SIDE + 10, top(a) - 1 + NAV_TOP + index * step, sidebar(a) - 20, step};
}

nui_rect orbit_home_data_item(const orbit_host *a)
{
    float group_y = NAV_TOP + 7 * sidebar_step(a) + 20;
    return (nui_rect){SIDE + 10, top(a) - 1 + group_y + 47, sidebar(a) - 20, 35};
}

static nui_rect quick_area(const orbit_host *a)
{
    nui_rect box = lower_card(a, 2);
    const float inset = box.width < 260 ? 14 : 20;
    return (nui_rect){box.x + inset, box.y + 66, box.width - 2 * inset, fminf(94, box.height - 78)};
}

static nui_rect quick_button(const orbit_host *a, unsigned index)
{
    nui_rect box = quick_area(a);
    float w = (box.width - QUICK_GAP) * .5f, h = (box.height - QUICK_GAP) * .5f;
    return (nui_rect){box.x + (index % 2) * (w + QUICK_GAP), box.y + (index / 2) * (h + QUICK_GAP), w, h};
}

nui_rect orbit_home_quick_item(const orbit_host *a, unsigned index)
{
    return quick_button(a, index);
}

nui_rect orbit_home_status_item(const orbit_host *a, unsigned index)
{
    const float w = width(a);
    static const float offsets[4] = {328, 284, 240, 54};
    return (nui_rect){w - offsets[index < 4 ? index : 0], 2, 42, 38};
}

static int contains(nui_rect box, float x, float y)
{
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

nui_rect orbit_dock_bounds(const orbit_host *a)
{
    const float scale = orbit_ui_scale(a);
    const float w = fminf(DOCK_WIDTH, width(a) - 2 * SIDE);
    const float y = roundf(height(a) * scale - (STRIP_HEIGHT + STRIP_BOTTOM) * scale) / scale;
    return (nui_rect){(width(a) - w) * .5f, y, w, STRIP_HEIGHT};
}

nui_rect orbit_dock_item(const orbit_host *a, unsigned index)
{
    static const unsigned edges[] = {10, 120, 265, 410, 545, 655, 734};
    nui_rect dock = orbit_dock_bounds(a);
    float x = dock.width * edges[index] / DOCK_WIDTH, right = dock.width * edges[index + 1] / DOCK_WIDTH;
    const float item_height = 42;
    return (nui_rect){dock.x + x, dock.y + (dock.height - item_height) * .5f, right - x, item_height};
}

int orbit_dock_hit(const orbit_host *a, float x, float y)
{
    float scale = orbit_ui_scale(a);
    for (unsigned i = 0; i < 6; ++i)
        if (contains(orbit_dock_item(a, i), x / scale, y / scale))
            return (int)i;
    return -1;
}

nui_rect orbit_home_launcher(const orbit_host *a)
{
    return orbit_dock_item(a, 5);
}

static nui_handle panel(nui_context *ui, nui_handle parent, nui_rect box, uint32_t fill, uint32_t edge, float radius)
{
    nui_handle node = orbit_item(ui, parent, NUI_PANEL, box, NULL, NUI_BODY, NUI_TONE_AUTO);
    nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH | NUI_STYLE_RADIUS,
        .background = fill, .border = edge, .border_width = edge ? 1 : 0, .radius = radius
    });
    return node;
}

static nui_handle surface(nui_context *ui, nui_handle parent, nui_rect box, enum nui_crimson_surface type, float radius)
{
    nui_handle node = orbit_item(ui, parent, NUI_PANEL, box, NULL, NUI_BODY, NUI_TONE_AUTO);
    nui_crimson_style(ui, node, type, radius);
    return node;
}

static void text_style(nui_context *ui, nui_handle parent, nui_rect box, const char *label,
                       float font, uint32_t color, uint32_t flags)
{
    nui_handle node = orbit_item(ui, parent, NUI_TEXT, box, label, NUI_BODY, NUI_TONE_AUTO);
    nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_FOREGROUND | NUI_STYLE_FONT_SIZE, .foreground = color, .font_size = font
    });
    nui_set_appearance(ui, node, &(nui_appearance){
        .version = NUI_MODERN_VERSION, .flags = flags | NUI_ELLIPSIS
    });
}

static void text(nui_context *ui, nui_handle parent, float x, float y, float w, float h,
                 const char *label, float font, uint32_t color)
{
    text_style(ui, parent, (nui_rect){x, y, w, h}, label, font, color, 0);
}

static void divider(nui_context *ui, nui_handle card, float x, float y, float w)
{
    panel(ui, card, (nui_rect){x, y, w, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
}

static void bar(nui_context *ui, nui_handle card, float x, float y, float w, float h, float fraction)
{
    panel(ui, card, (nui_rect){x, y, w, h}, LINE, 0, h * .5f);
    if (fraction > 0)
        surface(ui, card, (nui_rect){x, y, w * fminf(1, fraction), h}, NUI_CRIMSON_ACTIVE, h * .5f);
}

nui_handle orbit_ui_panel(nui_context *ui, nui_handle parent, nui_rect box, uint32_t fill, uint32_t edge, float radius)
{
    return panel(ui, parent, box, fill, edge, radius);
}

nui_handle orbit_ui_surface(nui_context *ui, nui_handle parent, nui_rect box, enum nui_crimson_surface type, float radius)
{
    return surface(ui, parent, box, type, radius);
}

void orbit_ui_text(nui_context *ui, nui_handle parent, nui_rect box, const char *label, float font, uint32_t color,
                   uint32_t flags)
{
    text_style(ui, parent, box, label, font, color, flags);
}

static const char *const links[] = {
    "Ev", "Güncelleme Odası", "Belgeler", "Fotoğraflar", "İndirilenler", "Müzik", "Videolar"
};
static const char *const quick[] = {"Odak Modu", "Ekran Ayarları", "Sistem Ayarları", "Güncellemeler"};

enum { HOME_UPDATES = ORBIT_ROOM_UPDATES, HOME_DISPLAY = ORBIT_ROOM_DISPLAY, HOME_SYSTEM = ORBIT_ROOM_SYSTEM };

static void open_room(orbit_host *a, unsigned room)
{
    a->home_room = room;
    a->home_editing = 0;
    a->shimmer_duration = a->burst.duration = 0;
    orbit_settings_popover_close(a);
    a->model.changed = 1;
    if (room == HOME_UPDATES) {
        orbit_update_room_open(a);
        return;
    }
    if (room == HOME_SYSTEM) {
        orbit_settings_open_system(a, NULL);
        return;
    }
    if (room == HOME_DISPLAY) {
        orbit_settings_open_display(a);
        return;
    }
    if (orbit_files_room(room))
        orbit_files_open(a, room);
}

static void disk_label(const orbit_host *a, char label[48])
{
    if (!a->storage.total) {
        strcpy(label, "Bağlı değil");
        return;
    }
    if (a->storage.total < UINT64_C(1073741824)) {
        const double mib = 1048576.0;
        snprintf(label, 48, "%.1f / %.0f MiB", a->storage.used / mib, a->storage.total / mib);
        return;
    }
    const double gib = 1073741824.0;
    snprintf(label, 48, "%.1f / %.1f GiB", (double)a->storage.used / gib, (double)a->storage.total / gib);
}

static float disk_ratio(const orbit_host *a)
{
    return a->storage.total ? (float)((double)a->storage.used / a->storage.total) : 0;
}

static void navigation(orbit_host *a, nui_context *ui, nui_handle root)
{
    float w = sidebar(a), step = sidebar_step(a), group_y = NAV_TOP + 7 * step + 20;
    nui_handle nav = surface(ui, root, (nui_rect){SIDE, top(a) - 1, w, dashboard(a).height + 6},
                             NUI_CRIMSON_PANEL, 15);
    text_style(ui, nav, (nui_rect){CARD_PAD, 8, w - 2 * CARD_PAD, 34},
               "Nopenium / Kullanıcı", 17, INK, NUI_TEXT_BOLD | NUI_TEXT_FIT);
    divider(ui, nav, CARD_PAD, 47, w - 2 * CARD_PAD);
    for (unsigned i = 0; i < sizeof(links) / sizeof(*links); ++i) {
        float y = NAV_TOP + i * step;
        if (i == a->home_room)
            surface(ui, nav, (nui_rect){10, y + 1, w - 20, step - 3}, NUI_CRIMSON_ACTIVE, 10);
        text_style(ui, nav, (nui_rect){NAV_TEXT, y, w - NAV_TEXT - CARD_PAD, step}, links[i], w < 220 ? 14 : 15,
                   i == a->home_room ? INK : 0xdbe0ebffu, NUI_TEXT_FIT);
    }
    divider(ui, nav, 22, group_y, w - 44);
    text_style(ui, nav, (nui_rect){22, group_y + 14, w - 44, 28}, "Diskler", 15, MUTED, NUI_TEXT_BOLD);
    char free_space[48];
    uint64_t avail = a->storage.total > a->storage.used ? a->storage.total - a->storage.used : 0;
    if (!a->storage.total)
        snprintf(free_space, sizeof(free_space), "NOPEN_DATA");
    else if (avail < UINT64_C(1073741824))
        snprintf(free_space, sizeof(free_space), "NOPEN_DATA (%.0f MiB boş)", avail / 1048576.0);
    else
        snprintf(free_space, sizeof(free_space), "NOPEN_DATA (%.1f GiB boş)", avail / 1073741824.0);
    if (a->home_room == ORBIT_ROOM_DATA)
        surface(ui, nav, (nui_rect){10, group_y + 47, w - 20, 35}, NUI_CRIMSON_ACTIVE, 10);
    text_style(ui, nav, (nui_rect){NAV_TEXT, group_y + 50, w - NAV_TEXT - CARD_PAD, 29},
               free_space, w < 200 ? 11 : 12, INK, NUI_TEXT_FIT);
}

static nui_handle heading(nui_context *ui, nui_handle root, nui_rect box, const char *title, int upper,
                          float trailing_edge)
{
    nui_handle card = surface(ui, root, box, NUI_CRIMSON_PANEL, 15);
    const float inset = upper ? 24 : 20, label_x = inset + 42;
    text_style(ui, card, (nui_rect){label_x, 8, fmaxf(0, trailing_edge - label_x), upper ? 48 : 38},
               title, upper ? 20 : 17, INK, NUI_TEXT_BOLD | NUI_TEXT_FIT);
    divider(ui, card, inset, upper ? 64 : 52, box.width - 2 * inset);
    return card;
}

static void hardware(orbit_host *a, nui_context *ui, nui_handle root)
{
    nui_rect box = hardware_box(a);
    nui_handle card = heading(ui, root, box, "Donanım Durumu", 1, box.width - 16);
    const char *names[] = {"CPU", "Sıcaklık", "GPU", "RAM", "Ağ"};
    int values[] = {a->telemetry.cpu, a->telemetry.temperature, a->telemetry.gpu,
                    a->telemetry.ram_total_mib ? (int)(100.0 * a->telemetry.ram_used_mib / a->telemetry.ram_total_mib) : -1,
                    a->telemetry.network};
    const int compact = box.width < 370;
    const float left = compact ? 92 : 120, value_width = compact ? 98 : 116;
    const float value_x = box.width - 24 - value_width;
    const float step = (box.height - 77) / 5;
    for (unsigned i = 0; i < 5; ++i) {
        float y = 72 + i * step;
        char value[48];
        if (values[i] < 0)
            strcpy(value, "—");
        else if (i == 3)
            snprintf(value, sizeof(value), "%u / %u MiB", a->telemetry.ram_used_mib, a->telemetry.ram_total_mib);
        else if (i == 4)
            strcpy(value, values[i] ? "Ethernet · Bağlı" : "Bağlantı yok");
        else
            snprintf(value, sizeof(value), i == 1 ? "%d °C" : "%%%d", values[i]);
        text_style(ui, card, (nui_rect){25, y, left - 27, step}, names[i], compact ? 12 : 15, INK, NUI_TEXT_BOLD);
        text_style(ui, card, (nui_rect){value_x, y, value_width, step}, value, compact ? 12 : 14, INK, NUI_TEXT_END);
        if (i != 4) {
            bar(ui, card, left, y + step * .5f - 5, fmaxf(1, value_x - left - 4), 11, values[i] * .01f);
            divider(ui, card, 24, y + step - 1, box.width - 48);
        }
    }
}

static nui_rect add_task(nui_rect list)
{
    const float w = list.width < 355 ? 113 : 136;
    return (nui_rect){list.x + list.width - w - CARD_PAD, list.y + 14, w, 37};
}

static void tasks(orbit_host *a, nui_context *ui, nui_handle root)
{
    nui_rect box = orbit_home_list(a), button = add_task(box);
    button.x -= box.x;
    button.y -= box.y;
    nui_handle card = heading(ui, root, box, "Görev Listesi", 1, button.x - HEADER_GAP);
    surface(ui, card, button, NUI_CRIMSON_ACTION, 9);
    text_style(ui, card, (nui_rect){button.x + 12 + BUTTON_ICON + 8, button.y, button.width - 2 * 12 - BUTTON_ICON - 8, button.height},
               "Görev Ekle", 14, INK, NUI_TEXT_FIT);
    if (a->home_editing) {
        surface(ui, card, (nui_rect){24, TASK_TOP, box.width - 48, 33}, NUI_CRIMSON_ACTION, 8);
        text(ui, card, 32, TASK_TOP, box.width - 64, 33, a->home_entry_bytes ? a->home_entry : "Görev adı · Enter",
             14, a->home_entry_bytes ? INK : MUTED);
        return;
    }
    if (!a->note_count) {
        text(ui, card, 25, TASK_TOP, box.width - 50, 35, "Henüz görev yok", 14, MUTED);
        return;
    }
    const float step = task_step(a);
    for (unsigned i = 0; i < orbit_home_rows(a) && i + a->note_scroll < a->note_count; ++i) {
        const orbit_note *note = &a->notes[a->note_count - i - a->note_scroll - 1];
        float y = TASK_TOP + i * step, badge_w = note->done == 2 ? 109 : 73;
        const float badge_x = box.width - badge_w - 13;
        enum nui_crimson_surface style = note->done == 1 ? NUI_CRIMSON_DONE :
                                         note->done == 2 ? NUI_CRIMSON_IN_PROGRESS : NUI_CRIMSON_WAITING;
        uint32_t ink = note->done == 1 ? 0x80dd9dffu : note->done == 2 ? 0xffa2aaffu : 0xc4cbdaffu;
        surface(ui, card, (nui_rect){26, y + (step - 22) * .5f, 22, 22},
                note->done == 1 ? NUI_CRIMSON_ACTIVE : NUI_CRIMSON_PANEL, 5);
        text(ui, card, 67, y, badge_x - 73, step, note->text, 15, INK);
        nui_rect badge = {badge_x, y + (step - 26) * .5f, badge_w, 26};
        surface(ui, card, badge, style, 8);
        text_style(ui, card, badge, note->done == 1 ? "Yapıldı" : note->done == 2 ? "Devam ediyor" : "Bekliyor",
                   12, ink, NUI_TEXT_CENTER);
        divider(ui, card, 24, y + step, box.width - 37);
    }
}

static void bottom_cards(orbit_host *a, nui_context *ui, nui_handle root)
{
    nui_rect disk = lower_card(a, 0), graph = lower_card(a, 1), actions = lower_card(a, 2);
    nui_handle storage = heading(ui, root, disk, "Depolama", 0, disk.width - 16);
    heading(ui, root, graph, "Performans", 0, graph.width - 16);
    heading(ui, root, actions, "Hızlı İşlemler", 0, actions.width - 16);
    char label[48], usage[16] = "—";
    disk_label(a, label);
    if (a->storage.total)
        snprintf(usage, sizeof(usage), "%%%.0f", disk_ratio(a) * 100);
    const float storage_y = fminf(77, disk.height - 61);
    text(ui, storage, 22, storage_y, disk.width - 87, 31, label, disk.width < 230 ? 12 : 15, INK);
    text_style(ui, storage, (nui_rect){disk.width - 65, storage_y, 48, 31}, usage, 15, INK, NUI_TEXT_END);
    bar(ui, storage, 22, fminf(123, disk.height - 27), disk.width - 39, 16, disk_ratio(a));
    for (unsigned i = 0; i < 4; ++i) {
        const nui_rect tile = quick_button(a, i);
        const float pad = tile.width < 128 ? 8 : 12;
        const float inset = pad + BUTTON_ICON + 8;
        if (!i && a->focus_mode)
            surface(ui, root, tile, NUI_CRIMSON_ACTIVE, 9);
        else
            panel(ui, root, tile, 0x181b22e6u, LINE, 9);
        text_style(ui, root, (nui_rect){tile.x + inset, tile.y, tile.width - inset - pad, tile.height},
                   quick[i], tile.width < 128 ? 12 : 13, INK, NUI_TEXT_FIT);
    }
}

static void desktop_time(orbit_host *a, nui_context *ui, nui_handle root)
{
    if (!a->clock_label[0])
        return;
    const nui_rect dock = orbit_dock_bounds(a);
    const float available = dock.x - SIDE - STRIP_GAP;
    if (available < 122) {
        // At narrow resolutions, use the clear strip below the dock.
        const float y = dock.y + dock.height + 4;
        text_style(ui, root, (nui_rect){SIDE, y, 60, 16}, a->clock_label,
                   12, INK, NUI_TEXT_BOLD | NUI_TEXT_FIT);
        text_style(ui, root, (nui_rect){width(a) * .5f, y, width(a) * .5f - SIDE, 16}, a->date_label,
                   12, INK, NUI_TEXT_END | NUI_TEXT_FIT);
        return;
    }

    const float date_width = fminf(190, available);
    const float y = dock.y, h = dock.height;
    const nui_rect clock = {SIDE, y, 118, h};
    const nui_rect date = {width(a) - SIDE - date_width, y, date_width, h};
    a->canvas.glass_sides[0] = surface(ui, root, clock, NUI_CRIMSON_PANEL, 18);
    a->canvas.glass_sides[1] = surface(ui, root, date, NUI_CRIMSON_PANEL, 18);
    panel(ui, root, (nui_rect){clock.x + 16, y + (h - 20) * .5f, 2, 20}, RED, 0, 1);
    text_style(ui, root, (nui_rect){clock.x + 28, y, clock.width - 40, h}, a->clock_label,
               25, INK, NUI_TEXT_BOLD | NUI_TEXT_FIT);
    const float lines = 19 + 16, date_y = y + (h - lines) * .5f;
    text_style(ui, root, (nui_rect){date.x + 16, date_y, date.width - 32, 19}, a->date_label,
               15, INK, NUI_TEXT_END | NUI_TEXT_BOLD | NUI_TEXT_FIT);
    text_style(ui, root, (nui_rect){date.x + 16, date_y + 19, date.width - 32, 16}, a->weekday_label,
               12, MUTED, NUI_TEXT_END | NUI_TEXT_FIT);
}

void orbit_home(orbit_host *a, nui_context *ui, nui_handle root)
{
    const float w = width(a), h = height(a);
    a->canvas.backdrop_end = a->canvas.wave_panel =
        panel(ui, root, (nui_rect){0, 0, w, h}, 0x58162e78u, 0, 0);
    panel(ui, root, (nui_rect){0, 0, w, 42}, 0x101116fau, 0, 0);
    divider(ui, root, 0, 41, w);
    const nui_rect brand = {73, 0, 145, 41};
    const float tray = fminf(446, w * .46f);
    const nui_rect idle = {w - tray, 6, 108, 30};
    char heading_text[48];
    snprintf(heading_text, sizeof(heading_text), "NopenOS  |  %s",
             a->home_room == HOME_DISPLAY ? "Ekran Ayarları" : a->home_room == HOME_SYSTEM ? "Sistem Ayarları" :
             orbit_files_title(a->home_room));
    text_style(ui, root, (nui_rect){brand.x, brand.y, 300, brand.height}, heading_text, 17, INK,
               NUI_TEXT_BOLD | NUI_TEXT_FIT);
    panel(ui, root, idle, 0x1a1d26ffu, LINE, 15);
    text_style(ui, root, idle,
               (a->burst.duration || a->shimmer_duration || orbit_update_room_busy(a))
                   ? "Etkin" : "Boşta · 0 FPS",
               12, 0xc8cfddffu, NUI_TEXT_CENTER);
    char battery[12];
    if (a->battery_percent == MAGMA_ORBIT_UNKNOWN)
        strcpy(battery, "—");
    else
        snprintf(battery, sizeof(battery), "%%%d", a->battery_percent);
    text(ui, root, w - 108, 0, 43, 42, battery, 14, INK);
    panel(ui, root, (nui_rect){w - 59, 12, 1, 19}, LINE, 0, 0);
    navigation(a, ui, root);
    if (a->home_room == HOME_UPDATES) {
        orbit_update_room(a, ui, root, dashboard(a));
    } else if (a->home_room == HOME_SYSTEM) {
        orbit_settings_system_view(a, ui, root, dashboard(a));
    } else if (a->home_room == HOME_DISPLAY) {
        orbit_settings_display_view(a, ui, root, dashboard(a));
    } else if (orbit_files_room(a->home_room)) {
        orbit_files_view(a, ui, root, dashboard(a));
    } else {
        hardware(a, ui, root);
        tasks(a, ui, root);
        bottom_cards(a, ui, root);
    }
    desktop_time(a, ui, root);
}

void orbit_dock(orbit_host *a, nui_context *ui, nui_handle root)
{
    const nui_rect dock = orbit_dock_bounds(a);
    const char *names[] = {"Ev", "Nopenium", "Windows", "Android", "Üs"};
    unsigned selected = a->model.mode == ORBIT_REALM ? (a->model.realm == 2 ? 2u : 3u) :
                        a->model.mode == ORBIT_SHELL ? 4u : a->model.mode == ORBIT_COCKPIT ? 0u : 1u;
    a->canvas.glass_panel = surface(ui, root, dock, NUI_CRIMSON_PANEL, STRIP_HEIGHT * .5f);
    for (unsigned i = 0; i < 5; ++i) {
        nui_rect cell = orbit_dock_item(a, i);
        if (selected == i)
            surface(ui, root, (nui_rect){cell.x + 1, cell.y, cell.width - 15, 40}, NUI_CRIMSON_ACTIVE, 20);
        const float text_x = cell.width < 100 ? 39 : 49;
        text_style(ui, root, (nui_rect){cell.x + text_x, cell.y, cell.width - text_x - 6, cell.height},
                   names[i], dock.width < 650 ? 13 : 15, selected == i ? INK : 0xdbe0ebffu, NUI_TEXT_FIT);
    }
    const nui_rect launcher = orbit_home_launcher(a);
    panel(ui, root, (nui_rect){launcher.x, launcher.y + 9, 1, 23}, LINE, 0, 0);
}

void orbit_dock_icons(orbit_host *a)
{
    preview_canvas *canvas = &a->canvas;
    const nui_rect screen = {0, 0, width(a), height(a)};
    const enum nui_icon icons[] = {NUI_ICON_HOME, NUI_ICON_ORBIT, NUI_ICON_WINDOWS,
                                  NUI_ICON_ANDROID, NUI_ICON_TERMINAL};
    unsigned selected = a->model.mode == ORBIT_REALM ? (a->model.realm == 2 ? 2u : 3u) :
                        a->model.mode == ORBIT_SHELL ? 4u : a->model.mode == ORBIT_COCKPIT ? 0u : 1u;
    for (unsigned i = 0; i < 5; ++i) {
        nui_rect cell = orbit_dock_item(a, i);
        canvas_icon(canvas, screen, icons[i], cell.x + (cell.width < 100 ? 12 : 19), cell.y + (cell.height - ICON_SIZE) * .5f, ICON_SIZE, selected == i ? INK : MUTED);
    }
    nui_rect launcher = orbit_home_launcher(a);
    canvas_icon(canvas, screen, NUI_ICON_GRID, launcher.x + (launcher.width - 20) * .5f + 3,
                launcher.y + (launcher.height - ICON_SIZE) * .5f, ICON_SIZE, INK);
}

static void icons(orbit_host *a, nui_rect screen)
{
    preview_canvas *c = &a->canvas;
    const float w = width(a);
    const int charge = a->battery_percent;
    const enum nui_path_icon battery = charge < 0 ? NUI_PATH_ICON_BATTERY_0 :
        charge >= 70 ? NUI_PATH_ICON_BATTERY_3 : charge >= 35 ? NUI_PATH_ICON_BATTERY_2 :
        charge >= 10 ? NUI_PATH_ICON_BATTERY_1 : NUI_PATH_ICON_BATTERY_0;
    const enum nui_path_icon vol_icon = a->settings.muted || !a->settings.volume ? NUI_PATH_ICON_VOLUME_0 :
        a->settings.volume < 35 ? NUI_PATH_ICON_VOLUME_1 :
        a->settings.volume < 70 ? NUI_PATH_ICON_VOLUME_2 : NUI_PATH_ICON_VOLUME_3;
    const enum nui_path_icon status[] = {NUI_PATH_ICON_WIFI_3, vol_icon, NUI_PATH_ICON_BELL,
                                        battery, NUI_PATH_ICON_POWER};
    const int right[] = {316, 272, 228, 143, 40};
    const unsigned pop_map[] = {ORBIT_POPOVER_NET, ORBIT_POPOVER_AUDIO, ORBIT_POPOVER_NOTIFY, 0, ORBIT_POPOVER_POWER};
    for (unsigned i = 0; i < sizeof(status) / sizeof(*status); ++i) {
        uint32_t col = (pop_map[i] && a->settings.popover == pop_map[i]) ? RED : INK;
        canvas_icon_path(c, screen, status[i], w - right[i], 11, ICON_SIZE, col);
    }
    const enum nui_icon nav[] = {NUI_ICON_HOME, NUI_ICON_SYNC, NUI_ICON_DOCUMENT, NUI_ICON_PHOTO,
                                 NUI_ICON_DOWNLOAD, NUI_ICON_MUSIC, NUI_ICON_VIDEO};
    float step = sidebar_step(a), y = top(a) - 1 + NAV_TOP;
    for (unsigned i = 0; i < sizeof(nav) / sizeof(*nav); ++i)
        canvas_icon(c, screen, nav[i], SIDE + CARD_PAD + 4, y + i * step + (step - ICON_SIZE) * .5f, ICON_SIZE,
                    i == a->home_room ? INK : MUTED);
    canvas_icon(c, screen, NUI_ICON_DRIVE, SIDE + CARD_PAD + 4, y + 7 * step + 74, ICON_SIZE,
                a->home_room == ORBIT_ROOM_DATA ? INK : MUTED);
    if (orbit_files_room(a->home_room))
        orbit_files_icons(a, screen);
    if (a->home_room || a->settings.locked)
        return;
    const nui_rect pop = orbit_settings_popover_bounds(a);
    const nui_rect boxes[] = {hardware_box(a), orbit_home_list(a), lower_card(a, 0), lower_card(a, 1), lower_card(a, 2)};
    const enum nui_icon headers[] = {NUI_ICON_CHIP, NUI_ICON_TASKS, NUI_ICON_DATABASE, NUI_ICON_PULSE, NUI_ICON_BOLT};
    for (unsigned i = 0; i < 5; ++i) {
        float ix = boxes[i].x + (i < 2 ? 28 : 25), iy = boxes[i].y + (i < 2 ? 22 : 17);
        if (!pop.width || !contains(pop, ix + 10, iy + 10))
            canvas_icon(c, screen, headers[i], ix, iy, 20, RED);
    }
    nui_rect button = add_task(boxes[1]);
    float px = button.x + 12, py = button.y + (button.height - BUTTON_ICON) * .5f;
    if (!pop.width || !contains(pop, px + BUTTON_ICON * .5f, py + BUTTON_ICON * .5f))
        canvas_icon(c, screen, NUI_ICON_PLUS, px, py, BUTTON_ICON, INK);
    if (!a->home_editing)
        for (unsigned i = 0; i < orbit_home_rows(a) && i + a->note_scroll < a->note_count; ++i)
            if (a->notes[a->note_count - i - a->note_scroll - 1].done == 1) {
                float cx = boxes[1].x + 29, cy = boxes[1].y + TASK_TOP + (i + .5f) * task_step(a) - 8;
                if (!pop.width || !contains(pop, cx + 8, cy + 8))
                    canvas_icon(c, screen, NUI_ICON_CHECK, cx, cy, 16, INK);
            }
    const enum nui_icon controls[] = {NUI_ICON_FOCUS, NUI_ICON_DISPLAY, NUI_ICON_SETTINGS, NUI_ICON_SYNC};
    for (unsigned i = 0; i < 4; ++i) {
        nui_rect tile = quick_button(a, i);
        float tx = tile.x + (tile.width < 128 ? 8 : 12), ty = tile.y + (tile.height - BUTTON_ICON) * .5f;
        if (!pop.width || !contains(pop, tx + BUTTON_ICON * .5f, ty + BUTTON_ICON * .5f))
            canvas_icon(c, screen, controls[i], tx, ty, BUTTON_ICON, INK);
    }
}

static void inspect_bounds(void *user, const nui_paint_item_v3 *item)
{
    preview_canvas *canvas = user;
    if (item->base.item.kind == NUI_PANEL || item->base.item.kind == NUI_GRID) {
        nui_rect box = item->base.item.bounds, clip = item->base.item.clip;
        float s = canvas->scale;
        canvas_outline(canvas, (nui_rect){box.x*s,box.y*s,box.width*s,box.height*s},
                       (nui_rect){clip.x*s,clip.y*s,clip.width*s,clip.height*s}, 0x59d8ef85u);
    }
}

void orbit_home_effects(orbit_host *a)
{
    preview_canvas *c = &a->canvas;
    float s = orbit_ui_scale(a);
    nui_rect screen = {0, 0, width(a), height(a)};
    nui_rect graph = lower_card(a, 1);
    if (!a->home_room)
        canvas_sparkline(c, (nui_rect){(graph.x + 16)*s, (graph.y + 66)*s, (graph.width - 32)*s,
                                     fmaxf(6, graph.height - 78)*s}, a->cpu_history, 32, RED);
    icons(a, screen);
    if (a->home_room == HOME_UPDATES)
        orbit_update_room_effects(a, dashboard(a));
    else if (a->home_room == HOME_SYSTEM)
        orbit_settings_system_effects(a, dashboard(a));
    else if (a->home_room == HOME_DISPLAY)
        orbit_settings_display_effects(a, dashboard(a));
    nui_rect dock = orbit_dock_bounds(a);
    canvas_glow(c, (nui_rect){(dock.x + 25)*s, (dock.y + dock.height)*s, (dock.width - 50)*s, 1},
                (nui_rect){0,(dock.y + dock.height)*s,a->width,11*s}, c->pil_tasarrufu ? 2 : 4, 0xe5192658u);
    if (a->shimmer_duration && a->frame_time >= a->shimmer_started) {
        nui_rect list = orbit_home_list(a);
        canvas_shimmer(c, (nui_rect){(list.x + 24)*s, (list.y + TASK_TOP)*s, (list.width - 48)*s, 33*s},
                       (float)(a->frame_time - a->shimmer_started) / a->shimmer_duration);
    }
    if (!a->focus_mode)
        canvas_particles(c, &a->burst, a->frame_time);
    orbit_settings_popover_effects(a, screen);
    if (a->devtools) {
        VkRect2D damage = a->gpu_damage.rect;
        nui_rect heat = {damage.offset.x, damage.offset.y, damage.extent.width, damage.extent.height};
        canvas_fill(c, heat, (nui_rect){0, 0, a->width, a->height}, 0, 0xe5192635u);
        canvas_outline(c, heat, (nui_rect){0, 0, a->width, a->height}, 0xff6c70e0u);
        nui_visit_v3(a->ui, inspect_bounds, c);
        nui_rect header = {a->width * .5f - 190, 51, 380, 24};
        canvas_fill(c, header, (nui_rect){0, 0, a->width, a->height}, 5, 0x182331ffu);
        char line[128];
        snprintf(line, sizeof(line), "%u çizim  ·  %.3f ms  ·  %s", nui_vk_draw_calls(a->vk),
                 a->layout_ms, (a->burst.duration || a->shimmer_duration || orbit_update_room_busy(a)) ? "Etkin" : "Boşta · 0 FPS");
        header.x += 10;
        canvas_hud_text(c, header, line, 0xc5eff7ffu);
    }
}

void orbit_home_sample(orbit_host *a)
{
    float sample = a->telemetry.cpu < 0 ? a->cpu_history[31] : a->telemetry.cpu * .01f;
    if (sample != a->cpu_history[31]) {
        memmove(a->cpu_history, a->cpu_history + 1, 31 * sizeof(*a->cpu_history));
        a->cpu_history[31] = sample;
        if (!a->home_room)
            a->model.changed = 1;
    }
    magma_orbit_storage storage = {0};
    magma_orbit_storage_read(a->data_path, &storage);
    if (storage.used != a->storage.used || storage.total != a->storage.total) {
        a->storage = storage;
        a->model.changed = 1;
    }
    int battery = magma_orbit_battery_percent();
    if (battery != a->battery_percent) {
        a->battery_percent = battery;
        a->model.changed = 1;
    }
    time_t now = time(NULL);
    struct tm clock;
    static const char *const months[] = {"Ocak","Şubat","Mart","Nisan","Mayıs","Haziran",
                                         "Temmuz","Ağustos","Eylül","Ekim","Kasım","Aralık"};
    static const char *const days[] = {"Pazar","Pazartesi","Salı","Çarşamba","Perşembe","Cuma","Cumartesi"};
    char time_label[8] = "", date_label[40] = "", weekday[16] = "";
    if (localtime_r(&now, &clock)) {
        snprintf(time_label, sizeof(time_label), "%02d:%02d",
                 (int)((unsigned)clock.tm_hour % 24), (int)((unsigned)clock.tm_min % 60));
        snprintf(date_label, sizeof(date_label), "%d %s %d", clock.tm_mday,
                 months[clock.tm_mon], clock.tm_year + 1900);
        snprintf(weekday, sizeof(weekday), "%s", days[clock.tm_wday]);
    }
    if (strcmp(time_label, a->clock_label) || strcmp(date_label, a->date_label) ||
        strcmp(weekday, a->weekday_label)) {
        strcpy(a->clock_label, time_label);
        strcpy(a->date_label, date_label);
        strcpy(a->weekday_label, weekday);
        a->model.changed = 1;
    }
}

int orbit_home_click(orbit_host *a, float x, float y, uint32_t action)
{
    const float s = orbit_ui_scale(a);
    x /= s;
    y /= s;
    if (action != NPI_UP && action != NPI_MIDDLE)
        return 0;
    if (orbit_settings_popover_click(a, x, y, action))
        return 1;
    if (action == NPI_UP && y < 44) {
        const unsigned pops[4] = {ORBIT_POPOVER_NET, ORBIT_POPOVER_AUDIO, ORBIT_POPOVER_NOTIFY, ORBIT_POPOVER_POWER};
        for (unsigned i = 0; i < 4; ++i) {
            if (contains(orbit_home_status_item(a, i), x, y)) {
                orbit_settings_popover_toggle(a, pops[i]);
                return 1;
            }
        }
        orbit_settings_popover_close(a);
        return 0;
    }
    float step = sidebar_step(a);
    if (action == NPI_UP && contains((nui_rect){SIDE, top(a) - 1 + NAV_TOP, sidebar(a), 7 * step}, x, y)) {
        open_room(a, (unsigned)((y - top(a) + 1 - NAV_TOP) / step));
        return 1;
    }
    if (action == NPI_UP && contains(orbit_home_data_item(a), x, y)) {
        open_room(a, ORBIT_ROOM_DATA);
        return 1;
    }
    if (a->home_room == HOME_UPDATES)
        return orbit_update_room_click(a, dashboard(a), x, y, action);
    if (a->home_room == HOME_SYSTEM)
        return orbit_settings_system_click(a, dashboard(a), x, y, action);
    if (a->home_room == HOME_DISPLAY)
        return orbit_settings_display_click(a, dashboard(a), x, y, action);
    if (orbit_files_room(a->home_room))
        return orbit_files_click(a, x, y, action);
    nui_rect list = orbit_home_list(a);
    if (contains(list, x, y)) {
        if (action == NPI_UP && contains(add_task(list), x, y)) {
            a->home_editing ^= 1;
            a->shimmer_started = orbit_time();
            a->shimmer_duration = a->home_editing && !a->focus_mode ? 320 : 0;
            return 1;
        }
        if (!a->home_editing && y >= list.y + TASK_TOP) {
            float row_height = task_step(a);
            unsigned row = (unsigned)((y - list.y - TASK_TOP) / row_height);
            if (row >= orbit_home_rows(a) || row + a->note_scroll >= a->note_count)
                return 1;
            if (action == NPI_MIDDLE) {
                orbit_note_active(a, row);
            } else {
                orbit_note_toggle(a, row);
                if (a->notes[a->note_count - row - a->note_scroll - 1].done == 1 && !a->focus_mode)
                    a->burst = (nui_particle_burst){
                        .bounds = {(list.x + 24)*s, (list.y + TASK_TOP + row * row_height)*s,
                                   (list.width - 37)*s, row_height*s},
                        .started = orbit_time(), .seed = (uint32_t)a->frame_time, .duration = 350
                    };
            }
        }
        return 1;
    }
    if (action == NPI_UP)
        for (unsigned i = 0; i < 4; ++i) {
            if (!contains(quick_button(a, i), x, y))
                continue;
            if (!i) {
                a->focus_mode ^= 1u;
                a->burst.duration = 0;
            } else {
                const unsigned room[] = {0, HOME_DISPLAY, HOME_SYSTEM, HOME_UPDATES};
                open_room(a, room[i]);
            }
            return 1;
        }
    return 0;
}
