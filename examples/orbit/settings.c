#define _POSIX_C_SOURCE 200809L
#include "orbit.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

/* EV-003: Sistem Ayarları (canlı SIPAHI-PERM-001 izin/grup/denetim merkezi),
 * Ekran Ayarları (canlı DPI + Parlaklık/Gece Işığı), Odak Modu ve
 * Sağ Üst Çubuk Hızlı Panelleri (Ağ, Ses, Bildirimler, Güç).
 *
 * Tüm IPC/disk okuma ve yazmaları yalnızca açılış veya tıklama olaylarında
 * çalışır; sıcak karede G/Ç ve dinamik bellek ayırma yoktur. */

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
#define WARN_INK 0xf5c96bffu
#define SWITCH_OFF_BG 0x262a36ffu

static const struct {
    uint32_t bit;
    const char *title;
    const char *desc;
} perm_items[8] = {
    {PERM_GIR,        "Gir",        "Üst dizini listelemeden geçiş"},
    {PERM_LISTELE,    "Listele",    "Klasör içeriğini görüntüle"},
    {PERM_OKU,        "Oku",        "Dosya içeriğini oku"},
    {PERM_SATIR_EKLE, "Satır Ekle", "Mevcut veriyi bozmadan sona ekle"},
    {PERM_DEGISTIR,   "Değiştir",   "İçeriği düzenle ve kısalt"},
    {PERM_DIZIN_AC,   "Dizin Aç",   "Yeni alt klasör oluştur"},
    {PERM_DOSYA_AC,   "Dosya Aç",   "Yeni dosya oluştur"},
    {PERM_MUDAHALE,   "Müdahale",   "Sil, yeniden adlandır ve taşı"}
};

static float ui_w(const orbit_host *a) { return a->width / orbit_ui_scale(a); }
static float ui_h(const orbit_host *a) { return a->height / orbit_ui_scale(a); }

