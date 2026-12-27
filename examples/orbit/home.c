#define _POSIX_C_SOURCE 200809L
#include "orbit.h"
#include "utf8.h"
#include "home_icons.h"

#include <dirent.h>
#include <fcntl.h>

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/utsname.h>

#define INK 0xf2f4f8ffu
#define MUTED 0x8b93a6ffu
#define RED 0xe51926ffu
#define CARD 0x14161dffu
#define LINE 0x262a36ffu
#define ICON_INK 0xa1a9beffu
#define ICON_ACCENT 0xf17b84ffu

enum { SIDE = 16, TOP = 81, GAP = 14, ROW_HEIGHT = 36 };
static float sidebar(const orbit_host *a)
{
    return fminf(218, fmaxf(152, a->width * .18f));
}

static nui_rect dashboard(const orbit_host *a)
{
    float x = SIDE + sidebar(a) + GAP;
    return (nui_rect){x, TOP, a->width - x - SIDE, a->height - TOP - 87};
}

static float top_height(const orbit_host *a)
{
    float height = dashboard(a).height;
    return fminf(322, fminf(height * .62f, height - 154));
}

nui_rect orbit_home_list(const orbit_host *a)
{
    nui_rect grid = dashboard(a);
    float half = (grid.width - GAP) * .5f;
    return (nui_rect){grid.x + half + GAP, grid.y, half, top_height(a)};
}

unsigned orbit_home_rows(const orbit_host *a)
{
    return (unsigned)fmaxf(0, floorf((top_height(a) - 64) / ROW_HEIGHT));
}

static nui_rect performance(const orbit_host *a)
{
    nui_rect grid = dashboard(a);
    float width = (grid.width - 2 * GAP) / 3;
    float top = grid.y + top_height(a) + GAP;
    return (nui_rect){grid.x + width + GAP, top, width, grid.height - top_height(a) - GAP};
}

static float sidebar_step(const orbit_host *a)
{
    return fminf(38, (dashboard(a).height - 126) / 7);
}

static nui_rect quick_area(const orbit_host *a)
{
    nui_rect graph = performance(a);
    return (nui_rect){graph.x + graph.width + GAP + 12, graph.y + 44,
                      graph.width - 24, graph.height - 56};
}

nui_rect orbit_home_launcher(const orbit_host *a)
{
    float dock = orbit_dock_width(a);
    return (nui_rect){(a->width + dock) * .5f + 10, a->height - 65, 44, 40};
}

static void style(nui_context *ui, nui_handle item, uint32_t fill, uint32_t edge, float radius)
{
    nui_set_style(ui, item, &(nui_style){
        .mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH | NUI_STYLE_RADIUS,
        .background = fill, .border = edge, .border_width = edge ? 1 : 0, .radius = radius
    });
    nui_set_appearance(ui, item, &(nui_appearance){
        .version = 1, .corner = {radius, radius, radius, radius}
    });
}

static nui_handle panel(nui_context *ui, nui_handle parent, nui_rect box, uint32_t fill, uint32_t edge, float radius)
{
    nui_handle node = orbit_item(ui, parent, NUI_PANEL, box, NULL, NUI_BODY, NUI_TONE_AUTO);
    style(ui, node, fill, edge, radius);
    return node;
}

static nui_handle text(nui_context *ui, nui_handle parent, float x, float y, float width, float height,
                 const char *label, float font, uint32_t color)
{
    nui_handle node = orbit_item(ui, parent, NUI_TEXT, (nui_rect){x, y, width, height}, label, NUI_BODY, NUI_TONE_AUTO);
    nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_FOREGROUND | NUI_STYLE_FONT_SIZE, .foreground = color, .font_size = font
    });
    return node;
}

static void bar(nui_context *ui, nui_handle card, float x, float y, float width, float height, float fraction)
{
    width = fmaxf(0, width);
    panel(ui, card, (nui_rect){x, y, width, height}, LINE, 0, height * .5f);
    if (fraction > 0)
        panel(ui, card, (nui_rect){x, y, width * fminf(1, fraction), height}, RED, 0, height * .5f);
}

