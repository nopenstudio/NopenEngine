#define _POSIX_C_SOURCE 200809L
#include "orbit.h"
#include "utf8.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Dosya, medya ve disk gezgini (EV-002).
 *
 * Dizin tarama, durum sorgulama ve metin önizleme yalnızca sekme değişimi, klasör açma,
 * yenileme veya değiştirme olayında çalışır. Sonuçlar `orbit_files` içindeki sabit
 * tamponlarda tutulur; sıcak karede G/Ç ve bellek ayırma yoktur. */

#define INK NUI_CRIMSON_INK
#define MUTED NUI_CRIMSON_SILVER
#define RED NUI_CRIMSON_RED
#define LINE NUI_CRIMSON_LINE
#define INSET_BG 0x101218f2u
#define TILE_BG 0x161922e6u
#define BUTTON_BG 0x181b24f2u
#define DISABLED_BG 0x161820e6u
#define DISABLED_INK 0x5c6272ffu
#define GOOD_INK 0x7ee2a0ffu
#define BAD_INK 0xff8a93ffu
#define SELECT_FILL 0xe519261eu

enum { INPUT_NONE, INPUT_SEARCH, INPUT_FOLDER, INPUT_RENAME };
enum { PAD = 18, TOOL_Y = 14, TOOL_H = 34, BODY_Y = 62, LIST_HDR = 28, GRID_W = 132, GRID_H = 108, GRID_GAP = 10, ROW_H = 36 };
enum { ACTION_OPEN, ACTION_RENAME, ACTION_DELETE, ACTION_OK, ACTION_CANCEL, ACTION_COUNT };

typedef struct {
    nui_rect back, crumb, search, grid, list, folder, body, drawer;
    unsigned columns, rows;
} layout;

static const char *const titles[] = {
    "Ev", "Güncelleme Odası", "Belgeler", "Fotoğraflar", "İndirilenler", "Müzik", "Videolar",
    "Ekran Ayarları", "Sistem Ayarları", "NOPEN_DATA"
};

int orbit_files_room(unsigned room)
{
    return (room >= ORBIT_ROOM_FIRST_FILE && room <= ORBIT_ROOM_LAST_FILE) || room == ORBIT_ROOM_DATA;
}

const char *orbit_files_title(unsigned room)
{
    return room < sizeof(titles) / sizeof(*titles) ? titles[room] : titles[0];
}

static unsigned tab_index(unsigned room)
{
    return room == ORBIT_ROOM_DATA ? 5u : room - ORBIT_ROOM_FIRST_FILE;
}

static orbit_files_tab *tab_of(orbit_host *a)
{
    return &a->files.tab[tab_index(a->home_room)];
}

static const orbit_files_tab *ctab_of(const orbit_host *a)
{
    return &a->files.tab[tab_index(a->home_room)];
}