static int contains(nui_rect box, float x, float y)
{
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

static nui_rect shift(nui_rect box, nui_rect origin)
{
    return (nui_rect){box.x + origin.x, box.y + origin.y, box.width, box.height};
}

static void draw_switch(nui_context *ui, nui_handle parent, float x, float y, int on, int locked)
{
    const float sw = 42, sh = 22, knob = 16;
    uint32_t track = on ? (locked ? 0x22663cffu : RED) : SWITCH_OFF_BG;
    orbit_ui_panel(ui, parent, (nui_rect){x, y, sw, sh}, track, on ? 0 : LINE, sh * .5f);
    float kx = on ? x + sw - knob - 3 : x + 3;
    orbit_ui_panel(ui, parent, (nui_rect){kx, y + 3, knob, knob}, INK, 0, knob * .5f);
}

static void draw_button(nui_context *ui, nui_handle parent, nui_rect box, const char *text,
                        int primary, int enabled, float font)
{
    if (enabled && primary)
        orbit_ui_surface(ui, parent, box, NUI_CRIMSON_ACTIVE, 9);
    else
        orbit_ui_panel(ui, parent, box, enabled ? BUTTON_BG : DISABLED_BG, LINE, 9);
    orbit_ui_text(ui, parent, box, text, font, enabled ? INK : DISABLED_INK,
                  NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
}

static const char *group_display_name(const char *canonical)
{
    if (!strcmp(canonical, "Cocuk"))
        return "Çocuk";
    if (!strcmp(canonical, "Gelistirme"))
        return "Geliştirme";
    return canonical;
}

static void format_perm_turkish(uint32_t mask, char out[96])
{
    if (!mask) {
        snprintf(out, 96, "Yok");
        return;
    }
    size_t used = 0;
    out[0] = 0;
    for (unsigned i = 0; i < 8; ++i) {
        if (!(mask & perm_items[i].bit))
            continue;
        int n = snprintf(out + used, 96 - used, "%s%s", used ? ", " : "", perm_items[i].title);
        if (n < 0 || used + (size_t)n >= 96)
            break;
        used += (size_t)n;
    }
}

/* ---- Kalıcı ekran ayarları (NOPEN_DATA altında atomik kayıt) -------------- */

static int display_conf_path(const orbit_host *a, char out[256])
{
    if (!a->data_path || !a->data_path[0])
        return -ENODEV;
    char dir[224];
    int n = snprintf(dir, sizeof(dir), "%s/Kullanicilar/user-2100", a->data_path);
    struct stat st;
    if (n > 0 && (size_t)n < sizeof(dir) && stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        int m = snprintf(out, 256, "%s/ekran.conf", dir);
        return (m > 0 && m < 256) ? 0 : -ENAMETOOLONG;
    }
    n = snprintf(dir, sizeof(dir), "%s/user-2100", a->data_path);
    if (n > 0 && (size_t)n < sizeof(dir) && stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        int m = snprintf(out, 256, "%s/ekran.conf", dir);
        return (m > 0 && m < 256) ? 0 : -ENAMETOOLONG;
    }
    return -ENOENT;
}

static void save_display_prefs(orbit_host *a)
{
    char path[256], tmp[280];
    if (display_conf_path(a, path) < 0)
        return;
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
    if (n < 0 || (size_t)n >= sizeof(tmp))
        return;
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    char buf[128];
    int len = snprintf(buf, sizeof(buf), "dpi=%u\nparlaklik=%u\ngece_isigi=%u\n",
                       a->dpi ? a->dpi : 1000u, a->settings.brightness, a->settings.night_light);
    int ok = len > 0 && write(fd, buf, (size_t)len) == (ssize_t)len && fsync(fd) == 0;
    if (close(fd) == 0 && ok && rename(tmp, path) == 0) {
        snprintf(a->settings.display_status, sizeof(a->settings.display_status),
                 "Ekran ayarları NOPEN_DATA üzerine kaydedildi");
    } else {
        unlink(tmp);
    }
}

void orbit_settings_load_display_prefs(orbit_host *a)
{
    char path[256];
    if (display_conf_path(a, path) < 0)
        return;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        unsigned val = 0;
        if (sscanf(line, "dpi=%u", &val) == 1 && (val == 1000 || val == 1250 || val == 1500))
            a->dpi = val;
        else if (sscanf(line, "parlaklik=%u", &val) == 1 && val >= 20 && val <= 100)
            a->settings.brightness = val;
        else if (sscanf(line, "gece_isigi=%u", &val) == 1)
            a->settings.night_light = val ? 1u : 0u;
    }
    fclose(f);
}

/* ---- Bildirimler ---------------------------------------------------------- */

void orbit_settings_notify_push(orbit_host *a, const char *title, const char *detail, unsigned severity)
{
    orbit_settings *st = &a->settings;
    for (unsigned i = 0; i < st->notify_count; ++i)
        if (!strcmp(st->notifications[i].title, title) && !strcmp(st->notifications[i].detail, detail))
            return;
    if (st->notify_count < ORBIT_NOTIFY_MAX) {
        for (unsigned i = st->notify_count; i > 0; --i)
            st->notifications[i] = st->notifications[i - 1];
        ++st->notify_count;
    } else {
        for (unsigned i = ORBIT_NOTIFY_MAX - 1; i > 0; --i)
            st->notifications[i] = st->notifications[i - 1];
    }
    orbit_notification *n = &st->notifications[0];
    memset(n, 0, sizeof(*n));
    snprintf(n->title, sizeof(n->title), "%s", title ? title : "");
    snprintf(n->detail, sizeof(n->detail), "%s", detail ? detail : "");
    snprintf(n->time_text, sizeof(n->time_text), "%s", a->clock_label[0] ? a->clock_label : "Şimdi");
    n->severity = (uint8_t)severity;
}

static void sync_system_notifications(orbit_host *a)
{
    if (a->ota.candidate_ready) {
        char msg[96];
        snprintf(msg, sizeof(msg), "NopenOS %s doğrulandı ve kuruluma hazır.", a->ota.candidate_version);
        orbit_settings_notify_push(a, "Sistem Güncellemesi", msg, 1);
    }
    if (a->settings.audit_count > 0) {
        const magma_perm_audit_entry *e = &a->settings.audit[a->settings.audit_count - 1];
        char msg[96];
        snprintf(msg, sizeof(msg), "%s → %.56s engellendi", e->app[0] ? e->app : "Uygulama", e->path);
        orbit_settings_notify_push(a, "SIPAHI-PERM-001 Uyarısı", msg, 2);
    }
}

/* ---- /run/nopenium/perm IPC istemcisi ------------------------------------ */

static int perm_ipc_call(const orbit_host *a, const magma_perm_request *req, magma_perm_reply *rep)
{
    const char *sock = a->settings.perm_socket[0] ? a->settings.perm_socket : MAGMA_PERM_SOCKET;
    return magma_perm_call_at(sock, a->settings.perm_server_uid, req, rep, NULL);
}

static void load_group_rules(orbit_host *a)
{
    orbit_settings *st = &a->settings;
    st->rule_count = 0;
    if (!st->group_count)
        return;
    if (st->selected_group >= st->group_count)
        st->selected_group = 0;
    const char *gname = st->groups[st->selected_group].name;
    if (st->perm_connected) {
        magma_perm_request req = {
            .version = MAGMA_PERM_IPC_VERSION,
            .op = MAGMA_PERM_OP_GET_GROUP_RULES,
            .capability = MAGMA_PERM_CAP_READ
        };
        snprintf(req.group, sizeof(req.group), "%s", gname);
        magma_perm_reply rep = {0};
        if (perm_ipc_call(a, &req, &rep) == 0) {
            st->rule_count = rep.rule_count < MAGMA_PERM_REPLY_RULES ? rep.rule_count : MAGMA_PERM_REPLY_RULES;
            for (unsigned i = 0; i < st->rule_count; ++i)
                st->rules[i] = rep.rules[i];
        }
    } else {
        /* Çevrimdışı yedek (broker olmadan salt-okunur önizleme). */
        magma_perm_store tmp;
        magma_perm_store_init(&tmp, a->data_path ? a->data_path : "/Kabuk");
        for (unsigned i = 0; i < tmp.group_count; ++i) {
            if (!strcmp(tmp.groups[i].name, gname)) {
                st->rule_count = tmp.groups[i].rule_count < MAGMA_PERM_REPLY_RULES ?
                                 tmp.groups[i].rule_count : MAGMA_PERM_REPLY_RULES;
                for (unsigned r = 0; r < st->rule_count; ++r)
                    st->rules[r] = tmp.groups[i].rules[r];
                break;
            }
        }
    }
    if (st->selected_rule >= st->rule_count)
        st->selected_rule = 0;
    if (!st->target_path[0] && st->rule_count > 0)
        snprintf(st->target_path, sizeof(st->target_path), "%s", st->rules[st->selected_rule].path);
}

void orbit_settings_perm_refresh(orbit_host *a)
{
    orbit_settings *st = &a->settings;
    st->perm_connected = 0;
    st->group_count = 0;
    st->audit_count = 0;

    magma_perm_request req = {
        .version = MAGMA_PERM_IPC_VERSION,
        .op = MAGMA_PERM_OP_LIST_GROUPS,
        .capability = MAGMA_PERM_CAP_READ
    };
    magma_perm_reply rep = {0};
    if (perm_ipc_call(a, &req, &rep) == 0) {
        st->perm_connected = 1;
        st->landlock_abi = rep.landlock_abi;
        st->group_count = rep.group_count < MAGMA_PERM_MAX_GROUPS ? rep.group_count : MAGMA_PERM_MAX_GROUPS;
        for (unsigned i = 0; i < st->group_count; ++i)
            st->groups[i] = rep.groups[i];

        magma_perm_request areq = {
            .version = MAGMA_PERM_IPC_VERSION,
            .op = MAGMA_PERM_OP_GET_AUDIT,
            .capability = MAGMA_PERM_CAP_READ
        };
        magma_perm_reply arep = {0};
        if (perm_ipc_call(a, &areq, &arep) == 0) {
            st->audit_count = arep.audit_count < MAGMA_PERM_REPLY_AUDIT ? arep.audit_count : MAGMA_PERM_REPLY_AUDIT;
            for (unsigned i = 0; i < st->audit_count; ++i)
                st->audit[i] = arep.audit[i];
        }
    } else {
        st->landlock_abi = magma_perm_landlock_abi();
        magma_perm_store tmp;
        magma_perm_store_init(&tmp, a->data_path ? a->data_path : "/Kabuk");
        st->group_count = tmp.group_count;
        for (unsigned i = 0; i < tmp.group_count; ++i) {
            snprintf(st->groups[i].name, sizeof(st->groups[i].name), "%s", tmp.groups[i].name);
            st->groups[i].builtin = tmp.groups[i].builtin;
            st->groups[i].rule_count = tmp.groups[i].rule_count;
        }
    }
    load_group_rules(a);
    sync_system_notifications(a);
    a->model.changed = 1;
}

void orbit_settings_init(orbit_host *a)
{
    orbit_settings *st = &a->settings;
    memset(st, 0, sizeof(*st));
    st->brightness = 100;
    st->volume = 75;
    st->landlock_abi = magma_perm_landlock_abi();
    struct utsname u;
    if (uname(&u) == 0)
        snprintf(st->kernel_release, sizeof(st->kernel_release), "%.63s", u.release);
    else
        snprintf(st->kernel_release, sizeof(st->kernel_release), "Linux");
    snprintf(st->net.kind, sizeof(st->net.kind), "Bağlantı yok");
    orbit_settings_notify_push(a, "SIPAHI-001 Etkin", "Uygulama yalıtımı ve izin denetimi hazır.", 1);
}

void orbit_settings_open_system(orbit_host *a, const char *focus_path)
{
    a->settings.status[0] = 0;
    if (focus_path && focus_path[0]) {
        a->settings.sys_tab = ORBIT_SYS_TAB_PERMS;
        snprintf(a->settings.target_path, sizeof(a->settings.target_path), "%s", focus_path);
    }
    orbit_settings_perm_refresh(a);
    if (focus_path && focus_path[0]) {
        /* Hedef yolun bulunduğu kuralı seç (varsa). */
        for (unsigned i = 0; i < a->settings.rule_count; ++i)
            if (!strcmp(a->settings.rules[i].path, focus_path)) {
                a->settings.selected_rule = i;
                break;
            }
    }
}

void orbit_settings_open_display(orbit_host *a)
{
    a->settings.display_status[0] = 0;
    if (a->settings.brightness < 20 || a->settings.brightness > 100)
        a->settings.brightness = 100;
    a->model.changed = 1;
}

/* ---- Sistem Ayarları düzen & çizim ---------------------------------------- */

typedef struct {
    nui_rect tabs[3];
    nui_rect left_col;
    nui_rect right_col;
    nui_rect path_bar;
    nui_rect toggle[8];
    nui_rect refresh_btn;
    nui_rect goto_ota_btn;
    float pad;
} sys_layout;

static sys_layout compute_sys(nui_rect box)
{
    sys_layout l = {0};
    l.pad = 18;
    float w = box.width, h = box.height;
    float tab_w = fminf(184, (w - 2 * l.pad - 16) / 3.f);
    for (unsigned i = 0; i < 3; ++i)
        l.tabs[i] = (nui_rect){l.pad + i * (tab_w + 8), 14, tab_w, 34};
    l.refresh_btn = (nui_rect){w - l.pad - 96, 14, 96, 34};

    float body_y = 62, body_h = h - body_y - l.pad;
    float left_w = fminf(248, fmaxf(196, w * .23f));
    l.left_col = (nui_rect){l.pad, body_y, left_w, body_h};
    l.right_col = (nui_rect){l.left_col.x + left_w + 14, body_y, w - l.pad - (l.left_col.x + left_w + 14), body_h};

    float rx = l.right_col.x + 16, rw = l.right_col.width - 32;
    l.path_bar = (nui_rect){rx, l.right_col.y + 58, rw, 34};
    float grid_y = l.right_col.y + 104;
    float col_gap = 10, row_gap = 10;
    float cw = (rw - col_gap) * .5f;
    float ch = fminf(72, fmaxf(54, (l.right_col.y + l.right_col.height - 44 - grid_y - 3 * row_gap) / 4.f));
    for (unsigned i = 0; i < 8; ++i) {
        unsigned col = i % 2, row = i / 2;
        l.toggle[i] = (nui_rect){rx + col * (cw + col_gap), grid_y + row * (ch + row_gap), cw, ch};
    }
    l.goto_ota_btn = (nui_rect){l.right_col.x + 16, l.right_col.y + l.right_col.height - 54, 214, 38};
    return l;
}

static uint32_t current_group_mask(const orbit_host *a, const char **out_path)
{
    const orbit_settings *st = &a->settings;
    const char *gname = st->group_count ? st->groups[st->selected_group].name : "Kaptan";
    const char *path = st->target_path[0] ? st->target_path :
                       (st->rule_count ? st->rules[st->selected_rule].path : "Kullanicilar/user-2100");
    if (out_path)
        *out_path = path;
    if (!strcmp(gname, "Kaptan"))
        return PERM_TUMU;
    for (unsigned i = 0; i < st->rule_count; ++i)
        if (!strcmp(st->rules[i].path, path))
            return st->rules[i].mask;
    if (st->rule_count > 0 && st->selected_rule < st->rule_count) {
        if (out_path)
            *out_path = st->rules[st->selected_rule].path;
        return st->rules[st->selected_rule].mask;
    }
    return PERM_YOK;
}

nui_rect orbit_settings_sys_tab_rect(const orbit_host *a, unsigned tab)
{
    nui_rect dash = orbit_home_dashboard(a);
    sys_layout l = compute_sys(dash);
    return shift(l.tabs[tab < 3 ? tab : 0], dash);
}

nui_rect orbit_settings_group_rect(const orbit_host *a, unsigned index)
{
    nui_rect dash = orbit_home_dashboard(a);
    sys_layout l = compute_sys(dash);
    nui_rect r = {l.left_col.x + 10, l.left_col.y + 44 + index * 46, l.left_col.width - 20, 40};
    return shift(r, dash);
}

nui_rect orbit_settings_perm_toggle_rect(const orbit_host *a, unsigned bit_index)
{
    nui_rect dash = orbit_home_dashboard(a);
    sys_layout l = compute_sys(dash);
    return shift(l.toggle[bit_index < 8 ? bit_index : 0], dash);
}

void orbit_settings_system_view(orbit_host *a, nui_context *ui, nui_handle root, nui_rect box)
{
    orbit_settings *st = &a->settings;
    sys_layout l = compute_sys(box);
    nui_handle card = orbit_ui_surface(ui, root, box, NUI_CRIMSON_PANEL, 15);

    /* Üst 3 alt sekme */
    char audit_label[40];
    if (st->audit_count)
        snprintf(audit_label, sizeof(audit_label), "Denetim Günlüğü (%u)", st->audit_count);
    else
        snprintf(audit_label, sizeof(audit_label), "Denetim Günlüğü");
    const char *tab_names[3] = {"İzinler ve Gruplar", audit_label, "Sistem Özeti"};
    for (unsigned i = 0; i < 3; ++i) {
        if (st->sys_tab == i)
            orbit_ui_surface(ui, card, l.tabs[i], NUI_CRIMSON_ACTIVE, 9);
        else
            orbit_ui_panel(ui, card, l.tabs[i], BUTTON_BG, LINE, 9);
        orbit_ui_text(ui, card, l.tabs[i], tab_names[i], 12.5f, st->sys_tab == i ? INK : MUTED,
                      NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
    }
    draw_button(ui, card, l.refresh_btn, "Yenile", 0, 1, 12.5f);

    if (st->sys_tab == ORBIT_SYS_TAB_PERMS) {
        /* Sol: Grup Şablonları */
        orbit_ui_panel(ui, card, l.left_col, INSET_BG, LINE, 12);
        orbit_ui_text(ui, card, (nui_rect){l.left_col.x + 14, l.left_col.y + 10, l.left_col.width - 28, 24},
                      "Grup Şablonları", 14, INK, NUI_TEXT_BOLD);
        for (unsigned i = 0; i < st->group_count && i < 8; ++i) {
            nui_rect gr = {l.left_col.x + 10, l.left_col.y + 44 + i * 46, l.left_col.width - 20, 40};
            if (i == st->selected_group)
                orbit_ui_surface(ui, card, gr, NUI_CRIMSON_ACTIVE, 9);
            else
                orbit_ui_panel(ui, card, gr, TILE_BG, LINE, 9);
            orbit_ui_text(ui, card, (nui_rect){gr.x + 12, gr.y + 3, gr.width - 78, 18},
                          group_display_name(st->groups[i].name), 13, INK, NUI_TEXT_BOLD);
            char sub[32];
            snprintf(sub, sizeof(sub), "%s · %u kural", st->groups[i].builtin ? "Yerleşik" : "Özel",
                     st->groups[i].rule_count);
            orbit_ui_text(ui, card, (nui_rect){gr.x + 12, gr.y + 21, gr.width - 24, 15},
                          sub, 10.5f, i == st->selected_group ? 0xf2f4f8ccu : MUTED, 0);
        }

        /* Sağ: 8 Net İzin Anahtarı */
        orbit_ui_panel(ui, card, l.right_col, INSET_BG, LINE, 12);
        const char *gname = st->group_count ? st->groups[st->selected_group].name : "Kaptan";
        int is_kaptan = !strcmp(gname, "Kaptan");
        const char *active_path = NULL;
        uint32_t mask = current_group_mask(a, &active_path);

        char heading[96];
        snprintf(heading, sizeof(heading), "%s  ·  8 İzin Denetimi", group_display_name(gname));
        orbit_ui_text(ui, card, (nui_rect){l.right_col.x + 16, l.right_col.y + 12, l.right_col.width - 310, 28},
                      heading, 15.5f, INK, NUI_TEXT_BOLD);

        if (is_kaptan) {
            nui_rect badge = {l.right_col.x + l.right_col.width - 284, l.right_col.y + 12, 268, 28};
            orbit_ui_surface(ui, card, badge, NUI_CRIMSON_DONE, 8);
            orbit_ui_text(ui, card, badge, "NOPEN_DATA tam yetkili · Kilitlenemez", 11.5f, GOOD_INK,
                          NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
        } else {
            nui_rect badge = {l.right_col.x + l.right_col.width - 200, l.right_col.y + 12, 184, 28};
            orbit_ui_panel(ui, card, badge, TILE_BG, LINE, 8);
            orbit_ui_text(ui, card, badge, st->perm_connected ? "Canlı IPC · Varsayılan Ret" : "Yerel Önizleme",
                          11.5f, st->perm_connected ? GOOD_INK : MUTED, NUI_TEXT_CENTER | NUI_TEXT_BOLD);
        }

        /* Hedef Yol şeridi */
        orbit_ui_panel(ui, card, l.path_bar, TILE_BG, LINE, 8);
        char path_line[300];
        snprintf(path_line, sizeof(path_line), "Hedef Yol:  %s", active_path ? active_path : "/");
        orbit_ui_text(ui, card, (nui_rect){l.path_bar.x + 12, l.path_bar.y, l.path_bar.width - 130, l.path_bar.height},
                      path_line, 12.5f, INK, 0);
        if (st->rule_count > 1) {
            nui_rect next_rule = {l.path_bar.x + l.path_bar.width - 108, l.path_bar.y + 4, 102, 26};
            draw_button(ui, card, next_rule, "Yol Değiştir", 0, 1, 11.5f);
        }

        /* 8 İzin Anahtarı (2×4 sabit şekil sayısı -> dar kısmi yenileme!) */
        for (unsigned i = 0; i < 8; ++i) {
            nui_rect r = l.toggle[i];
            int on = (mask & perm_items[i].bit) != 0;
            orbit_ui_panel(ui, card, r, TILE_BG, on ? 0x3b4152ffu : LINE, 10);
            orbit_ui_text(ui, card, (nui_rect){r.x + 14, r.y + 8, r.width - 74, 20},
                          perm_items[i].title, 13.5f, INK, NUI_TEXT_BOLD);
            orbit_ui_text(ui, card, (nui_rect){r.x + 14, r.y + 30, r.width - 74, 18},
                          perm_items[i].desc, 11, MUTED, 0);
            draw_switch(ui, card, r.x + r.width - 54, r.y + (r.height - 22) * .5f, on, is_kaptan);
        }

        if (st->status[0])
            orbit_ui_text(ui, card, (nui_rect){l.right_col.x + 16, l.right_col.y + l.right_col.height - 30,
                                               l.right_col.width - 32, 22},
                          st->status, 12, st->status_good ? GOOD_INK : BAD_INK, 0);
    } else if (st->sys_tab == ORBIT_SYS_TAB_AUDIT) {
        nui_rect full = {l.pad, 62, box.width - 2 * l.pad, box.height - 62 - l.pad};
        orbit_ui_panel(ui, card, full, INSET_BG, LINE, 12);
        orbit_ui_text(ui, card, (nui_rect){full.x + 16, full.y + 12, full.width - 220, 24},
                      "SIPAHI-PERM-001 Canlı Denetim Günlüğü", 15, INK, NUI_TEXT_BOLD);
        char sub[64];
        snprintf(sub, sizeof(sub), "%u kayıt  ·  /run/nopenium/perm", st->audit_count);
        orbit_ui_text(ui, card, (nui_rect){full.x + full.width - 230, full.y + 14, 214, 20},
                      sub, 12, MUTED, 0);

        float hy = full.y + 44, x = full.x + 16, rw = full.width - 32;
        orbit_ui_text(ui, card, (nui_rect){x, hy, 72, 20}, "Saat", 11.5f, MUTED, NUI_TEXT_BOLD);
        orbit_ui_text(ui, card, (nui_rect){x + 76, hy, 148, 20}, "Uygulama", 11.5f, MUTED, NUI_TEXT_BOLD);
        orbit_ui_text(ui, card, (nui_rect){x + 228, hy, rw - 570, 20}, "Hedef Yol", 11.5f, MUTED, NUI_TEXT_BOLD);
        orbit_ui_text(ui, card, (nui_rect){x + rw - 336, hy, 120, 20}, "İstenen İzin", 11.5f, MUTED, NUI_TEXT_BOLD);
        orbit_ui_text(ui, card, (nui_rect){x + rw - 210, hy, 84, 20}, "Sonuç", 11.5f, MUTED, NUI_TEXT_BOLD);
        orbit_ui_text(ui, card, (nui_rect){x + rw - 122, hy, 122, 20}, "Eylem", 11.5f, MUTED, NUI_TEXT_BOLD);
        orbit_ui_panel(ui, card, (nui_rect){x, hy + 24, rw, 1}, NUI_CRIMSON_DIVIDER, 0, 0);

        if (!st->audit_count) {
            orbit_ui_text(ui, card, (nui_rect){full.x + 40, full.y + full.height * .45f, full.width - 80, 28},
                          "Engellenen erişim kaydı yok · Sistem temiz", 15, MUTED, NUI_TEXT_CENTER);
        } else {
            unsigned max_rows = (unsigned)fmaxf(1, floorf((full.height - 108) / 42.f));
            for (unsigned i = 0; i < st->audit_count && i < max_rows; ++i) {
                /* En yeni kayıt üstte. */
                const magma_perm_audit_entry *e = &st->audit[st->audit_count - 1 - i];
                float ry = hy + 32 + i * 42;
                orbit_ui_panel(ui, card, (nui_rect){x, ry, rw, 36}, TILE_BG, LINE, 8);
                struct tm lt;
                time_t ts = (time_t)e->timestamp;
                char tbuf[16] = "—";
                if (localtime_r(&ts, &lt))
                    snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", lt.tm_hour % 24, lt.tm_min % 60, lt.tm_sec % 60);
                char pmask[96];
                format_perm_turkish(e->requested_mask, pmask);
                orbit_ui_text(ui, card, (nui_rect){x + 8, ry, 68, 36}, tbuf, 12, MUTED, 0);
                orbit_ui_text(ui, card, (nui_rect){x + 76, ry, 148, 36}, e->app[0] ? e->app : "bilinmeyen", 12.5f, INK, NUI_TEXT_BOLD);
                orbit_ui_text(ui, card, (nui_rect){x + 228, ry, fmaxf(80, rw - 570), 36}, e->path, 12, INK, 0);
                orbit_ui_text(ui, card, (nui_rect){x + rw - 336, ry, 120, 36}, pmask, 11.5f, WARN_INK, 0);
                orbit_ui_surface(ui, card, (nui_rect){x + rw - 210, ry + 6, 82, 24}, NUI_CRIMSON_IN_PROGRESS, 6);
                orbit_ui_text(ui, card, (nui_rect){x + rw - 210, ry + 6, 82, 24}, "Engellendi", 11, BAD_INK,
                              NUI_TEXT_CENTER | NUI_TEXT_BOLD);
                draw_button(ui, card, (nui_rect){x + rw - 122, ry + 5, 58, 26}, "Kural", 0, 1, 11);
                draw_button(ui, card, (nui_rect){x + rw - 60, ry + 5, 56, 26}, "İzin Ver", 1, st->perm_connected, 11);
            }
        }
        if (st->status[0])
            orbit_ui_text(ui, card, (nui_rect){x, full.y + full.height - 28, rw, 20},
                          st->status, 12, st->status_good ? GOOD_INK : BAD_INK, 0);
    } else {
        /* Sistem Özeti: 2 sütun */
        float bw = (box.width - 2 * l.pad - 14) * .5f, bh = box.height - 62 - l.pad;
        nui_rect c1 = {l.pad, 62, bw, bh}, c2 = {l.pad + bw + 14, 62, bw, bh};
        orbit_ui_panel(ui, card, c1, INSET_BG, LINE, 12);
        orbit_ui_panel(ui, card, c2, INSET_BG, LINE, 12);

        orbit_ui_text(ui, card, (nui_rect){c1.x + 18, c1.y + 14, c1.width - 36, 24},
                      "Sistem ve A/B Çekirdek", 15, INK, NUI_TEXT_BOLD);
        char slot_text[64], disk_text[64];
        snprintf(slot_text, sizeof(slot_text), "Yuva %c  ·  %s",
                 a->ota.active_slot ? (char)a->ota.active_slot : 'A',
                 a->ota.active_healthy ? "Aktif ve Sağlıklı" : "Hazır");
        if (a->storage.total)
            snprintf(disk_text, sizeof(disk_text), "NOPEN_DATA  (%.0f MiB boş)",
                     (a->storage.total - a->storage.used) / 1048576.0);
        else
            snprintf(disk_text, sizeof(disk_text), "Bağlı değil");
        const char *k1[4] = {"Sürüm", "Çekirdek", "Aktif Yuva", "Depolama"};
        const char *v1[4] = {
            a->ota.current_version[0] ? a->ota.current_version : "1.0.0",
            st->kernel_release, slot_text, disk_text
        };
        for (unsigned i = 0; i < 4; ++i) {
            float ry = c1.y + 52 + i * 54;
            orbit_ui_text(ui, card, (nui_rect){c1.x + 18, ry, c1.width - 36, 16}, k1[i], 11.5f, MUTED, 0);
            orbit_ui_text(ui, card, (nui_rect){c1.x + 18, ry + 18, c1.width - 36, 22}, v1[i], 13.5f, INK, NUI_TEXT_BOLD);
            orbit_ui_panel(ui, card, (nui_rect){c1.x + 18, ry + 46, c1.width - 36, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
        }

        orbit_ui_text(ui, card, (nui_rect){c2.x + 18, c2.y + 14, c2.width - 36, 24},
                      "SIPAHI Güvenlik ve Yalıtım", 15, INK, NUI_TEXT_BOLD);
        char ll_text[64], ipc_text[64];
        if (st->landlock_abi >= 1)
            snprintf(ll_text, sizeof(ll_text), "Etkin  ·  landlock_abi=%d", st->landlock_abi);
        else
            snprintf(ll_text, sizeof(ll_text), "Çekirdekte desteklenmiyor (abi=%d)", st->landlock_abi);
        snprintf(ipc_text, sizeof(ipc_text), "/run/nopenium/perm  ·  %s",
                 st->perm_connected ? "Bağlı (SO_PEERPIDFD)" : "Çevrimdışı");
        const char *k2[3] = {"Linux Landlock LSM", "SIPAHI-001 Yalıtımı", "İzin Denetim Aracısı"};
        const char *v2[3] = {ll_text, "Profil B  ·  seccomp-bpf + cgroup v2 + netns", ipc_text};
        for (unsigned i = 0; i < 3; ++i) {
            float ry = c2.y + 52 + i * 54;
            orbit_ui_text(ui, card, (nui_rect){c2.x + 18, ry, c2.width - 36, 16}, k2[i], 11.5f, MUTED, 0);
            orbit_ui_text(ui, card, (nui_rect){c2.x + 18, ry + 18, c2.width - 36, 22}, v2[i], 13.5f,
                          i == 0 && st->landlock_abi >= 1 ? GOOD_INK : INK, NUI_TEXT_BOLD);
            orbit_ui_panel(ui, card, (nui_rect){c2.x + 18, ry + 46, c2.width - 36, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
        }
        draw_button(ui, card, (nui_rect){c2.x + 18, c2.y + c2.height - 56, 224, 38},
                    "Güncelleme Odası'na Git", 1, 1, 13);
    }
}

void orbit_settings_system_effects(orbit_host *a, nui_rect box)
{
    (void)a;
    (void)box;
}

int orbit_settings_system_click(orbit_host *a, nui_rect box, float x, float y, uint32_t action)
{
    if (action != NPI_UP)
        return 1;
    orbit_settings *st = &a->settings;
    sys_layout l = compute_sys(box);
    float rx = x - box.x, ry = y - box.y;

    for (unsigned i = 0; i < 3; ++i) {
        if (contains(l.tabs[i], rx, ry)) {
            st->sys_tab = i;
            st->status[0] = 0;
            if (i == ORBIT_SYS_TAB_AUDIT || i == ORBIT_SYS_TAB_PERMS)
                orbit_settings_perm_refresh(a);
            a->model.changed = 1;
            return 1;
        }
    }
    if (contains(l.refresh_btn, rx, ry)) {
        orbit_settings_perm_refresh(a);
        snprintf(st->status, sizeof(st->status), "Güncel veriler yüklendi");
        st->status_good = 1;
        return 1;
    }

    if (st->sys_tab == ORBIT_SYS_TAB_PERMS) {
        for (unsigned i = 0; i < st->group_count && i < 8; ++i) {
            nui_rect gr = {l.left_col.x + 10, l.left_col.y + 44 + i * 46, l.left_col.width - 20, 40};
            if (contains(gr, rx, ry)) {
                st->selected_group = i;
                st->selected_rule = 0;
                st->target_path[0] = 0;
                st->status[0] = 0;
                load_group_rules(a);
                a->model.changed = 1;
                return 1;
            }
        }
        if (st->rule_count > 1) {
            nui_rect next_rule = {l.path_bar.x + l.path_bar.width - 108, l.path_bar.y + 4, 102, 26};
            if (contains(next_rule, rx, ry)) {
                st->selected_rule = (st->selected_rule + 1) % st->rule_count;
                snprintf(st->target_path, sizeof(st->target_path), "%s", st->rules[st->selected_rule].path);
                a->model.changed = 1;
                return 1;
            }
        }
        for (unsigned i = 0; i < 8; ++i) {
            if (!contains(l.toggle[i], rx, ry))
                continue;
            const char *gname = st->group_count ? st->groups[st->selected_group].name : "Kaptan";
            if (!strcmp(gname, "Kaptan")) {
                snprintf(st->status, sizeof(st->status), "Kaptan yetkisi kapatılamaz · NOPEN_DATA korumalı");
                st->status_good = 0;
                a->model.changed = 1;
                return 1;
            }
            const char *path = NULL;
            uint32_t old_mask = current_group_mask(a, &path);
            uint32_t new_mask = old_mask ^ perm_items[i].bit;
            if (st->perm_connected) {
                magma_perm_request req = {
                    .version = MAGMA_PERM_IPC_VERSION,
                    .op = MAGMA_PERM_OP_GROUP_SET_RULE,
                    .capability = MAGMA_PERM_CAP_KAPTAN,
                    .mask = new_mask
                };
                snprintf(req.group, sizeof(req.group), "%s", gname);
                snprintf(req.path, sizeof(req.path), "%s", path ? path : "Kullanicilar/user-2100");
                magma_perm_reply rep = {0};
                int rc = perm_ipc_call(a, &req, &rep);
                if (rc == 0) {
                    load_group_rules(a);
                    snprintf(st->status, sizeof(st->status), "%s izni %s · Atomik kaydedildi",
                             perm_items[i].title, (new_mask & perm_items[i].bit) ? "açıldı" : "kapatıldı");
                    st->status_good = 1;
                } else {
                    snprintf(st->status, sizeof(st->status), "Kural değiştirilemedi (hata=%d)", rc);
                    st->status_good = 0;
                }
            } else {
                /* Çevrimdışı önizlemede yerel kural tamponunu güncelle */
                if (st->rule_count > 0 && st->selected_rule < st->rule_count)
                    st->rules[st->selected_rule].mask = new_mask;
                snprintf(st->status, sizeof(st->status), "Çevrimdışı önizleme · %s %s",
                         perm_items[i].title, (new_mask & perm_items[i].bit) ? "açık" : "kapalı");
                st->status_good = 1;
            }
            a->model.changed = 1;
            return 1;
        }
    } else if (st->sys_tab == ORBIT_SYS_TAB_AUDIT && st->audit_count > 0) {
        nui_rect full = {l.pad, 62, box.width - 2 * l.pad, box.height - 62 - l.pad};
        float hy = full.y + 44, x = full.x + 16, rw = full.width - 32;
        unsigned max_rows = (unsigned)fmaxf(1, floorf((full.height - 108) / 42.f));
        for (unsigned i = 0; i < st->audit_count && i < max_rows; ++i) {
            const magma_perm_audit_entry *e = &st->audit[st->audit_count - 1 - i];
            float ry_row = hy + 32 + i * 42;
            nui_rect go_btn = {x + rw - 122, ry_row + 5, 58, 26};
            nui_rect allow_btn = {x + rw - 60, ry_row + 5, 56, 26};
            if (contains(go_btn, rx, ry)) {
                snprintf(st->target_path, sizeof(st->target_path), "%s", e->path);
                st->sys_tab = ORBIT_SYS_TAB_PERMS;
                a->model.changed = 1;
                return 1;
            }
            if (contains(allow_btn, rx, ry) && st->perm_connected) {
                magma_perm_request req = {
                    .version = MAGMA_PERM_IPC_VERSION,
                    .op = MAGMA_PERM_OP_APP_SET_OVERRIDE,
                    .capability = MAGMA_PERM_CAP_KAPTAN,
                    .mask = e->requested_mask ? e->requested_mask : PERM_OKU
                };
                snprintf(req.app, sizeof(req.app), "%s", e->app[0] ? e->app : "uygulama");
                snprintf(req.path, sizeof(req.path), "%s", e->path[0] ? e->path : "Ortak");
                magma_perm_reply rep = {0};
                int rc = perm_ipc_call(a, &req, &rep);
                if (rc == 0) {
                    snprintf(st->status, sizeof(st->status), "%s için özel onay verildi", req.app);
                    st->status_good = 1;
                } else {
                    snprintf(st->status, sizeof(st->status), "Onay verilemedi (hata=%d)", rc);
                    st->status_good = 0;
                }
                a->model.changed = 1;
                return 1;
            }
        }
    } else if (st->sys_tab == ORBIT_SYS_TAB_SUMMARY) {
        float bw = (box.width - 2 * l.pad - 14) * .5f, bh = box.height - 62 - l.pad;
        nui_rect c2 = {l.pad + bw + 14, 62, bw, bh};
        nui_rect ota_btn = {c2.x + 18, c2.y + c2.height - 56, 224, 38};
        if (contains(ota_btn, rx, ry)) {
            a->home_room = ORBIT_ROOM_UPDATES;
            orbit_update_room_open(a);
            a->model.changed = 1;
            return 1;
        }
    }
    return 1;
}

/* ---- Ekran Ayarları ------------------------------------------------------- */

typedef struct {
    nui_rect left, right;
    nui_rect dpi_btn[3];
    nui_rect bright_minus, bright_track, bright_plus;
    nui_rect night_row;
    nui_rect devtools_row, power_save_row;
} disp_layout;

static disp_layout compute_disp(nui_rect box)
{
    disp_layout l = {0};
    float pad = 18, gap = 16;
    float lw = roundf((box.width - 2 * pad - gap) * .56f);
    l.left = (nui_rect){pad, pad, lw, box.height - 2 * pad};
    l.right = (nui_rect){pad + lw + gap, pad, box.width - 2 * pad - gap - lw, box.height - 2 * pad};

    float lx = l.left.x + 18, inner = l.left.width - 36;
    float bw = (inner - 16) / 3.f;
    for (unsigned i = 0; i < 3; ++i)
        l.dpi_btn[i] = (nui_rect){lx + i * (bw + 8), l.left.y + 132, bw, 38};
    l.bright_minus = (nui_rect){lx, l.left.y + 224, 34, 30};
    l.bright_plus = (nui_rect){lx + inner - 34, l.left.y + 224, 34, 30};
    l.bright_track = (nui_rect){lx + 44, l.left.y + 234, inner - 88, 10};
    l.night_row = (nui_rect){lx, l.left.y + 276, inner, 52};

    float rx = l.right.x + 18, rinner = l.right.width - 36;
    l.devtools_row = (nui_rect){rx, l.right.y + 188, rinner, 54};
    l.power_save_row = (nui_rect){rx, l.right.y + 254, rinner, 54};
    return l;
}

nui_rect orbit_settings_dpi_rect(const orbit_host *a, unsigned index)
{
    nui_rect dash = orbit_home_dashboard(a);
    disp_layout l = compute_disp(dash);
    return shift(l.dpi_btn[index < 3 ? index : 0], dash);
}

void orbit_settings_display_view(orbit_host *a, nui_context *ui, nui_handle root, nui_rect box)
{
    orbit_settings *st = &a->settings;
    disp_layout l = compute_disp(box);
    nui_handle card = orbit_ui_surface(ui, root, box, NUI_CRIMSON_PANEL, 15);

    /* Sol Kart: Çözünürlük, DPI, Parlaklık ve Gece Işığı */
    orbit_ui_panel(ui, card, l.left, INSET_BG, LINE, 12);
    float lx = l.left.x + 18, inner = l.left.width - 36;
    orbit_ui_text(ui, card, (nui_rect){lx, l.left.y + 14, inner, 26}, "Ekran ve Ölçekleme", 16, INK, NUI_TEXT_BOLD);
    char res[80];
    unsigned cur_dpi = a->dpi ? a->dpi : 1000u;
    snprintf(res, sizeof(res), "Aktif Mod:  %u × %u  ·  KMS/DRM  ·  %%%u", a->width, a->height, cur_dpi / 10);
    orbit_ui_text(ui, card, (nui_rect){lx, l.left.y + 46, inner, 24}, res, 13.5f, INK, 0);
    orbit_ui_panel(ui, card, (nui_rect){lx, l.left.y + 80, inner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);

    orbit_ui_text(ui, card, (nui_rect){lx, l.left.y + 98, inner, 22},
                  "Canlı DPI Ölçeği (Sıfır Tahsis · Kalıcı)", 13, MUTED, NUI_TEXT_BOLD);
    static const unsigned dpis[3] = {1000, 1250, 1500};
    static const char *const dpi_labels[3] = {"%100", "%125", "%150"};
    for (unsigned i = 0; i < 3; ++i)
        draw_button(ui, card, l.dpi_btn[i], dpi_labels[i], cur_dpi == dpis[i], 1, 13.5f);

    char btitle[48];
    snprintf(btitle, sizeof(btitle), "Parlaklık   %%%u", st->brightness);
    orbit_ui_text(ui, card, (nui_rect){lx, l.left.y + 194, inner, 22}, btitle, 13, INK, NUI_TEXT_BOLD);
    draw_button(ui, card, l.bright_minus, "−", 0, st->brightness > 20, 15);
    draw_button(ui, card, l.bright_plus, "+", 0, st->brightness < 100, 15);
    orbit_ui_panel(ui, card, l.bright_track, SWITCH_OFF_BG, 0, 5);
    float frac = (float)(st->brightness - 20) / 80.f;
    if (frac < 0.04f) frac = 0.04f;
    orbit_ui_surface(ui, card, (nui_rect){l.bright_track.x, l.bright_track.y,
                                          l.bright_track.width * frac, l.bright_track.height},
                     NUI_CRIMSON_ACTIVE, 5);

    orbit_ui_panel(ui, card, l.night_row, TILE_BG, LINE, 10);
    orbit_ui_text(ui, card, (nui_rect){l.night_row.x + 14, l.night_row.y + 7, l.night_row.width - 76, 18},
                  "Gece Işığı", 13.5f, INK, NUI_TEXT_BOLD);
    orbit_ui_text(ui, card, (nui_rect){l.night_row.x + 14, l.night_row.y + 27, l.night_row.width - 76, 16},
                  "Göz yorgunluğunu azaltan sıcak renk filtresi", 11, MUTED, 0);
    draw_switch(ui, card, l.night_row.x + l.night_row.width - 56, l.night_row.y + 15, (int)st->night_light, 0);

    if (st->display_status[0])
        orbit_ui_text(ui, card, (nui_rect){lx, l.left.y + l.left.height - 32, inner, 22},
                      st->display_status, 12, GOOD_INK, 0);

    /* Sağ Kart: Çizim Motoru Durumu */
    orbit_ui_panel(ui, card, l.right, INSET_BG, LINE, 12);
    float rx = l.right.x + 18, rinner = l.right.width - 36;
    orbit_ui_text(ui, card, (nui_rect){rx, l.right.y + 14, rinner, 26}, "Çizim Motoru ve Tanılama", 16, INK, NUI_TEXT_BOLD);
    const char *mkeys[3] = {"Boşta Uyku", "Kısmi Yenileme", "Sıcak Kare Tahsis"};
    const char *mvals[3] = {"0 FPS · Etkin", "VK_ATTACHMENT_LOAD_OP_LOAD", "alloc_count=0 · free_count=0"};
    for (unsigned i = 0; i < 3; ++i) {
        float my = l.right.y + 52 + i * 40;
        orbit_ui_text(ui, card, (nui_rect){rx, my, rinner * .46f, 24}, mkeys[i], 12.5f, MUTED, 0);
        orbit_ui_text(ui, card, (nui_rect){rx + rinner * .46f, my, rinner * .54f, 24}, mvals[i], 12.5f, GOOD_INK, NUI_TEXT_BOLD);
        orbit_ui_panel(ui, card, (nui_rect){rx, my + 32, rinner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
    }

    orbit_ui_panel(ui, card, l.devtools_row, TILE_BG, LINE, 10);
    orbit_ui_text(ui, card, (nui_rect){l.devtools_row.x + 14, l.devtools_row.y + 8, rinner - 76, 18},
                  "DevTools Hasar Kutusu (damage_rect)", 13, INK, NUI_TEXT_BOLD);
    orbit_ui_text(ui, card, (nui_rect){l.devtools_row.x + 14, l.devtools_row.y + 28, rinner - 76, 16},
                  "Kısmi yenileme dikdörtgenini ekranda vurgula", 11, MUTED, 0);
    draw_switch(ui, card, l.devtools_row.x + l.devtools_row.width - 56, l.devtools_row.y + 16, (int)a->devtools, 0);

    orbit_ui_panel(ui, card, l.power_save_row, TILE_BG, LINE, 10);
    orbit_ui_text(ui, card, (nui_rect){l.power_save_row.x + 14, l.power_save_row.y + 8, rinner - 76, 18},
                  "Pil Tasarrufu", 13, INK, NUI_TEXT_BOLD);
    orbit_ui_text(ui, card, (nui_rect){l.power_save_row.x + 14, l.power_save_row.y + 28, rinner - 76, 16},
                  "Cam bulanıklığı ve parıltı katmanlarını azalt", 11, MUTED, 0);
    draw_switch(ui, card, l.power_save_row.x + l.power_save_row.width - 56, l.power_save_row.y + 16,
                (int)a->canvas.pil_tasarrufu, 0);
}

void orbit_settings_display_effects(orbit_host *a, nui_rect box)
{
    (void)a;
    (void)box;
}

int orbit_settings_display_click(orbit_host *a, nui_rect box, float x, float y, uint32_t action)
{
    if (action != NPI_UP)
        return 1;
    orbit_settings *st = &a->settings;
    disp_layout l = compute_disp(box);
    float rx = x - box.x, ry = y - box.y;
    static const unsigned dpis[3] = {1000, 1250, 1500};
    for (unsigned i = 0; i < 3; ++i) {
        if (contains(l.dpi_btn[i], rx, ry)) {
            if (a->dpi != dpis[i]) {
                a->dpi = dpis[i];
                a->force_full = 1;
                snprintf(st->display_status, sizeof(st->display_status),
                         "DPI ölçeği %%%u olarak uygulandı", dpis[i] / 10);
                save_display_prefs(a);
                a->model.changed = 1;
            }
            return 1;
        }
    }
    if (contains(l.bright_minus, rx, ry)) {
        st->brightness = st->brightness > 30 ? st->brightness - 10 : 20;
        save_display_prefs(a);
        a->model.changed = 1;
        return 1;
    }
    if (contains(l.bright_plus, rx, ry)) {
        st->brightness = st->brightness < 90 ? st->brightness + 10 : 100;
        save_display_prefs(a);
        a->model.changed = 1;
        return 1;
    }
    nui_rect track_hit = {l.bright_track.x, l.bright_track.y - 10, l.bright_track.width, l.bright_track.height + 20};
    if (contains(track_hit, rx, ry)) {
        float t = (rx - l.bright_track.x) / l.bright_track.width;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        st->brightness = 20u + (unsigned)roundf(t * 80.f);
        save_display_prefs(a);
        a->model.changed = 1;
        return 1;
    }
    if (contains(l.night_row, rx, ry)) {
        st->night_light ^= 1u;
        save_display_prefs(a);
        a->model.changed = 1;
        return 1;
    }
    if (contains(l.devtools_row, rx, ry)) {
        a->devtools ^= 1u;
        a->model.changed = 1;
        return 1;
    }
    if (contains(l.power_save_row, rx, ry)) {
        a->canvas.pil_tasarrufu ^= 1u;
        a->force_full = 1;
        a->model.changed = 1;
        return 1;
    }
    return 1;
}

/* ---- Sağ Üst Çubuk Hızlı Panelleri (Popover) + Kilit Ekranı --------------- */

static nui_rect popover_rect(const orbit_host *a)
{
    float w = ui_w(a), pw = 340, ph = 240;
    if (a->settings.popover == ORBIT_POPOVER_NOTIFY)
        ph = 328;
    else if (a->settings.popover == ORBIT_POPOVER_POWER)
        ph = a->settings.power_confirm ? 268 : 216;
    else if (a->settings.popover == ORBIT_POPOVER_NET)
        ph = 236;
    else if (a->settings.popover == ORBIT_POPOVER_AUDIO)
        ph = 208;
    float px = w - pw - 20;
    if (a->settings.popover == ORBIT_POPOVER_NET)
        px = fminf(w - pw - 20, w - 316 - pw * .5f);
    else if (a->settings.popover == ORBIT_POPOVER_AUDIO)
        px = fminf(w - pw - 20, w - 272 - pw * .5f);
    else if (a->settings.popover == ORBIT_POPOVER_NOTIFY)
        px = fminf(w - pw - 20, w - 228 - pw * .5f);
    if (px < 20) px = 20;
    return (nui_rect){px, 48, pw, ph};
}

nui_rect orbit_settings_power_btn_rect(const orbit_host *a, unsigned index)
{
    nui_rect p = popover_rect(a);
    float inner = p.width - 32;
    if (index == 3 || index == 4) {
        float bw = (inner - 10) * .5f;
        return (nui_rect){p.x + 16 + (index == 4 ? bw + 10 : 0), p.y + 222, bw, 34};
    }
    return (nui_rect){p.x + 16, p.y + 54 + index * 48, inner, 40};
}

void orbit_settings_popover_toggle(orbit_host *a, unsigned popover)
{
    orbit_settings *st = &a->settings;
    if (st->popover == popover) {
        st->popover = ORBIT_POPOVER_NONE;
        st->power_confirm = ORBIT_POWER_CONFIRM_NONE;
        a->model.changed = 1;
        return;
    }
    st->popover = popover;
    st->power_confirm = ORBIT_POWER_CONFIRM_NONE;
    if (popover == ORBIT_POPOVER_NET) {
        (void)magma_orbit_network_read(&st->net);
    } else if (popover == ORBIT_POPOVER_AUDIO) {
        st->audio_available = magma_orbit_audio_available();
    } else if (popover == ORBIT_POPOVER_NOTIFY) {
        sync_system_notifications(a);
    }
    a->model.changed = 1;
}

void orbit_settings_popover_close(orbit_host *a)
{
    if (a->settings.popover || a->settings.power_confirm) {
        a->settings.popover = ORBIT_POPOVER_NONE;
        a->settings.power_confirm = ORBIT_POWER_CONFIRM_NONE;
        a->model.changed = 1;
    }
}

nui_rect orbit_settings_popover_bounds(const orbit_host *a)
{
    return a->settings.popover ? popover_rect(a) : (nui_rect){0, 0, 0, 0};
}

void orbit_settings_popover_view(orbit_host *a, nui_context *ui, nui_handle root)
{
    orbit_settings *st = &a->settings;
    if (st->locked) {
        float w = ui_w(a), h = ui_h(a);
        orbit_ui_panel(ui, root, (nui_rect){0, 0, w, h}, 0x0b0c10e8u, 0, 0);
        nui_rect box = {w * .5f - 190, h * .5f - 96, 380, 192};
        nui_handle c = orbit_ui_panel(ui, root, box, 0x14161dffu, LINE, 16);
        orbit_ui_text(ui, c, (nui_rect){20, 26, 340, 28}, "Oturum Kilitli", 20, INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD);
        orbit_ui_text(ui, c, (nui_rect){20, 62, 340, 24}, "NopenOS · Kaptan Oturumu", 13, MUTED, NUI_TEXT_CENTER);
        draw_button(ui, c, (nui_rect){95, 118, 190, 42}, "Kilidi Aç", 1, 1, 14);
        return;
    }
    if (!st->popover)
        return;
    nui_rect p = popover_rect(a);
    orbit_ui_panel(ui, root, (nui_rect){p.x - 4, p.y + 4, p.width + 8, p.height + 6}, 0x04050899u, 0, 16);
    nui_handle card = orbit_ui_panel(ui, root, p, 0x14161dffu, LINE, 14);
    float inner = p.width - 32;

    if (st->popover == ORBIT_POPOVER_NET) {
        orbit_ui_text(ui, card, (nui_rect){16, 12, inner - 110, 26}, "Ağ Bağlantısı", 15, INK, NUI_TEXT_BOLD);
        nui_rect badge = {p.width - 122, 12, 106, 26};
        orbit_ui_surface(ui, card, badge, st->net.connected ? NUI_CRIMSON_DONE : NUI_CRIMSON_WAITING, 7);
        orbit_ui_text(ui, card, badge, st->net.kind, 11.5f, st->net.connected ? GOOD_INK : MUTED,
                      NUI_TEXT_CENTER | NUI_TEXT_BOLD);
        orbit_ui_panel(ui, card, (nui_rect){16, 46, inner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);

        char iface_line[64], ip_line[64];
        snprintf(iface_line, sizeof(iface_line), "Arayüz:  %s", st->net.iface[0] ? st->net.iface : "Etkin arayüz yok");
        snprintf(ip_line, sizeof(ip_line), "IPv4:  %s", st->net.ip[0] ? st->net.ip : "Atanmadı");
        orbit_ui_text(ui, card, (nui_rect){16, 60, inner, 22}, iface_line, 13, INK, 0);
        orbit_ui_text(ui, card, (nui_rect){16, 86, inner, 22}, ip_line, 13, INK, 0);
        orbit_ui_panel(ui, card, (nui_rect){16, 120, inner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);

        orbit_ui_text(ui, card, (nui_rect){16, 134, inner, 20}, "Kablosuz Ağlar", 12, MUTED, NUI_TEXT_BOLD);
        orbit_ui_panel(ui, card, (nui_rect){16, 160, inner, 54}, INSET_BG, LINE, 9);
        orbit_ui_text(ui, card, (nui_rect){26, 168, inner - 20, 38},
                      st->net.has_wifi ? "Wi-Fi bağdaştırıcısı hazır · Tarama beklemede"
                                       : "Wi-Fi bağdaştırıcısı bulunamadı",
                      12.5f, MUTED, 0);
    } else if (st->popover == ORBIT_POPOVER_AUDIO) {
        orbit_ui_text(ui, card, (nui_rect){16, 12, inner - 64, 26}, "Ses Düzeyi", 15, INK, NUI_TEXT_BOLD);
        char pct[16];
        snprintf(pct, sizeof(pct), st->muted ? "Sessiz" : "%%%u", st->volume);
        orbit_ui_text(ui, card, (nui_rect){p.width - 78, 12, 62, 26}, pct, 13.5f,
                      st->muted ? BAD_INK : INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD);
        orbit_ui_panel(ui, card, (nui_rect){16, 46, inner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);

        draw_button(ui, card, (nui_rect){16, 62, 34, 30}, "−", 0, st->volume > 0, 15);
        draw_button(ui, card, (nui_rect){p.width - 50, 62, 34, 30}, "+", 0, st->volume < 100, 15);
        nui_rect track = {58, 72, p.width - 116, 10};
        orbit_ui_panel(ui, card, track, SWITCH_OFF_BG, 0, 5);
        float vf = st->muted ? 0.f : (float)st->volume / 100.f;
        if (vf > 0.01f)
            orbit_ui_surface(ui, card, (nui_rect){track.x, track.y, track.width * vf, track.height},
                             NUI_CRIMSON_ACTIVE, 5);

        nui_rect mute_row = {16, 108, inner, 44};
        orbit_ui_panel(ui, card, mute_row, TILE_BG, LINE, 9);
        orbit_ui_text(ui, card, (nui_rect){30, 108, inner - 84, 44}, "Sessize Al", 13, INK, NUI_TEXT_BOLD);
        draw_switch(ui, card, mute_row.x + mute_row.width - 54, mute_row.y + 11, (int)st->muted, 0);

        orbit_ui_text(ui, card, (nui_rect){16, 166, inner, 24},
                      st->audio_available ? "Ses aygıtı hazır" : "Ses aygıtı yok · Simülasyon modu",
                      11.5f, MUTED, 0);
    } else if (st->popover == ORBIT_POPOVER_NOTIFY) {
        orbit_ui_text(ui, card, (nui_rect){16, 12, inner - 122, 26}, "Bildirim Merkezi", 15, INK, NUI_TEXT_BOLD);
        draw_button(ui, card, (nui_rect){p.width - 132, 11, 116, 28}, "Tümünü Temizle", 0, st->notify_count > 0, 11.5f);
        orbit_ui_panel(ui, card, (nui_rect){16, 46, inner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);

        nui_rect focus_row = {16, 56, inner, 44};
        orbit_ui_panel(ui, card, focus_row, TILE_BG, a->focus_mode ? RED : LINE, 9);
        orbit_ui_text(ui, card, (nui_rect){28, 56, inner - 82, 44}, "Odak Modu (Sessiz)", 13, INK, NUI_TEXT_BOLD);
        draw_switch(ui, card, focus_row.x + focus_row.width - 54, focus_row.y + 11, (int)a->focus_mode, 0);

        if (!st->notify_count) {
            orbit_ui_text(ui, card, (nui_rect){16, 176, inner, 28}, "Yeni bildirim yok", 13.5f, MUTED, NUI_TEXT_CENTER);
        } else {
            for (unsigned i = 0; i < st->notify_count && i < 3; ++i) {
                const orbit_notification *n = &st->notifications[i];
                float ny = 112 + i * 68;
                orbit_ui_panel(ui, card, (nui_rect){16, ny, inner, 60}, INSET_BG,
                               n->severity == 2 ? RED : LINE, 9);
                orbit_ui_text(ui, card, (nui_rect){28, ny + 8, inner - 76, 18}, n->title, 12.5f,
                              n->severity == 2 ? BAD_INK : n->severity == 1 ? GOOD_INK : INK, NUI_TEXT_BOLD);
                orbit_ui_text(ui, card, (nui_rect){p.width - 66, ny + 8, 42, 18}, n->time_text, 10.5f, MUTED, 0);
                orbit_ui_text(ui, card, (nui_rect){28, ny + 30, inner - 24, 22}, n->detail, 11.5f, MUTED, 0);
            }
        }
    } else if (st->popover == ORBIT_POPOVER_POWER) {
        orbit_ui_text(ui, card, (nui_rect){16, 12, inner, 26}, "Güç Menüsü", 15, INK, NUI_TEXT_BOLD);
        orbit_ui_panel(ui, card, (nui_rect){16, 44, inner, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
        const char *labels[3] = {"Oturumu Kilitle", "Yeniden Başlat", "Sistemi Kapat"};
        for (unsigned i = 0; i < 3; ++i) {
            int active = (i == 1 && st->power_confirm == ORBIT_POWER_CONFIRM_REBOOT) ||
                         (i == 2 && st->power_confirm == ORBIT_POWER_CONFIRM_POWEROFF);
            draw_button(ui, card, (nui_rect){16, 54 + i * 48, inner, 40}, labels[i], active, 1, 13);
        }
        if (st->power_confirm) {
            orbit_ui_text(ui, card, (nui_rect){16, 198, inner, 20},
                          st->power_confirm == ORBIT_POWER_CONFIRM_REBOOT
                              ? "Sistem yeniden başlatılsın mı?"
                              : "Sistem kapatılsın mı?",
                          12.5f, BAD_INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD);
            float bw = (inner - 10) * .5f;
            draw_button(ui, card, (nui_rect){16, 222, bw, 34}, "Onayla", 1, 1, 12.5f);
            draw_button(ui, card, (nui_rect){16 + bw + 10, 222, bw, 34}, "Vazgeç", 0, 1, 12.5f);
        }
    }
}

void orbit_settings_popover_effects(orbit_host *a, nui_rect screen)
{
    orbit_settings *st = &a->settings;
    float s = orbit_ui_scale(a);
    /* Parlaklık / Gece Işığı yumuşak ekran filtresi (varsayılan %100 + kapalıda 0 şekil!). */
    if (st->brightness < 100 || st->night_light) {
        nui_rect full = {0, 0, (float)a->width, (float)a->height};
        if (st->night_light)
            canvas_fill(&a->canvas, full, full, 0, 0xff963222u);
        if (st->brightness < 100) {
            uint32_t alpha = ((100u - st->brightness) * 190u) / 80u;
            if (alpha > 200u) alpha = 200u;
            canvas_fill(&a->canvas, full, full, 0, alpha);
        }
    }
    if (st->locked) {
        nui_rect box = {screen.width * .5f - 190, screen.height * .5f - 96, 380, 192};
        canvas_icon_path(&a->canvas, screen, NUI_PATH_ICON_LOCK, box.x + 174, box.y - 12, 32, RED);
        (void)s;
    }
}

int orbit_settings_popover_click(orbit_host *a, float x, float y, uint32_t action)
{
    orbit_settings *st = &a->settings;
    if (st->locked) {
        if (action == NPI_UP) {
            float w = ui_w(a), h = ui_h(a);
            nui_rect unlock = {w * .5f - 95, h * .5f + 22, 190, 42};
            if (contains(unlock, x, y)) {
                st->locked = 0;
                a->model.changed = 1;
            }
        }
        return 1;
    }
    if (!st->popover)
        return 0;
    if (action != NPI_UP)
        return 1;
    nui_rect p = popover_rect(a);
    if (!contains(p, x, y)) {
        /* Üst çubuk ikonlarına tıklandıysa home.c değiştirsin; yoksa kapat. */
        if (y >= 44)
            orbit_settings_popover_close(a);
        return y >= 44 ? 1 : 0;
    }
    float rx = x - p.x, ry = y - p.y, inner = p.width - 32;
    if (st->popover == ORBIT_POPOVER_AUDIO) {
        if (contains((nui_rect){16, 62, 34, 30}, rx, ry)) {
            st->volume = st->volume > 10 ? st->volume - 10 : 0;
            st->muted = 0;
            a->model.changed = 1;
            return 1;
        }
        if (contains((nui_rect){p.width - 50, 62, 34, 30}, rx, ry)) {
            st->volume = st->volume < 90 ? st->volume + 10 : 100;
            st->muted = 0;
            a->model.changed = 1;
            return 1;
        }
        nui_rect track_hit = {58, 62, p.width - 116, 30};
        if (contains(track_hit, rx, ry)) {
            float t = (rx - 58.f) / (p.width - 116.f);
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            st->volume = (unsigned)roundf(t * 100.f);
            st->muted = 0;
            a->model.changed = 1;
            return 1;
        }
        if (contains((nui_rect){16, 108, inner, 44}, rx, ry)) {
            st->muted ^= 1u;
            a->model.changed = 1;
            return 1;
        }
    } else if (st->popover == ORBIT_POPOVER_NOTIFY) {
        if (contains((nui_rect){p.width - 132, 11, 116, 28}, rx, ry)) {
            st->notify_count = 0;
            a->model.changed = 1;
            return 1;
        }
        if (contains((nui_rect){16, 56, inner, 44}, rx, ry)) {
            a->focus_mode ^= 1u;
            a->burst.duration = 0;
            a->model.changed = 1;
            return 1;
        }
    } else if (st->popover == ORBIT_POPOVER_POWER) {
        if (contains((nui_rect){16, 54, inner, 40}, rx, ry)) {
            st->locked = 1;
            st->popover = ORBIT_POPOVER_NONE;
            st->power_confirm = ORBIT_POWER_CONFIRM_NONE;
            a->model.changed = 1;
            return 1;
        }
        if (contains((nui_rect){16, 102, inner, 40}, rx, ry)) {
            st->power_confirm = ORBIT_POWER_CONFIRM_REBOOT;
            a->model.changed = 1;
            return 1;
        }
        if (contains((nui_rect){16, 150, inner, 40}, rx, ry)) {
            st->power_confirm = ORBIT_POWER_CONFIRM_POWEROFF;
            a->model.changed = 1;
            return 1;
        }
        if (st->power_confirm) {
            float bw = (inner - 10) * .5f;
            if (contains((nui_rect){16, 222, bw, 34}, rx, ry)) {
                uint32_t act = st->power_confirm == ORBIT_POWER_CONFIRM_REBOOT
                                   ? ORBIT_ADMIN_REBOOT : ORBIT_ADMIN_POWEROFF;
                orbit_admin_reply rep = {0};
                (void)orbit_admin_call((orbit_admin_request){
                    .version = 1, .op = ORBIT_ADMIN_REQUEST, .action = act
                }, &rep);
                orbit_settings_notify_push(a, "Güç İsteği",
                                           act == ORBIT_ADMIN_REBOOT
                                               ? "Yeniden başlatma kök onayı bekliyor."
                                               : "Kapatma kök onayı bekliyor.",
                                           0);
                st->power_confirm = ORBIT_POWER_CONFIRM_NONE;
                st->popover = ORBIT_POPOVER_NONE;
                a->model.changed = 1;
                return 1;
            }
            if (contains((nui_rect){16 + bw + 10, 222, bw, 34}, rx, ry)) {
                st->power_confirm = ORBIT_POWER_CONFIRM_NONE;
                a->model.changed = 1;
                return 1;
            }
        }
    }
    return 1;
}