static const char *const links[] = {
    "Ev", "Güncelleme Odası", "Belgeler", "Fotoğraflar", "İndirilenler", "Müzik", "Videolar"
};
static const char *const quick[] = {"Odak Modu", "Ekran Ayarları", "Sistem Ayarları", "Güncellemeler"};

enum { HOME_UPDATES = 1, HOME_DOCUMENTS = 2, HOME_FILES_LAST = 6, HOME_DISPLAY = 7, HOME_SYSTEM = 8 };

static void open_room(orbit_host *a, unsigned room)
{
    a->home_room = room;
    a->home_editing = 0;
    a->shimmer_duration = a->burst.duration = 0;
    a->home_files = 0;
    if (!a->data_path || room < HOME_DOCUMENTS || room > HOME_FILES_LAST)
        return;
    const char *folders[] = {"Belgeler", "Fotoğraflar", "İndirilenler", "Müzik", "Videolar"};
    int disk = open(a->data_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (disk < 0)
        return;
    int user = openat(disk, "user-2100", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    close(disk);
    if (user < 0)
        return;
    int fd = openat(user, folders[room - HOME_DOCUMENTS], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    close(user);
    if (fd < 0)
        return;
    DIR *folder = fdopendir(fd);
    if (!folder) {
        close(fd);
        return;
    }
    struct dirent *entry;
    while (a->home_files < sizeof(a->home_file) / sizeof(*a->home_file) && (entry = readdir(folder))) {
        size_t length = strlen(entry->d_name);
        if (*entry->d_name != '.' && length < sizeof(*a->home_file) &&
            nui_utf8_line(entry->d_name, (uint32_t)length))
            memcpy(a->home_file[a->home_files++], entry->d_name, length + 1);
    }
    closedir(folder);
}

static void room_view(orbit_host *a, nui_context *ui, nui_handle root)
{
    nui_rect box = dashboard(a);
    nui_handle view = panel(ui, root, box, CARD, LINE, 16);
    const char *title = a->home_room <= HOME_FILES_LAST ? links[a->home_room] :
                        a->home_room == HOME_DISPLAY ? "Ekran Ayarları" : "Sistem Ayarları";
    text(ui, view, 18, 14, box.width - 100, 34, title, 19, INK);
    panel(ui, view, (nui_rect){box.width - 75, 16, 58, 28}, LINE, 0, 7);
    text(ui, view, box.width - 63, 16, 40, 28, "Geri", 13, INK);
    char details[120];
    if (a->home_room == HOME_DISPLAY) {
        snprintf(details, sizeof(details), "Çözünürlük   %u × %u", a->width, a->height);
        text(ui, view, 18, 65, box.width - 32, 28, details, 14, INK);
        panel(ui, view, (nui_rect){18, 107, 218, 35}, LINE, 0, 7);
        text(ui, view, 28, 107, 208, 35,
             a->canvas.pil_tasarrufu ? "Pil tasarrufu açık" : "Pil tasarrufu kapalı", 13, INK);
    } else if (a->home_room == HOME_SYSTEM) {
        panel(ui, view, (nui_rect){18, 107, 218, 35}, LINE, 0, 7);
        text(ui, view, 28, 107, 208, 35, a->devtools ? "DevTools açık" : "DevTools kapalı", 13, INK);
    } else if (a->home_room == HOME_UPDATES) {
        struct utsname info;
        if (!uname(&info)) {
            snprintf(details, sizeof(details), "Çekirdek   %.64s", info.release);
            text(ui, view, 18, 65, box.width - 32, 28, details, 14, INK);
        }
        text(ui, view, 18, 106, box.width - 32, 29, "Güncelleme yönetimi · Üs", 13, MUTED);
    } else if (!a->home_files) {
        text(ui, view, 18, 65, box.width - 32, 28, a->storage.total ? "Klasör boş veya erişilemiyor" : "NOPEN_DATA bağlı değil",
             13, MUTED);
    } else {
        unsigned rows = (unsigned)((box.height - 70) / 26);
        for (unsigned i = 0; i < a->home_files && i < rows; ++i)
            text(ui, view, 18, 62 + i * 26, box.width - 34, 26, a->home_file[i], 13, INK);
    }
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
    float width = sidebar(a), height = dashboard(a).height;
    nui_handle nav = panel(ui, root, (nui_rect){SIDE, TOP, width, height}, CARD, LINE, 16);
    text(ui, nav, 16, 10, width - 27, 24, "Nopenium", 15, INK);
    text(ui, nav, 16, 33, width - 27, 19, "Kullanıcı", 12, MUTED);
    float step = sidebar_step(a);
    float top = 60;
    for (unsigned i = 0; i < sizeof(links) / sizeof(*links); ++i) {
        if (i == a->home_room)
            panel(ui, nav, (nui_rect){10, top + 1, width - 20, step - 3}, RED, 0, 9);
        text(ui, nav, 41, top, width - 52, step, links[i], width < 165 ? 11 : 13, i == a->home_room ? INK : MUTED);
        top += step;
    }
    char label[48];
    disk_label(a, label);
    text(ui, nav, 16, height - 63, width - 30, 17, "Diskler", 11, MUTED);
    text(ui, nav, 16, height - 47, width - 30, 19, "NOPEN_DATA", 12, INK);
    text(ui, nav, 16, height - 29, width - 30, 17, label, 11, MUTED);
    bar(ui, nav, 16, height - 11, width - 32, 4, disk_ratio(a));
}

static nui_handle card(nui_context *ui, nui_handle grid, uint32_t row, uint32_t column, uint32_t span)
{
    nui_handle node = 0;
    if (nui_node_create(ui, NUI_PANEL, &node) != NUI_OK ||
        nui_set_layout(ui, node, &(nui_layout_options){.row = row, .column = column}) != NUI_OK ||
        nui_grid_span(ui, node, 1, span) != NUI_OK || nui_append(ui, grid, node) != NUI_OK)
        return 0;
    style(ui, node, CARD, LINE, 16);
    return node;
}

static void hardware(orbit_host *a, nui_context *ui, nui_handle card, float width, float height)
{
    text(ui, card, 37, 10, width - 52, 32, "Donanım Durumu", 17, INK);
    const char *names[] = {"CPU", "Sıcaklık", "GPU", "RAM", "Ağ"};
    int values[] = {a->telemetry.cpu, a->telemetry.temperature, a->telemetry.gpu,
                    a->telemetry.ram_total_mib ? (int)(100.0 * a->telemetry.ram_used_mib / a->telemetry.ram_total_mib) : -1,
                    a->telemetry.network};
    const float label_width = width < 270 ? 53 : 76;
    const float value_width = width < 270 ? 67 : 120;
    const float left = 16 + label_width, value_x = width - 16 - value_width;
    float step = (height - 54) / 5;
    for (unsigned i = 0; i < 5; ++i) {
        float y = 43 + i * step;
        char value[48];
        if (values[i] < 0)
            strcpy(value, width < 270 ? "—" : "Ölçüm yok");
        else if (i == 3 && width >= 270)
            snprintf(value, sizeof(value), "%u / %u MiB", a->telemetry.ram_used_mib, a->telemetry.ram_total_mib);
        else if (i == 4)
            strcpy(value, values[i] ? "Bağlı" : width < 270 ? "Yok" : "Bağlantı yok");
        else
            snprintf(value, sizeof(value), i == 1 ? "%d °C" : "%d%%", values[i]);
        text(ui, card, 16, y, label_width, step, names[i], width < 270 ? 11 : 13, INK);
        nui_handle reading = text(ui, card, value_x, y, value_width, step, value, width < 270 ? 10 : 12, MUTED);
        nui_set_appearance(ui, reading, &(nui_appearance){.version = 1, .flags = NUI_TEXT_END | NUI_ELLIPSIS});
        float fraction = i == 4 ? (float)values[i] : values[i] * .01f;
        bar(ui, card, left, y + step * .5f - 3, value_x - left - 10, 6, fraction);
    }
}

static void tasks(orbit_host *a, nui_context *ui, nui_handle card, float width)
{
    float button = width < 250 ? 81 : 112;
    text(ui, card, 37, 10, width - button - 45, 32, "Görev Listesi", width < 250 ? 12 : 17, INK);
    panel(ui, card, (nui_rect){width - button - 12, 12, button, 28}, 0x35191fff, 0x66222cff, 8);
    text(ui, card, width - button - 7, 12, button - 4, 28, width < 250 ? "+ Görev" : "+ Görev Ekle",
         12, INK);
    if (a->home_editing) {
        panel(ui, card, (nui_rect){12, 57, width - 24, 33}, 0x191d26ffu, RED, 7);
        text(ui, card, 19, 57, width - 38, 33, a->home_entry_bytes ? a->home_entry : "Görev adı · Enter", 13,
             a->home_entry_bytes ? INK : MUTED);
        return;
    }
    if (!a->note_count) {
        text(ui, card, 16, 61, width - 32, 28, "Henüz görev yok", 13, MUTED);
        return;
    }
    for (unsigned i = 0; i < orbit_home_rows(a) && i + a->note_scroll < a->note_count; ++i) {
        const orbit_note *note = &a->notes[a->note_count - i - a->note_scroll - 1];
        float y = 58 + i * ROW_HEIGHT;
        uint32_t fill = note->done == 1 ? 0x1c3531ff : note->done == 2 ? 0x422e1aff : 0x262a36ff;
        uint32_t ink = note->done == 1 ? 0x93dac0ff : note->done == 2 ? 0xf6c785ff : MUTED;
        panel(ui, card, (nui_rect){16, y + 7, 19, 19}, note->done == 1 ? RED : LINE, 0, 5);
        if (note->done == 1)
            text(ui, card, 19, y, 15, 32, "✓", 13, INK);
        text(ui, card, 45, y, width - 146, 32, note->text, 13, INK);
        panel(ui, card, (nui_rect){width - 94, y + 5, 81, 23}, fill, 0, 11);
        text(ui, card, width - 88, y + 5, 75, 23,
             note->done == 1 ? "Yapıldı" : note->done == 2 ? "Devam ediyor" : "Bekliyor", 10, ink);
    }
}

static void quick_grid(orbit_host *a, nui_context *ui, nui_handle actions)
{
    const float gap = 8;
    nui_rect area = quick_area(a);
    nui_handle grid = orbit_item(ui, actions, NUI_GRID, (nui_rect){12, 44, area.width, area.height},
                                 NULL, NUI_BODY, NUI_TONE_AUTO);
    nui_set_layout(ui, grid, &(nui_layout_options){.rows = 2, .columns = 2, .gap = gap});
    nui_track even[] = {{NUI_TRACK_FR, 1}, {NUI_TRACK_FR, 1}};
    nui_grid_tracks(ui, grid, even, even);
    float width = (area.width - gap) * .5f, height = (area.height - gap) * .5f;
    for (unsigned i = 0; i < 4; ++i) {
        nui_handle tile = card(ui, grid, i / 2, i % 2, 1);
        style(ui, tile, (i == 0 && a->focus_mode) ? 0x46232dffu : 0x1b1e28ffu, 0x292c3affu, 9);
        if (width < 81) {
            const char *first[] = {"Odak", "Ekran", "Sistem", "Güncelle"};
            const char *second[] = {"Modu", "Ayarları", "Ayarları", ""};
            text(ui, tile, 5, height * .42f, width - 9, height * .25f, first[i], 9, INK);
            text(ui, tile, 5, height * .70f, width - 9, height * .25f, second[i], 9, INK);
        } else {
            text(ui, tile, 11, height * .48f, width - 17, height * .42f, quick[i], 11, INK);
        }
    }
}

void orbit_home(orbit_host *a, nui_context *ui, nui_handle root)
{
    /* Position the header and navigation over the background, then lay out the
       dashboard with six shared fraction columns and two independent rows. */
    a->canvas.backdrop_end = a->canvas.wave_panel =
        panel(ui, root, (nui_rect){0, 0, a->width, a->height}, 0x58162e4au, 0, 0);
    panel(ui, root, (nui_rect){16, 14, 33, 33}, RED, 0, 9);
    text(ui, root, 59, 14, 150, 33, "NopenOS | Ev", 16, INK);
    text(ui, root, a->width * .5f - 70, 14, 148, 33, a->clock_label, 12, MUTED);
    panel(ui, root, (nui_rect){a->width - 283, 15, 102, 31}, CARD, LINE, 15);
    text(ui, root, a->width - 274, 15, 94, 31, (a->burst.duration || a->shimmer_duration) ? "Etkin" : "Boşta · 0 FPS", 11, MUTED);
    char battery[12];
    if (a->battery_percent == MAGMA_ORBIT_UNKNOWN)
        strcpy(battery, "—%");
    else
        snprintf(battery, sizeof(battery), "%d%%", a->battery_percent);
    text(ui, root, a->width - 79, 15, 52, 31, battery, 12, INK);
    navigation(a, ui, root);
    if (a->home_room) {
        room_view(a, ui, root);
    } else {
        nui_rect area = dashboard(a);
        nui_handle grid = orbit_item(ui, root, NUI_GRID, area, NULL, NUI_BODY, NUI_TONE_AUTO);
        nui_set_layout(ui, grid, &(nui_layout_options){.rows = 2, .columns = 6, .gap = GAP});
        nui_track rows[] = {{NUI_TRACK_PX, top_height(a)}, {NUI_TRACK_FR, 1}};
        nui_track columns[] = {{NUI_TRACK_FR, 1}, {NUI_TRACK_FR, 1}, {NUI_TRACK_FR, 1},
                              {NUI_TRACK_FR, 1}, {NUI_TRACK_FR, 1}, {NUI_TRACK_FR, 1}};
        nui_grid_tracks(ui, grid, rows, columns);
        nui_handle status = card(ui, grid, 0, 0, 3), list = card(ui, grid, 0, 3, 3);
        nui_handle storage = card(ui, grid, 1, 0, 2), graph = card(ui, grid, 1, 2, 2);
        nui_handle actions = card(ui, grid, 1, 4, 2);
        float wide = (area.width - GAP) * .5f, narrow = (area.width - 2 * GAP) / 3;
        hardware(a, ui, status, wide, top_height(a));
        tasks(a, ui, list, wide);
        text(ui, storage, 37, 8, narrow - 44, 30, "Depolama", 15, INK);
        text(ui, storage, 15, 43, narrow - 25, 22, "NOPEN_DATA", 12, INK);
        char label[48];
        disk_label(a, label);
        float lower_height = performance(a).height;
        char usage[16];
        if (a->storage.total)
            snprintf(usage, sizeof(usage), "%.0f%%", disk_ratio(a) * 100);
        else
            strcpy(usage, "—%");
        float usage_y = fminf(69, lower_height - 51);
        text(ui, storage, 15, usage_y, narrow - 25, 27, usage, 21, INK);
        bar(ui, storage, 15, usage_y + 30, narrow - 30, 10, disk_ratio(a));
        if (lower_height >= 124)
            text(ui, storage, 15, usage_y + 47, narrow - 25, 22, label, 12, MUTED);
        text(ui, graph, 37, 8, narrow - 44, 30, "Performans", 15, INK);
        text(ui, graph, 15, 36, narrow - 25, 20, "CPU", 11, MUTED);
        text(ui, actions, 37, 8, narrow - 44, 30, "Hızlı İşlemler", 15, INK);
        quick_grid(a, ui, actions);
    }
    float dock_width = orbit_dock_width(a), cell = dock_width / 5;
    float x = (a->width - dock_width) * .5f, y = a->height - 65;
    nui_handle dock = panel(ui, root, (nui_rect){x, y - 5, dock_width, 50}, CARD, LINE, 18);
    a->canvas.glass_panel = dock;
    panel(ui, dock, (nui_rect){6, 5, cell - 12, 40}, RED, 0, 13);
    panel(ui, root, orbit_home_launcher(a), CARD, LINE, 13);
    const char *names[] = {"Ev", "Nopenium", "Windows", "Android", "Üs"};
    for (unsigned i = 0; i < 5; ++i)
        text(ui, dock, i * cell + cell * .26f, 6, cell * .74f, 38, names[i], 13, i == 0 ? INK : MUTED);
}

static void icons(orbit_host *a, nui_rect screen)
{
    preview_canvas *c = &a->canvas;
    float x = a->width - 167, y = 30;
    /* Network arc, speaker, notification bell, battery and power. */
    const float strokes[][5] = {
        {0,-3,5,-7,0},{5,-7,11,-3,0},{3,0,5,-2,0},{5,-2,8,0,0},{5,3,6,3,0},
        {0,-2,3,-2,1},{3,-2,7,-6,1},{7,-6,7,6,1},{7,6,3,2,1},{3,2,0,2,1},{0,2,0,-2,1},{10,-3,10,3,1},
        {0,4,2,1,2},{2,1,2,-3,2},{2,-3,5,-6,2},{5,-6,9,-3,2},{9,-3,9,1,2},{9,1,11,4,2},{11,4,0,4,2},{5,7,6,7,2},
        {0,-4,10,-4,3},{10,-4,10,4,3},{10,4,0,4,3},{0,4,0,-4,3},{12,-1,12,1,3},{2,0,7,0,3},
        {5,-7,5,-1,4},{1,-4,0,0,4},{0,0,2,4,4},{2,4,8,4,4},{8,4,11,0,4},{11,0,9,-4,4}
    };
    for (unsigned i = 0; i < sizeof(strokes) / sizeof(*strokes); ++i) {
        const float *p = strokes[i];
        float left = x + p[4] * 24 + (p[4] == 4 ? 53 : 0);
        canvas_path(c, screen, left + p[0], y + p[1], left + p[2], y + p[3], 1.25f, MUTED);
    }
    draw_home_icon(c, screen, &icon_mark, 24, 21, 17, 2.3f, INK);
    const home_icon *const nav[] = {&icon_home, &icon_sync, &icon_document, &icon_photo,
                                    &icon_download, &icon_music, &icon_video};
    float step = sidebar_step(a);
    for (unsigned i = 0; i < sizeof(nav) / sizeof(nav[0]); ++i) {
        float top = TOP + 60 + i * step + (step - 13) * .5f;
        draw_home_icon(c, screen, nav[i], SIDE + 19, top, 13, 1.1f, i == a->home_room ? INK : ICON_INK);
    }
    if (!a->home_room) {
        nui_rect area = dashboard(a), list = orbit_home_list(a), graph = performance(a);
        float narrow = graph.width, below = graph.y + 16;
        draw_home_icon(c, screen, &icon_chip, area.x + 16, area.y + 18, 15, 1.25f, ICON_ACCENT);
        draw_home_icon(c, screen, &icon_tasks, list.x + 16, list.y + 18, 15, 1.25f, ICON_ACCENT);
        draw_home_icon(c, screen, &icon_disk, area.x + 16, below, 15, 1.25f, ICON_ACCENT);
        draw_home_icon(c, screen, &icon_pulse, graph.x + 16, below, 15, 1.25f, ICON_ACCENT);
        draw_home_icon(c, screen, &icon_bolt, graph.x + narrow + GAP + 16, below, 15, 1.25f, ICON_ACCENT);
        nui_rect tiles = quick_area(a);
        const home_icon *const controls[] = {&icon_focus, &icon_display, &icon_settings, &icon_sync};
        float tile_height = (tiles.height - 8) * .5f, tile_width = (tiles.width - 8) * .5f;
        float size = fminf(16, tile_height * .36f);
        for (unsigned i = 0; i < sizeof(controls) / sizeof(*controls); ++i)
            draw_home_icon(c, tiles, controls[i], tiles.x + (i % 2) * (tile_width + 8) + (tile_width < 81 ? 5 : 11),
                           tiles.y + (i / 2) * (tile_height + 8) + fminf(12, tile_height * .13f),
                           size, 1.2f, ICON_ACCENT);
    }
    float w = orbit_dock_width(a), cell = w / 5;
    float left = (a->width - w) * .5f, py = a->height - 53;
    const home_icon *const dock[] = {&icon_home, &icon_orbit, &icon_windows, &icon_android, &icon_terminal};
    for (unsigned i = 0; i < sizeof(dock) / sizeof(*dock); ++i)
        draw_home_icon(c, screen, dock[i], left + i * cell + cell * .09f, py, 16, 1.25f, i == 0 ? INK : ICON_INK);
    nui_rect launcher = orbit_home_launcher(a);
    for (unsigned row = 0; row < 3; ++row)
        for (unsigned col = 0; col < 3; ++col)
            canvas_fill(c, (nui_rect){launcher.x + 14 + col * 6, launcher.y + 12 + row * 6, 3, 3},
                        launcher, 1, INK);
}

static void inspect_bounds(void *user, const nui_paint_item_v3 *item)
{
    preview_canvas *canvas = user;
    if (item->base.item.kind == NUI_PANEL || item->base.item.kind == NUI_GRID)
        canvas_outline(canvas, item->base.item.bounds, item->base.item.clip, 0x59d8ef85u);
}

void orbit_home_effects(orbit_host *a)
{
    preview_canvas *c = &a->canvas;
    nui_rect screen = {0, 0, a->width, a->height};
    nui_rect graph = performance(a);
    if (!a->home_room)
        canvas_sparkline(c, (nui_rect){graph.x + 9, graph.y + 61, graph.width - 18, fmaxf(6, graph.height - 72)},
                     a->cpu_history, 32, RED);
    float dock = orbit_dock_width(a);
    canvas_glow(c, (nui_rect){(a->width - dock) * .5f + 17, a->height - 27, dock / 5 - 34, 3},
                screen, c->pil_tasarrufu ? 2.5f : 7.5f, 0xe5192658u);
    icons(a, screen);
    if (a->shimmer_duration && a->frame_time >= a->shimmer_started) {
        nui_rect list = orbit_home_list(a);
        canvas_shimmer(c, (nui_rect){list.x + 12, list.y + 57, list.width - 24, 33},
                       (float)(a->frame_time - a->shimmer_started) / a->shimmer_duration);
    }
    if (!a->focus_mode)
        canvas_particles(c, &a->burst, a->frame_time);
    if (a->devtools) {
        VkRect2D damage = a->gpu_damage.rect;
        nui_rect heat = {damage.offset.x, damage.offset.y, damage.extent.width, damage.extent.height};
        canvas_fill(c, heat, screen, 0, 0xe5192635u);
        canvas_outline(c, heat, screen, 0xff6c70e0u);
        nui_visit_v3(a->ui, inspect_bounds, c);
        nui_rect header = {a->width * .5f - 190, 51, 380, 24};
        canvas_fill(c, header, screen, 5, 0x182331ffu);
        char line[128];
        snprintf(line, sizeof(line), "%u çizim  ·  %.3f ms  ·  %s", nui_vk_draw_calls(a->vk),
                 a->layout_ms, (a->burst.duration || a->shimmer_duration) ? "Etkin" : "Boşta · 0 FPS");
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
    static const char *const months[] = {"Oca","Şub","Mar","Nis","May","Haz","Tem","Ağu","Eyl","Eki","Kas","Ara"};
    char label[64] = "";
    if (localtime_r(&now, &clock))
        snprintf(label, sizeof(label), "%02d:%02d  ·  %d %s", clock.tm_hour, clock.tm_min,
                 clock.tm_mday, months[clock.tm_mon]);
    if (strcmp(label, a->clock_label)) {
        strcpy(a->clock_label, label);
        a->model.changed = 1;
    }
}

int orbit_home_click(orbit_host *a, float x, float y, uint32_t action)
{
    if (action != NPI_UP && action != NPI_MIDDLE)
        return 0;
    nui_rect area = dashboard(a);
    if (action == NPI_UP && x >= SIDE && x < SIDE + sidebar(a) && y >= TOP + 60) {
        float step = sidebar_step(a);
        unsigned room = (unsigned)((y - TOP - 60) / step);
        if (room <= HOME_FILES_LAST)
            open_room(a, room);
        return 1;
    }
    if (a->home_room) {
        if (action == NPI_UP && y >= area.y + 16 && y <= area.y + 44 && x >= area.x + area.width - 75)
            open_room(a, 0);
        if (action == NPI_UP && x >= area.x + 18 && x <= area.x + 236 && y >= area.y + 107 && y <= area.y + 142) {
            if (a->home_room == HOME_DISPLAY)
                a->canvas.pil_tasarrufu ^= 1u;
            else if (a->home_room == HOME_SYSTEM)
                a->devtools ^= 1u;
        }
        return 1;
    }
    nui_rect list = orbit_home_list(a);
    if (x >= list.x && x < list.x + list.width && y >= list.y && y < list.y + list.height) {
        if (action == NPI_UP && y < list.y + 44 && x >= list.x + list.width - 124) {
            a->home_editing ^= 1;
            a->shimmer_started = a->frame_time;
            a->shimmer_duration = a->home_editing && !a->focus_mode ? 320 : 0;
            return 1;
        }
        if (!a->home_editing && y >= list.y + 58) {
            unsigned row = (unsigned)((y - list.y - 58) / ROW_HEIGHT);
            if (row >= orbit_home_rows(a) || row + a->note_scroll >= a->note_count)
                return 1;
            if (action == NPI_MIDDLE) {
                orbit_note_active(a, row);
            } else {
                orbit_note_toggle(a, row);
                if (a->notes[a->note_count - row - a->note_scroll - 1].done == 1 && !a->focus_mode)
                    a->burst = (nui_particle_burst){
                        .bounds = {list.x + 10, list.y + 58 + row * ROW_HEIGHT, list.width - 20, ROW_HEIGHT},
                        .started = a->frame_time, .seed = (uint32_t)a->frame_time, .duration = 350
                    };
            }
        }
        return 1;
    }
    nui_rect tiles = quick_area(a);
    if (action == NPI_UP && x >= tiles.x && x < tiles.x + tiles.width &&
        y >= tiles.y && y < tiles.y + tiles.height) {
        float tile_width = (tiles.width - 8) * .5f, tile_height = (tiles.height - 8) * .5f;
        float dx = x - tiles.x, dy = y - tiles.y;
        if ((dx >= tile_width && dx < tile_width + 8) ||
            (dy >= tile_height && dy < tile_height + 8))
            return 1;
        unsigned row = (dy >= tile_height + 8 ? 2u : 0u) + (dx >= tile_width + 8 ? 1u : 0u);
        if (row == 0) {
            a->focus_mode ^= 1u;
            a->burst.duration = 0;
            return 1;
        }
        const unsigned room[] = {0, HOME_DISPLAY, HOME_SYSTEM, HOME_UPDATES};
        open_room(a, room[row]);
        return 1;
    }
    return 0;
}