static int contains(nui_rect box, float x, float y)
{
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

static nui_rect shift(nui_rect box, nui_rect origin)
{
    return (nui_rect){box.x + origin.x, box.y + origin.y, box.width, box.height};
}

/* ---- Dosya sistemi (yalnızca olay anında) --------------------------------- */

static int open_root(const orbit_host *a)
{
    return a->data_path ? open(a->data_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -ENODEV;
}

/* Kullanıcı ev alt yolunu (Kullanicilar/user-2100 veya user-2100) yalnızca açılış/taramada çözer. */
static void resolve_home(orbit_host *a, int root)
{
    a->files.home_sub[0] = 0;
    if (root < 0)
        return;
    int users = openat(root, "Kullanicilar", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (users >= 0) {
        int home = openat(users, "user-2100", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(users);
        if (home >= 0) {
            close(home);
            snprintf(a->files.home_sub, sizeof(a->files.home_sub), "Kullanicilar/user-2100");
            return;
        }
    }
    int home = openat(root, "user-2100", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (home >= 0) {
        close(home);
        snprintf(a->files.home_sub, sizeof(a->files.home_sub), "user-2100");
    }
}

static int current_path(const orbit_host *a, char out[MAGMA_FILES_PATH])
{
    const orbit_files_tab *tab = ctab_of(a);
    int length;
    if (a->home_room == ORBIT_ROOM_DATA) {
        length = snprintf(out, MAGMA_FILES_PATH, "%s", tab->path);
    } else {
        const char *home = a->files.home_sub[0] ? a->files.home_sub : "user-2100";
        const char *folder = magma_files_standard[a->home_room - ORBIT_ROOM_FIRST_FILE];
        if (tab->path[0])
            length = snprintf(out, MAGMA_FILES_PATH, "%s/%s/%s", home, folder, tab->path);
        else
            length = snprintf(out, MAGMA_FILES_PATH, "%s/%s", home, folder);
    }
    return length >= 0 && length < MAGMA_FILES_PATH ? 0 : -ENAMETOOLONG;
}

static int matches(const char *name, const char *needle)
{
    if (!*needle)
        return 1;
    size_t length = strlen(needle);
    for (; *name; ++name) {
        size_t i = 0;
        while (i < length && name[i] && tolower((unsigned char)name[i]) == tolower((unsigned char)needle[i]))
            ++i;
        if (i == length)
            return 1;
    }
    return 0;
}

static void filter(orbit_host *a)
{
    orbit_files *f = &a->files;
    const orbit_files_tab *tab = tab_of(a);
    f->shown = 0;
    f->selected = -1;
    for (unsigned i = 0; i < f->count; ++i)
        if (matches(f->entry[i].name, tab->filter)) {
            f->order[f->shown++] = (uint16_t)i;
            if (tab->selected[0] && !strcmp(tab->selected, f->entry[i].name))
                f->selected = (int)i;
        }
}

static void preview_load(orbit_host *a)
{
    orbit_files *f = &a->files;
    f->preview[0] = 0;
    f->lines = 0;
    f->preview_state = 0;
    if (f->selected < 0 || !f->entry[f->selected].text)
        return;
    int root = open_root(a);
    char path[MAGMA_FILES_PATH];
    int length = -1;
    if (root >= 0 && !current_path(a, path))
        length = magma_files_preview(root, path, f->entry[f->selected].name, f->preview, sizeof(f->preview));
    if (root >= 0)
        close(root);
    if (length < 0) {
        f->preview_state = 2;
        return;
    }
    f->preview_state = 1;
    char *cursor = f->preview;
    while (f->lines < sizeof(f->line_at) / sizeof(*f->line_at) && (cursor - f->preview) < length) {
        f->line_at[f->lines++] = (uint16_t)(cursor - f->preview);
        while (*cursor && *cursor != '\n' && *cursor != '\r') {
            if (*cursor == '\t')
                *cursor = ' ';
            ++cursor;
        }
        if (!*cursor)
            break;
        char end = *cursor;
        *cursor++ = 0;
        if (end == '\r' && *cursor == '\n')
            ++cursor;
    }
    f->preview[sizeof(f->preview) - 1] = 0;
}

static void clamp_scroll(const orbit_host *a, unsigned columns, unsigned rows)
{
    orbit_files *f = (orbit_files *)&a->files;
    orbit_files_tab *tab = (orbit_files_tab *)&f->tab[tab_index(a->home_room)];
    unsigned total = (f->shown + columns - 1) / (columns ? columns : 1);
    unsigned limit = total > rows ? total - rows : 0;
    if (tab->scroll > limit)
        tab->scroll = limit;
}

static void scan(orbit_host *a)
{
    orbit_files *f = &a->files;
    f->count = f->shown = 0;
    f->selected = -1;
    f->preview[0] = 0;
    f->lines = 0;
    f->preview_state = 0;
    f->mounted = 0;
    int root = open_root(a);
    resolve_home(a, root);
    char path[MAGMA_FILES_PATH];
    if (root >= 0 && !current_path(a, path) &&
        magma_files_list(root, path, f->entry, MAGMA_FILES_MAX, &f->listed) == 0) {
        f->mounted = 1;
        f->count = (unsigned)f->listed;
    }
    if (root >= 0)
        close(root);
    filter(a);
    preview_load(a);
    a->model.changed = 1;
}

static void status(orbit_host *a, const char *text, int good)
{
    snprintf(a->files.status, sizeof(a->files.status), "%s", text);
    a->files.status_good = good;
}

void orbit_files_open(orbit_host *a, unsigned room)
{
    orbit_files *f = &a->files;
    (void)room;
    f->input = INPUT_NONE;
    f->confirm = 0;
    f->status[0] = 0;
    f->text[0] = 0;
    f->text_bytes = 0;
    if (a->home_room != ORBIT_ROOM_DATA) {
        int root = open_root(a);
        if (root >= 0) {
            resolve_home(a, root);
            if (f->home_sub[0]) {
                int home = magma_files_open_dir(root, f->home_sub);
                if (home >= 0) {
                    (void)magma_files_prepare_home(home, (uid_t)-1, (gid_t)-1);
                    close(home);
                }
            }
            close(root);
        }
    }
    scan(a);
}

/* ---- Düzen ------------------------------------------------------------------ */

static layout compute(const orbit_host *a, nui_rect box)
{
    layout l = {0};
    float w = box.width, h = box.height;
    float newdir_w = 124, view_w = 60;
    nui_rect newdir = {w - PAD - newdir_w, TOOL_Y, newdir_w, TOOL_H};
    l.list = (nui_rect){newdir.x - 8 - view_w, TOOL_Y, view_w, TOOL_H};
    l.grid = (nui_rect){l.list.x - 4 - view_w, TOOL_Y, view_w, TOOL_H};
    float search_w = fminf(216, fmaxf(126, w * .17f));
    l.search = (nui_rect){l.grid.x - 8 - search_w, TOOL_Y, search_w, TOOL_H};
    l.back = (nui_rect){PAD, TOOL_Y, 124, TOOL_H};
    l.crumb = (nui_rect){l.back.x + l.back.width + 12, TOOL_Y,
                         fmaxf(40, l.search.x - 12 - (l.back.x + l.back.width + 12)), TOOL_H};
    l.folder = newdir;
    float drawer_w = fminf(344, fmaxf(256, w * .30f));
    l.drawer = (nui_rect){w - PAD - drawer_w, BODY_Y, drawer_w, h - BODY_Y - PAD};
    l.body = (nui_rect){PAD, BODY_Y, l.drawer.x - 12 - PAD, h - BODY_Y - PAD};
    if (ctab_of(a)->list_view) {
        l.columns = 1;
        l.rows = (unsigned)fmaxf(1, floorf((l.body.height - 12 - LIST_HDR) / ROW_H));
    } else {
        l.columns = (unsigned)fmaxf(1, floorf((l.body.width - 20 + GRID_GAP) / (GRID_W + GRID_GAP)));
        l.rows = (unsigned)fmaxf(1, floorf((l.body.height - 20 + GRID_GAP) / (GRID_H + GRID_GAP)));
    }
    return l;
}

/* Görünür sıradaki öğenin dikdörtgeni (kart yerel koordinatları). */
static nui_rect item_rect(const orbit_host *a, const layout *l, unsigned visible)
{
    if (ctab_of(a)->list_view)
        return (nui_rect){l->body.x + 8, l->body.y + 6 + LIST_HDR + visible * ROW_H, l->body.width - 16, ROW_H - 2};
    unsigned column = visible % l->columns, row = visible / l->columns;
    return (nui_rect){l->body.x + 10 + column * (GRID_W + GRID_GAP), l->body.y + 10 + row * (GRID_H + GRID_GAP),
                      GRID_W, GRID_H};
}

static int protected_entry(const orbit_host *a)
{
    const orbit_files *f = &a->files;
    if (f->selected < 0 || a->home_room != ORBIT_ROOM_DATA)
        return 0;
    const orbit_files_tab *tab = ctab_of(a);
    const char *name = f->entry[f->selected].name;
    if (!tab->path[0])
        return !strcmp(name, "Kullanicilar") || !strcmp(name, "Ortak") ||
               !strcmp(name, "Kopru") || !strcmp(name, "user-2100");
    if (!strcmp(tab->path, "Kullanicilar"))
        return !strcmp(name, "user-2100");
    return 0;
}

static unsigned action_list(const orbit_host *a, int out[ACTION_COUNT])
{
    const orbit_files *f = &a->files;
    unsigned n = 0;
    if (f->confirm) {
        out[n++] = ACTION_DELETE;
        out[n++] = ACTION_CANCEL;
    } else if (f->input == INPUT_FOLDER || f->input == INPUT_RENAME) {
        out[n++] = ACTION_OK;
        out[n++] = ACTION_CANCEL;
    } else if (f->selected >= 0) {
        if (f->entry[f->selected].folder)
            out[n++] = ACTION_OPEN;
        if (!protected_entry(a)) {
            out[n++] = ACTION_RENAME;
            out[n++] = ACTION_DELETE;
        }
    }
    return n;
}

static nui_rect action_rect(const orbit_host *a, const layout *l, unsigned index, unsigned count, int action)
{
    const orbit_files *f = &a->files;
    float inner = l->drawer.width - 32, gap = 8;
    float weights[ACTION_COUNT] = {1, 2.3f, 1, 1.4f, 1.4f};
    if (f->confirm)
        weights[ACTION_DELETE] = 2;
    float total = 0;
    int list[ACTION_COUNT];
    unsigned n = action_list(a, list);
    (void)count;
    float x = 0;
    for (unsigned i = 0; i < n; ++i)
        total += weights[list[i]];
    float unit = total > 0 ? (inner - gap * (n - 1)) / total : inner;
    for (unsigned i = 0; i < index && i < n; ++i)
        x += weights[list[i]] * unit + gap;
    float bottom = l->drawer.y + l->drawer.height - 16 - 36;
    return (nui_rect){l->drawer.x + 16 + x, bottom, weights[action] * unit, 36};
}

nui_rect orbit_files_control_rect(const orbit_host *a, unsigned id)
{
    nui_rect box = orbit_home_dashboard(a);
    layout l = compute(a, box);
    nui_rect r = id == 0 ? l.back : id == 1 ? l.search : id == 2 ? l.grid : id == 3 ? l.list : l.folder;
    return shift(r, box);
}

nui_rect orbit_files_item_rect(const orbit_host *a, unsigned visible)
{
    nui_rect box = orbit_home_dashboard(a);
    layout l = compute(a, box);
    return shift(item_rect(a, &l, visible), box);
}

static nui_rect manage_perm_rect(const layout *l)
{
    float x = l->drawer.x + 16, w = l->drawer.width - 32;
    float bottom = l->drawer.y + l->drawer.height - 16 - 36;
    return (nui_rect){x + w - 108, bottom - 46, 108, 32};
}

nui_rect orbit_files_manage_perm_rect(const orbit_host *a)
{
    const orbit_files *f = &a->files;
    if (f->selected < 0 || f->confirm || f->input == INPUT_FOLDER || f->input == INPUT_RENAME)
        return (nui_rect){0, 0, 0, 0};
    nui_rect box = orbit_home_dashboard(a);
    layout l = compute(a, box);
    return shift(manage_perm_rect(&l), box);
}

nui_rect orbit_files_action_rect(const orbit_host *a, unsigned index)
{
    nui_rect box = orbit_home_dashboard(a);
    layout l = compute(a, box);
    int list[ACTION_COUNT];
    unsigned n = action_list(a, list);
    if (index >= n)
        return (nui_rect){0, 0, 0, 0};
    return shift(action_rect(a, &l, index, n, list[index]), box);
}

/* ---- Çizim ------------------------------------------------------------------ */

static void label(nui_context *ui, nui_handle parent, nui_rect box, const char *text, float font, uint32_t color,
                  uint32_t flags)
{
    orbit_ui_text(ui, parent, box, text, font, color, flags);
}

static void push(nui_context *ui, nui_handle parent, nui_rect box, const char *text, int primary, int enabled,
                 float font)
{
    if (enabled && primary)
        orbit_ui_surface(ui, parent, box, NUI_CRIMSON_ACTIVE, 9);
    else
        orbit_ui_panel(ui, parent, box, enabled ? BUTTON_BG : DISABLED_BG, LINE, 9);
    label(ui, parent, box, text, font, enabled ? INK : DISABLED_INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
}

static const char *action_text(const orbit_host *a, int action)
{
    switch (action) {
    case ACTION_OPEN: return "Aç";
    case ACTION_RENAME: return "Yeniden Adlandır";
    case ACTION_DELETE: return a->files.confirm ? "Silmeyi Onayla" : "Sil";
    case ACTION_OK: return a->files.input == INPUT_FOLDER ? "Oluştur" : "Kaydet";
    default: return "Vazgeç";
    }
}

static void build_path_text(const orbit_host *a, char out[MAGMA_FILES_PATH + 64], const magma_file_entry *entry)
{
    char relative[MAGMA_FILES_PATH];
    if (current_path(a, relative))
        relative[0] = 0;
    snprintf(out, MAGMA_FILES_PATH + 64, "%s%s%s%s%s", a->data_path ? a->data_path : "", relative[0] ? "/" : "", relative,
             entry ? "/" : "", entry ? entry->name : "");
}

/* Uzun yolu soldan kısaltır: …/Belgeler/Projeler/not.ns */
static void tail_text(const char *text, unsigned keep, char out[64])
{
    size_t length = strlen(text);
    if (length <= keep) {
        snprintf(out, 64, "%s", text);
        return;
    }
    const char *cut = text + length - keep;
    while (*cut && ((unsigned char)*cut & 0xc0) == 0x80)
        ++cut;
    const char *slash = strchr(cut, '/');
    snprintf(out, 64, "…%s", slash ? slash : cut);
}

static void crumb_text(const orbit_host *a, char out[MAGMA_FILES_PATH + 16])
{
    const orbit_files_tab *tab = ctab_of(a);
    size_t used = (size_t)snprintf(out, MAGMA_FILES_PATH + 16, "%s", titles[a->home_room]);
    for (const char *part = tab->path; *part && used < MAGMA_FILES_PATH;) {
        const char *end = strchr(part, '/');
        size_t size = end ? (size_t)(end - part) : strlen(part);
        used += (size_t)snprintf(out + used, MAGMA_FILES_PATH + 16 - used, " › %.*s", (int)size, part);
        part = end ? end + 1 : part + size;
    }
}

static void draw_list_header(nui_context *ui, nui_handle card, const layout *l)
{
    float x = l->body.x + 8, y = l->body.y + 4, w = l->body.width - 16;
    float date = l->body.width < 560 ? 0 : 148, size = 80, type = 98;
    float name = fmaxf(40, w - 44 - date - size - type - 12);
    label(ui, card, (nui_rect){x + 42, y, name, LIST_HDR - 4}, "Ad", 11.5f, MUTED, NUI_TEXT_BOLD);
    label(ui, card, (nui_rect){x + 42 + name + 4, y, type, LIST_HDR - 4}, "Tür", 11.5f, MUTED, NUI_TEXT_BOLD);
    label(ui, card, (nui_rect){x + 42 + name + type + 8, y, size, LIST_HDR - 4}, "Boyut", 11.5f, MUTED, NUI_TEXT_BOLD);
    if (date)
        label(ui, card, (nui_rect){x + w - date - 8, y, date, LIST_HDR - 4}, "Değiştirilme", 11.5f, MUTED, NUI_TEXT_BOLD);
    orbit_ui_panel(ui, card, (nui_rect){x, l->body.y + LIST_HDR + 2, w, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
}

static void draw_item(nui_context *ui, nui_handle card, const orbit_host *a, const layout *l, unsigned visible,
                      const magma_file_entry *entry)
{
    nui_rect box = item_rect(a, l, visible);
    if (ctab_of(a)->list_view) {
        float date = l->body.width < 560 ? 0 : 148, size = 80, type = 98;
        float name = fmaxf(40, box.width - 44 - date - size - type - 12);
        orbit_ui_panel(ui, card, (nui_rect){box.x + 6, box.y + box.height, box.width - 12, 1}, 0x1e222cffu, 0, 0);
        label(ui, card, (nui_rect){box.x + 42, box.y, name, box.height}, entry->name, 13, INK, 0);
        label(ui, card, (nui_rect){box.x + 42 + name + 4, box.y, type, box.height},
              magma_files_kind_name(entry->kind), 12, MUTED, 0);
        label(ui, card, (nui_rect){box.x + 42 + name + type + 8, box.y, size, box.height}, entry->size_text, 12,
              MUTED, 0);
        if (date)
            label(ui, card, (nui_rect){box.x + box.width - date - 8, box.y, date, box.height}, entry->date_text, 12,
                  MUTED, 0);
        return;
    }
    orbit_ui_panel(ui, card, box, TILE_BG, LINE, 10);
    label(ui, card, (nui_rect){box.x + 8, box.y + 62, box.width - 16, 20}, entry->name, 12.5f, INK, NUI_TEXT_CENTER);
    label(ui, card, (nui_rect){box.x + 8, box.y + 82, box.width - 16, 18},
          entry->folder ? "Klasör" : entry->size_text, 11, MUTED, NUI_TEXT_CENTER);
}

static void input_field(nui_context *ui, nui_handle parent, nui_rect box, const char *text, const char *placeholder,
                        int focused, float left_pad)
{
    orbit_ui_panel(ui, parent, box, INSET_BG, focused ? RED : LINE, 9);
    char shown[MAGMA_FILES_NAME + 2];
    snprintf(shown, sizeof(shown), "%s%s", text, focused ? "|" : "");
    label(ui, parent, (nui_rect){box.x + left_pad, box.y, box.width - left_pad - 10, box.height},
          *text || focused ? shown : placeholder, 13, *text || focused ? INK : MUTED, 0);
}

void orbit_files_view(orbit_host *a, nui_context *ui, nui_handle root, nui_rect box)
{
    orbit_files *f = &a->files;
    orbit_files_tab *tab = tab_of(a);
    layout l = compute(a, box);
    clamp_scroll(a, l.columns, l.rows);
    nui_handle card = orbit_ui_surface(ui, root, box, NUI_CRIMSON_PANEL, 15);

    /* Üst araç şeridi */
    int can_up = tab->path[0] != 0;
    orbit_ui_panel(ui, card, l.back, can_up ? BUTTON_BG : DISABLED_BG, LINE, 9);
    label(ui, card, (nui_rect){l.back.x + 28, l.back.y, l.back.width - 34, l.back.height},
          "Üst Klasör", 12.5f, can_up ? INK : DISABLED_INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
    char crumb[MAGMA_FILES_PATH + 16];
    crumb_text(a, crumb);
    label(ui, card, l.crumb, crumb, 14, INK, NUI_TEXT_BOLD);
    input_field(ui, card, l.search, tab->filter, "Ara...", f->input == INPUT_SEARCH, 34);
    if (!tab->list_view)
        orbit_ui_surface(ui, card, l.grid, NUI_CRIMSON_ACTIVE, 9);
    else
        orbit_ui_panel(ui, card, l.grid, BUTTON_BG, LINE, 9);
    label(ui, card, l.grid, "Izgara", 12, tab->list_view ? MUTED : INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
    if (tab->list_view)
        orbit_ui_surface(ui, card, l.list, NUI_CRIMSON_ACTIVE, 9);
    else
        orbit_ui_panel(ui, card, l.list, BUTTON_BG, LINE, 9);
    label(ui, card, l.list, "Liste", 12, tab->list_view ? INK : MUTED, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
    push(ui, card, l.folder, "+ Yeni Klasör", 0, f->mounted, 12.5f);

    /* İçerik alanı */
    orbit_ui_panel(ui, card, l.body, INSET_BG, LINE, 12);
    if (!f->mounted || !f->shown) {
        float cx = l.body.x + l.body.width * .5f, cy = l.body.y + l.body.height * .5f;
        const char *title = !f->mounted ? "NOPEN_DATA bağlı değil" : f->count ? "Eşleşen öğe yok" : "Bu klasör boş";
        const char *hint = !f->mounted ? "Disk bağlandığında klasörler burada görünür." :
                           f->count ? "Arama ölçütünü değiştirin veya temizleyin." :
                                      "Yeni bir klasör oluşturmak için “+ Yeni Klasör” düğmesini kullanın.";
        label(ui, card, (nui_rect){cx - 220, cy + 10, 440, 26}, title, 17, INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD);
        label(ui, card, (nui_rect){cx - 240, cy + 40, 480, 22}, hint, 12.5f, MUTED, NUI_TEXT_CENTER);
    } else {
        if (tab->list_view)
            draw_list_header(ui, card, &l);
        unsigned first = tab->scroll * l.columns, visible = l.rows * l.columns;
        for (unsigned v = 0; v < visible && first + v < f->shown; ++v)
            draw_item(ui, card, a, &l, v, &f->entry[f->order[first + v]]);
    }
    /* Seçim kenarlığı sabit tek düğüm olarak çizilir: seçim değişiminde dar hasar. */
    {
        nui_rect sel = {0, 0, 0, 0};
        unsigned first = tab->scroll * l.columns, visible = l.rows * l.columns;
        for (unsigned v = 0; f->selected >= 0 && v < visible && first + v < f->shown; ++v)
            if (f->order[first + v] == f->selected)
                sel = item_rect(a, &l, v);
        orbit_ui_panel(ui, card, sel, sel.width ? SELECT_FILL : 0, sel.width ? RED : 0, 10);
    }

    /* Sağ bilgi ve işlem çekmecesi */
    nui_rect d = l.drawer;
    orbit_ui_panel(ui, card, d, 0x12141bf2u, LINE, 12);
    const magma_file_entry *entry = f->selected >= 0 ? &f->entry[f->selected] : NULL;
    float x = d.x + 16, w = d.width - 32;
    if (entry) {
        label(ui, card, (nui_rect){x + 44, d.y + 14, w - 44, 22}, entry->name, 15, INK, NUI_TEXT_BOLD);
        label(ui, card, (nui_rect){x + 44, d.y + 38, w - 44, 18}, magma_files_kind_name(entry->kind), 12, MUTED, 0);
        orbit_ui_panel(ui, card, (nui_rect){x, d.y + 64, w, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
        char path[MAGMA_FILES_PATH + 64], shown_path[64];
        build_path_text(a, path, entry);
        tail_text(path, 38, shown_path);
        const char *keys[] = {"Boyut", "Değiştirilme", "Konum"};
        const char *values[] = {entry->folder ? "—" : entry->size_text, entry->date_text, shown_path};
        for (unsigned i = 0; i < 3; ++i) {
            label(ui, card, (nui_rect){x, d.y + 74 + i * 40, w, 14}, keys[i], 11, MUTED, 0);
            label(ui, card, (nui_rect){x, d.y + 88 + i * 40, w, 20}, values[i], 13, INK, 0);
        }
    } else {
        char summary[64];
        snprintf(summary, sizeof(summary), f->mounted ? "%u öğe" : "Disk bağlı değil", f->shown);
        label(ui, card, (nui_rect){x, d.y + 14, w, 22}, "Bilgi ve İşlemler", 15, INK, NUI_TEXT_BOLD);
        label(ui, card, (nui_rect){x, d.y + 40, w, 18}, summary, 12, MUTED, 0);
        orbit_ui_panel(ui, card, (nui_rect){x, d.y + 64, w, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
        label(ui, card, (nui_rect){x, d.y + 78, w, 20}, "Ayrıntılar için bir öğe seçin.", 12.5f, MUTED, 0);
    }
    int input_mode = f->input == INPUT_FOLDER || f->input == INPUT_RENAME;
    int show_perm = entry && !input_mode && !f->confirm;
    float bottom = d.y + d.height - 16 - 36;
    float extra = input_mode ? 78 : f->confirm ? 58 : (show_perm ? 46 : 0);
    float preview_y = d.y + 200, preview_h = bottom - 28 - extra - preview_y;
    if (entry && entry->text && preview_h > 56) {
        label(ui, card, (nui_rect){x, preview_y, w, 16}, "Önizleme", 11, MUTED, NUI_TEXT_BOLD);
        nui_rect pbox = {x, preview_y + 18, w, preview_h - 18};
        orbit_ui_panel(ui, card, pbox, INSET_BG, LINE, 8);
        if (f->preview_state == 1) {
            unsigned fit = (unsigned)((pbox.height - 12) / 16);
            for (unsigned i = 0; i < f->lines && i < fit; ++i)
                label(ui, card, (nui_rect){pbox.x + 8, pbox.y + 6 + i * 16, pbox.width - 16, 16},
                      f->preview + f->line_at[i], 11.5f, 0xc8cfddffu, 0);
        } else {
            label(ui, card, (nui_rect){pbox.x + 8, pbox.y + 6, pbox.width - 16, 18},
                  "Önizleme yok (okunamayan içerik)", 11.5f, MUTED, 0);
        }
    }
    if (show_perm) {
        nui_rect manage = manage_perm_rect(&l);
        nui_rect badge = {x, manage.y, manage.x - x - 8, manage.height};
        orbit_ui_panel(ui, card, badge, INSET_BG, LINE, 8);
        label(ui, card, (nui_rect){badge.x + 8, badge.y, badge.width - 16, badge.height},
              protected_entry(a) ? "İzin: Korumalı · Kaptan" : "İzin: Kaptan tam",
              11, protected_entry(a) ? MUTED : GOOD_INK, NUI_TEXT_FIT);
        push(ui, card, manage, "İzinleri Yönet", 0, 1, 11.5f);
    }
    if (input_mode) {
        label(ui, card, (nui_rect){x, bottom - 72, w, 16},
              f->input == INPUT_FOLDER ? "Yeni klasör adı" : "Yeni ad", 11, MUTED, 0);
        input_field(ui, card, (nui_rect){x, bottom - 52, w, 34}, f->text, "Ad girin", 1, 12);
    }
    if (f->confirm && entry) {
        char ask[MAGMA_FILES_NAME + 40];
        snprintf(ask, sizeof(ask), "“%s” kalıcı olarak silinsin mi?", entry->name);
        label(ui, card, (nui_rect){x, bottom - 50, w, 36}, ask, 12.5f, BAD_INK, 0);
    }
    if (f->status[0])
        label(ui, card, (nui_rect){x, bottom - 24 - extra, w, 18}, f->status, 12, f->status_good ? GOOD_INK : BAD_INK, 0);
    else if (entry && protected_entry(a) && !input_mode && !f->confirm)
        label(ui, card, (nui_rect){x, bottom - 24 - extra, w, 18}, "Sistem klasörü · korumalı", 12, MUTED, 0);
    int list[ACTION_COUNT];
    unsigned n = action_list(a, list);
    for (unsigned i = 0; i < n; ++i) {
        nui_rect r = action_rect(a, &l, i, n, list[i]);
        push(ui, card, r, action_text(a, list[i]),
             (list[i] == ACTION_DELETE && f->confirm) || list[i] == ACTION_OK, 1, 12);
    }
}

static void kind_icon(unsigned kind, enum nui_path_icon *icon, uint32_t *color)
{
    switch (kind) {
    case MAGMA_FILE_FOLDER: *icon = NUI_PATH_ICON_FOLDER; *color = 0xe0aa3eff; break;
    case MAGMA_FILE_SCRIPT: *icon = NUI_PATH_ICON_TERMINAL; *color = 0xf14350ff; break;
    case MAGMA_FILE_DOCUMENT: *icon = NUI_PATH_ICON_DOCUMENT; *color = 0x8fb4ffff; break;
    case MAGMA_FILE_IMAGE: *icon = NUI_PATH_ICON_PHOTO; *color = 0x6fd0a8ff; break;
    case MAGMA_FILE_AUDIO: *icon = NUI_PATH_ICON_MUSIC; *color = 0xc58bffff; break;
    case MAGMA_FILE_VIDEO: *icon = NUI_PATH_ICON_VIDEO; *color = 0xff9f6bff; break;
    default: *icon = NUI_PATH_ICON_INFO; *color = 0x8b93a6ff; break;
    }
}

void orbit_files_icons(orbit_host *a, nui_rect screen)
{
    orbit_files *f = &a->files;
    orbit_files_tab *tab = tab_of(a);
    nui_rect box = orbit_home_dashboard(a);
    layout l = compute(a, box);
    preview_canvas *c = &a->canvas;
    canvas_icon_path(c, screen, NUI_PATH_ICON_CHEVRON_LEFT, box.x + l.back.x + 10, box.y + l.back.y + 8, 18,
                     tab->path[0] ? INK : DISABLED_INK);
    canvas_icon_path(c, screen, NUI_PATH_ICON_SEARCH, box.x + l.search.x + 10, box.y + l.search.y + 8, 18, MUTED);
    if (!f->mounted || !f->shown) {
        enum nui_path_icon icon = f->mounted ? NUI_PATH_ICON_FOLDER_OPEN : NUI_PATH_ICON_LOCK;
        canvas_icon_path(c, screen, icon, box.x + l.body.x + l.body.width * .5f - 20,
                         box.y + l.body.y + l.body.height * .5f - 58, 40, MUTED);
    } else {
        unsigned first = tab->scroll * l.columns, visible = l.rows * l.columns;
        for (unsigned v = 0; v < visible && first + v < f->shown; ++v) {
            const magma_file_entry *entry = &f->entry[f->order[first + v]];
            nui_rect r = shift(item_rect(a, &l, v), box);
            enum nui_path_icon icon;
            uint32_t color;
            kind_icon(entry->kind, &icon, &color);
            if (tab->list_view)
                canvas_icon_path(c, screen, icon, r.x + 12, r.y + (r.height - 20) * .5f, 20, color);
            else
                canvas_icon_path(c, screen, icon, r.x + (r.width - 40) * .5f, r.y + 14, 40, color);
        }
    }
    if (f->selected >= 0) {
        enum nui_path_icon icon;
        uint32_t color;
        kind_icon(f->entry[f->selected].kind, &icon, &color);
        canvas_icon_path(c, screen, icon, box.x + l.drawer.x + 16, box.y + l.drawer.y + 14, 34, color);
    }
}

/* ---- Eylemler --------------------------------------------------------------- */

static void select_index(orbit_host *a, int index)
{
    orbit_files *f = &a->files;
    orbit_files_tab *tab = tab_of(a);
    f->selected = index;
    snprintf(tab->selected, sizeof(tab->selected), "%s", index >= 0 ? f->entry[index].name : "");
    f->confirm = 0;
    if (f->input != INPUT_SEARCH)
        f->input = INPUT_NONE;
    f->status[0] = 0;
    preview_load(a);
    a->model.changed = 1;
}

static void go_up(orbit_host *a)
{
    orbit_files_tab *tab = tab_of(a);
    char *slash = strrchr(tab->path, '/');
    char left[MAGMA_FILES_NAME];
    snprintf(left, sizeof(left), "%s", slash ? slash + 1 : tab->path);
    if (slash)
        *slash = 0;
    else
        tab->path[0] = 0;
    snprintf(tab->selected, sizeof(tab->selected), "%s", left);
    tab->filter[0] = 0;
    tab->scroll = 0;
    a->files.input = INPUT_NONE;
    a->files.confirm = 0;
    a->files.status[0] = 0;
    scan(a);
}

static int enter_folder(orbit_host *a, const char *name)
{
    orbit_files_tab *tab = tab_of(a);
    size_t used = strlen(tab->path);
    if (magma_files_name_check(name) < 0 || used + strlen(name) + 2 > sizeof(tab->path)) {
        status(a, "Geçersiz yol reddedildi", 0);
        a->model.changed = 1;
        return -EACCES;
    }
    char next_path[MAGMA_FILES_PATH];
    snprintf(next_path, sizeof(next_path), "%s%s%s", tab->path, used ? "/" : "", name);
    int root = open_root(a);
    char full[MAGMA_FILES_PATH];
    int check = -ENODEV;
    if (root >= 0) {
        int len;
        if (a->home_room == ORBIT_ROOM_DATA) {
            len = snprintf(full, sizeof(full), "%s", next_path);
        } else {
            const char *home = a->files.home_sub[0] ? a->files.home_sub : "user-2100";
            len = snprintf(full, sizeof(full), "%s/%s/%s", home,
                           magma_files_standard[a->home_room - ORBIT_ROOM_FIRST_FILE], next_path);
        }
        if (len >= 0 && len < (int)sizeof(full)) {
            int fd = magma_files_open_dir(root, full);
            if (fd >= 0) {
                close(fd);
                check = 0;
            } else {
                check = fd;
            }
        } else {
            check = -ENAMETOOLONG;
        }
        close(root);
    }
    if (check < 0) {
        status(a, "Klasör açılamadı", 0);
        a->model.changed = 1;
        return check;
    }
    snprintf(tab->path, sizeof(tab->path), "%s", next_path);
    tab->selected[0] = 0;
    tab->filter[0] = 0;
    tab->scroll = 0;
    a->files.input = INPUT_NONE;
    a->files.confirm = 0;
    a->files.status[0] = 0;
    scan(a);
    return 0;
}

int orbit_files_try_open(orbit_host *a, const char *relative)
{
    if (!orbit_files_room(a->home_room) || !relative)
        return -EINVAL;
    if (magma_files_path_check(relative) < 0) {
        status(a, "Geçersiz yol reddedildi", 0);
        a->model.changed = 1;
        return -EACCES;
    }
    return enter_folder(a, relative);
}

static const char *error_text(int error)
{
    switch (-error) {
    case EEXIST: return "Bu ad zaten kullanılıyor";
    case EINVAL: case EACCES: return "Geçersiz ad veya izin yok";
    case ENOTEMPTY: return "Klasör boş değil · silinemedi";
    case ENOENT: return "Öğe bulunamadı";
    case EPERM: case EROFS: return "İzin yok";
    default: return "İşlem tamamlanamadı";
    }
}

static void begin_folder(orbit_host *a)
{
    orbit_files *f = &a->files;
    char name[MAGMA_FILES_NAME];
    for (unsigned n = 1; n < 100; ++n) {
        if (n == 1)
            snprintf(name, sizeof(name), "Yeni Klasör");
        else
            snprintf(name, sizeof(name), "Yeni Klasör %u", n);
        unsigned i = 0;
        while (i < f->count && strcmp(f->entry[i].name, name))
            ++i;
        if (i == f->count)
            break;
    }
    f->input = INPUT_FOLDER;
    f->confirm = 0;
    f->text_bytes = (unsigned)snprintf(f->text, sizeof(f->text), "%s", name);
    f->status[0] = 0;
}

static void commit_input(orbit_host *a)
{
    orbit_files *f = &a->files;
    orbit_files_tab *tab = tab_of(a);
    int root = open_root(a);
    char path[MAGMA_FILES_PATH];
    int result = root < 0 || current_path(a, path) ? -ENODEV : 0;
    char name[MAGMA_FILES_NAME];
    snprintf(name, sizeof(name), "%s", f->text);
    if (!result && f->input == INPUT_FOLDER)
        result = magma_files_make_dir(root, path, name);
    else if (!result && f->input == INPUT_RENAME && f->selected >= 0)
        result = strcmp(name, f->entry[f->selected].name) ?
                 magma_files_rename(root, path, f->entry[f->selected].name, name) : 0;
    if (root >= 0)
        close(root);
    if (result < 0) {
        status(a, error_text(result), 0);
        a->model.changed = 1;
        return;
    }
    int created = f->input == INPUT_FOLDER;
    snprintf(tab->selected, sizeof(tab->selected), "%s", name);
    f->input = INPUT_NONE;
    scan(a);
    status(a, created ? "Klasör oluşturuldu" : "Yeniden adlandırıldı", 1);
}

static void commit_delete(orbit_host *a)
{
    orbit_files *f = &a->files;
    if (f->selected < 0 || protected_entry(a)) {
        f->confirm = 0;
        return;
    }
    int root = open_root(a);
    char path[MAGMA_FILES_PATH];
    int result = root < 0 || current_path(a, path) ? -ENODEV : magma_files_remove(root, path, f->entry[f->selected].name);
    if (root >= 0)
        close(root);
    f->confirm = 0;
    tab_of(a)->selected[0] = 0;
    scan(a);
    status(a, result < 0 ? error_text(result) : "Silindi", result >= 0);
}

static void perform(orbit_host *a, int action)
{
    orbit_files *f = &a->files;
    switch (action) {
    case ACTION_OPEN:
        if (f->selected >= 0 && f->entry[f->selected].folder) {
            char name[MAGMA_FILES_NAME];
            snprintf(name, sizeof(name), "%s", f->entry[f->selected].name);
            (void)enter_folder(a, name);
        }
        break;
    case ACTION_RENAME:
        if (f->selected >= 0 && !protected_entry(a)) {
            f->input = INPUT_RENAME;
            f->confirm = 0;
            f->text_bytes = (unsigned)snprintf(f->text, sizeof(f->text), "%s", f->entry[f->selected].name);
            f->status[0] = 0;
        }
        break;
    case ACTION_DELETE:
        if (f->confirm)
            commit_delete(a);
        else if (f->selected >= 0 && !protected_entry(a)) {
            f->confirm = 1;
            f->input = INPUT_NONE;
            f->status[0] = 0;
        }
        break;
    case ACTION_OK:
        commit_input(a);
        break;
    default:
        f->input = INPUT_NONE;
        f->confirm = 0;
        f->status[0] = 0;
        break;
    }
    a->model.changed = 1;
}

int orbit_files_click(orbit_host *a, float x, float y, uint32_t action)
{
    if (action != NPI_UP)
        return 1;
    orbit_files *f = &a->files;
    orbit_files_tab *tab = tab_of(a);
    nui_rect box = orbit_home_dashboard(a);
    layout l = compute(a, box);
    float rx = x - box.x, ry = y - box.y;
    int list[ACTION_COUNT];
    unsigned n = action_list(a, list);
    for (unsigned i = 0; i < n; ++i)
        if (contains(action_rect(a, &l, i, n, list[i]), rx, ry)) {
            perform(a, list[i]);
            return 1;
        }
    if (f->selected >= 0 && !f->confirm && f->input != INPUT_FOLDER && f->input != INPUT_RENAME &&
        contains(manage_perm_rect(&l), rx, ry)) {
        char base[MAGMA_FILES_PATH], rel[MAGMA_PERM_PATH];
        if (current_path(a, base))
            base[0] = 0;
        snprintf(rel, sizeof(rel), "/%s%s%s", base, base[0] ? "/" : "", f->entry[f->selected].name);
        a->home_room = ORBIT_ROOM_SYSTEM;
        orbit_settings_open_system(a, rel);
        return 1;
    }
    if (contains(l.search, rx, ry)) {
        f->input = INPUT_SEARCH;
        f->confirm = 0;
        a->model.changed = 1;
        return 1;
    }
    if (f->input == INPUT_SEARCH) {
        f->input = INPUT_NONE;
        a->model.changed = 1;
    }
    if (contains(l.back, rx, ry)) {
        if (tab->path[0])
            go_up(a);
        return 1;
    }
    if (contains(l.grid, rx, ry) || contains(l.list, rx, ry)) {
        unsigned wanted = contains(l.list, rx, ry);
        if (tab->list_view != wanted) {
            tab->list_view = wanted;
            tab->scroll = 0;
            a->model.changed = 1;
        }
        return 1;
    }
    if (contains(l.folder, rx, ry)) {
        if (f->mounted)
            begin_folder(a);
        a->model.changed = 1;
        return 1;
    }
    if (contains(l.body, rx, ry) && f->mounted) {
        unsigned first = tab->scroll * l.columns, visible = l.rows * l.columns;
        for (unsigned v = 0; v < visible && first + v < f->shown; ++v)
            if (contains(item_rect(a, &l, v), rx, ry)) {
                int index = f->order[first + v];
                uint64_t now = orbit_time();
                int again = index == f->selected && f->click_index == index && now - f->click_at < 450;
                f->click_at = now;
                f->click_index = index;
                if (again && f->entry[index].folder) {
                    perform(a, ACTION_OPEN);
                    return 1;
                }
                if (index != f->selected)
                    select_index(a, index);
                return 1;
            }
        return 1;
    }
    if (f->confirm || f->input) {
        f->confirm = 0;
        f->input = INPUT_NONE;
        a->model.changed = 1;
    }
    return 1;
}

int orbit_files_text(orbit_host *a, const char *text, unsigned size)
{
    orbit_files *f = &a->files;
    if (f->input == INPUT_NONE)
        return 0;
    for (unsigned i = 0; i < size; ++i)
        if ((unsigned char)text[i] < 0x20 || text[i] == 0x7f)
            return 1;
    if (f->input == INPUT_SEARCH) {
        orbit_files_tab *tab = tab_of(a);
        size_t used = strlen(tab->filter);
        if (used + size < sizeof(tab->filter)) {
            memcpy(tab->filter + used, text, size);
            tab->filter[used + size] = 0;
            tab->scroll = 0;
            filter(a);
            preview_load(a);
        }
    } else if (f->text_bytes + size < sizeof(f->text) - 1) {
        memcpy(f->text + f->text_bytes, text, size);
        f->text_bytes += size;
        f->text[f->text_bytes] = 0;
    }
    a->model.changed = 1;
    return 1;
}

int orbit_files_key(orbit_host *a, uint32_t key)
{
    orbit_files *f = &a->files;
    if (f->confirm) {
        if (key != NPI_ESCAPE)
            return 0;
        f->confirm = 0;
        a->model.changed = 1;
        return 1;
    }
    if (f->input == INPUT_NONE)
        return 0;
    if (key == NPI_ESCAPE) {
        f->input = INPUT_NONE;
    } else if (key == NPI_ENTER) {
        if (f->input == INPUT_SEARCH)
            f->input = INPUT_NONE;
        else
            commit_input(a);
    } else if (key == NPI_BACKSPACE) {
        if (f->input == INPUT_SEARCH) {
            orbit_files_tab *tab = tab_of(a);
            size_t used = strlen(tab->filter);
            tab->filter[nui_utf8_previous(tab->filter, (unsigned)used)] = 0;
            tab->scroll = 0;
            filter(a);
            preview_load(a);
        } else {
            f->text_bytes = nui_utf8_previous(f->text, f->text_bytes);
            f->text[f->text_bytes] = 0;
        }
    } else {
        return 0;
    }
    a->model.changed = 1;
    return 1;
}

int orbit_files_wheel(orbit_host *a, int32_t delta)
{
    orbit_files_tab *tab = tab_of(a);
    layout l = compute(a, orbit_home_dashboard(a));
    unsigned total = (a->files.shown + l.columns - 1) / l.columns;
    if (delta < 0 && tab->scroll + l.rows < total)
        ++tab->scroll;
    else if (delta > 0 && tab->scroll)
        --tab->scroll;
    else
        return 1;
    a->model.changed = 1;
    return 1;
}

void orbit_files_refresh(orbit_host *a)
{
    scan(a);
}
