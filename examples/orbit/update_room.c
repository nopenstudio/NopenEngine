#define _POSIX_C_SOURCE 200809L
#include "orbit.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

#define INK NUI_CRIMSON_INK
#define MUTED NUI_CRIMSON_SILVER
#define RED NUI_CRIMSON_RED
#define LINE NUI_CRIMSON_LINE
#define GREEN_INK 0x80dd9dffu
#define ERROR_INK 0xffa2aaffu
#define NEUTRAL_INK 0xc4cbdaffu
#define DISABLED_BG 0x161820e6u
#define DISABLED_INK 0x676f82ffu
#define INSET_BG 0x101218f2u
#define BUTTON_BG 0x181b24f2u

typedef struct {
    nui_rect left_card;
    nui_rect right_card;
    nui_rect active_badge;
    nui_rect passive_badge;
    nui_rect toggle_stable;
    nui_rect toggle_dev;
    nui_rect candidate_box;
    nui_rect sha_badge;
    nui_rect ed_badge;
    nui_rect progress_box;
    nui_rect progress_bar;
    nui_rect progress_pct;
    nui_rect btn_check;
    nui_rect btn_install;
    nui_rect btn_rollback;
    float header_h;
    float pad;
    float info_y;
    float info_step;
    int compact;
} update_layout;

static int hit_rect(nui_rect box, float x, float y)
{
    return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

static nui_handle ur_panel(nui_context *ui, nui_handle parent, nui_rect box,
                           uint32_t fill, uint32_t edge, float radius)
{
    nui_handle node = orbit_item(ui, parent, NUI_PANEL, box, NULL, NUI_BODY, NUI_TONE_AUTO);
    nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH | NUI_STYLE_RADIUS,
        .background = fill, .border = edge, .border_width = edge ? 1 : 0, .radius = radius
    });
    return node;
}

static nui_handle ur_surface(nui_context *ui, nui_handle parent, nui_rect box,
                             enum nui_crimson_surface type, float radius)
{
    nui_handle node = orbit_item(ui, parent, NUI_PANEL, box, NULL, NUI_BODY, NUI_TONE_AUTO);
    nui_crimson_style(ui, node, type, radius);
    return node;
}

static void ur_text(nui_context *ui, nui_handle parent, nui_rect box, const char *label,
                    float font, uint32_t color, uint32_t flags)
{
    nui_handle node = orbit_item(ui, parent, NUI_TEXT, box, label, NUI_BODY, NUI_TONE_AUTO);
    nui_set_style(ui, node, &(nui_style){
        .mask = NUI_STYLE_FOREGROUND | NUI_STYLE_FONT_SIZE,
        .foreground = color, .font_size = font
    });
    nui_set_appearance(ui, node, &(nui_appearance){
        .version = NUI_MODERN_VERSION, .flags = flags | NUI_ELLIPSIS
    });
}

static void ur_divider(nui_context *ui, nui_handle parent, float x, float y, float w)
{
    ur_panel(ui, parent, (nui_rect){x, y, w, 1}, NUI_CRIMSON_DIVIDER, 0, 0);
}

static update_layout compute_layout(nui_rect dash)
{
    update_layout l = {0};
    l.compact = dash.height < 520 || dash.width < 1040;
    float gap = l.compact ? 14 : 18;
    float left_w = roundf((dash.width - gap) * 0.58f);
    l.left_card = (nui_rect){dash.x, dash.y, left_w, dash.height};
    l.right_card = (nui_rect){dash.x + left_w + gap, dash.y, dash.width - left_w - gap, dash.height};
    l.pad = l.compact ? 18 : 22;
    l.header_h = l.compact ? 52 : 60;

    float inner_w = l.left_card.width - 2 * l.pad;
    float badge_y = l.header_h + (l.compact ? 12 : 14);
    float badge_h = l.compact ? 30 : 34;
    float badge_gap = 10;
    float badge_w = (inner_w - badge_gap) * 0.5f;
    l.active_badge = (nui_rect){l.pad, badge_y, badge_w, badge_h};
    l.passive_badge = (nui_rect){l.pad + badge_w + badge_gap, badge_y, badge_w, badge_h};

    l.info_y = badge_y + badge_h + (l.compact ? 10 : 14);
    l.info_step = l.compact ? 32 : 38;

    float toggle_w = l.compact ? 186 : 212;
    float toggle_h = l.compact ? 26 : 30;
    float toggle_x = l.pad + inner_w - toggle_w;
    float toggle_y = l.info_y + 2 * l.info_step + (l.info_step - toggle_h) * 0.5f;
    float seg_w = (toggle_w - 6) * 0.5f;
    l.toggle_stable = (nui_rect){toggle_x + 3, toggle_y + 2, seg_w, toggle_h - 4};
    l.toggle_dev = (nui_rect){toggle_x + 3 + seg_w, toggle_y + 2, seg_w, toggle_h - 4};

    float btn_h = l.compact ? 38 : 42;
    float btn_y = l.left_card.height - (l.compact ? 16 : 20) - btn_h;
    float btn_gap = 10;
    float w_check = roundf((inner_w - 2 * btn_gap) * 0.34f);
    float w_install = roundf((inner_w - 2 * btn_gap) * 0.36f);
    float w_rollback = inner_w - 2 * btn_gap - w_check - w_install;
    l.btn_check = (nui_rect){l.pad, btn_y, w_check, btn_h};
    l.btn_install = (nui_rect){l.pad + w_check + btn_gap, btn_y, w_install, btn_h};
    l.btn_rollback = (nui_rect){l.pad + w_check + w_install + 2 * btn_gap, btn_y, w_rollback, btn_h};

    float prog_h = l.compact ? 34 : 40;
    float prog_y = btn_y - (l.compact ? 10 : 14) - prog_h;
    l.progress_box = (nui_rect){l.pad, prog_y, inner_w, prog_h};
    l.progress_pct = (nui_rect){l.pad + inner_w - 58, prog_y, 58, 18};
    l.progress_bar = (nui_rect){l.pad, prog_y + prog_h - 10, inner_w, 10};

    float cand_y = l.info_y + 3 * l.info_step + (l.compact ? 10 : 14);
    float cand_h = fmaxf(118, prog_y - (l.compact ? 10 : 14) - cand_y);
    if (cand_h > 154)
        cand_h = 154;
    l.candidate_box = (nui_rect){l.pad, cand_y, inner_w, cand_h};

    float v_pad = l.compact ? 12 : 14;
    float v_h = l.compact ? 28 : 30;
    float v_gap = 10;
    float v_w = (inner_w - 2 * v_pad - v_gap) * 0.5f;
    float v_y = cand_h - v_pad - v_h;
    l.sha_badge = (nui_rect){v_pad, v_y, v_w, v_h};
    l.ed_badge = (nui_rect){v_pad + v_w + v_gap, v_y, v_w, v_h};
    return l;
}

static void format_size(uint64_t bytes, char out[32])
{
    if (!bytes) {
        strcpy(out, "—");
        return;
    }
    if (bytes >= UINT64_C(1048576))
        snprintf(out, 32, "%.1f MiB", (double)bytes / 1048576.0);
    else
        snprintf(out, 32, "%.0f KiB", (double)bytes / 1024.0);
}

static int install_enabled(const magma_ota_snapshot *s)
{
    return s->candidate_ready && s->sha256_verified && s->ed25519_verified &&
           s->state != MAGMA_OTA_STATE_CHECKING &&
           s->state != MAGMA_OTA_STATE_DOWNLOADING &&
           s->state != MAGMA_OTA_STATE_VERIFYING &&
           s->state != MAGMA_OTA_STATE_WRITING;
}

int orbit_update_room_busy(const orbit_host *a)
{
    uint32_t st = a->ota.state;
    return st == MAGMA_OTA_STATE_CHECKING ||
           st == MAGMA_OTA_STATE_DOWNLOADING ||
           st == MAGMA_OTA_STATE_VERIFYING ||
           st == MAGMA_OTA_STATE_WRITING;
}

static int progress_visible(const magma_ota_snapshot *s)
{
    return s->state == MAGMA_OTA_STATE_DOWNLOADING ||
           s->state == MAGMA_OTA_STATE_VERIFYING ||
           s->state == MAGMA_OTA_STATE_WRITING;
}

void orbit_update_room_init(orbit_host *a)
{
    memset(&a->ota, 0, sizeof(a->ota));
    a->ota.version = MAGMA_OTA_IPC_VERSION;
    a->ota.active_slot = 'A';
    a->ota.passive_slot = 'B';
    a->ota.active_healthy = 1;
    a->ota.passive_status = MAGMA_OTA_PASSIVE_READY;
    a->ota.channel = MAGMA_OTA_CHANNEL_STABLE;
    a->ota.state = MAGMA_OTA_STATE_IDLE;
    snprintf(a->ota.current_version, sizeof(a->ota.current_version), "1.0.0");
    struct utsname info;
    if (uname(&info) == 0)
        snprintf(a->ota.kernel_release, sizeof(a->ota.kernel_release), "%.63s", info.release);
    else
        snprintf(a->ota.kernel_release, sizeof(a->ota.kernel_release), "—");
    snprintf(a->ota.logs[0], MAGMA_OTA_LOG_LINE, "Yuva A (1.0.0) aktif ve sağlıklı");
    a->ota.log_count = 1;
    a->ota_watch_fd = -1;
    a->ota_connected = 0;
}

void orbit_update_room_open(orbit_host *a)
{
    if (a->ota_watch_fd >= 0) {
        magma_ota_snapshot snap = {0};
        if (magma_ota_call(magma_ota_make_request(MAGMA_OTA_OP_STATUS), &snap) == 0) {
            a->ota = snap;
            a->ota_connected = 1;
        }
        return;
    }
    magma_ota_snapshot snap = {0};
    int fd = magma_ota_watch_open(&snap);
    if (fd >= 0) {
        a->ota_watch_fd = fd;
        a->ota = snap;
        a->ota_connected = 1;
        return;
    }
    if (magma_ota_call(magma_ota_make_request(MAGMA_OTA_OP_STATUS), &snap) == 0) {
        a->ota = snap;
        a->ota_connected = 1;
    }
}

void orbit_update_room_close(orbit_host *a)
{
    if (a->ota_watch_fd >= 0) {
        close(a->ota_watch_fd);
        a->ota_watch_fd = -1;
    }
    a->ota_connected = 0;
}

int orbit_update_room_event(orbit_host *a)
{
    if (a->ota_watch_fd < 0)
        return 0;
    int updated = 0;
    for (;;) {
        magma_ota_snapshot next = {0};
        int rc = magma_ota_watch_read(a->ota_watch_fd, &next);
        if (rc == 1) {
            if (memcmp(&a->ota, &next, sizeof(next)) != 0) {
                a->ota = next;
                updated = 1;
            }
            continue;
        }
        if (rc < 0) {
            close(a->ota_watch_fd);
            a->ota_watch_fd = -1;
            a->ota_connected = 0;
        }
        break;
    }
    if (updated)
        a->model.changed = 1;
    return updated;
}

void orbit_update_room(orbit_host *a, nui_context *ui, nui_handle root, nui_rect dash)
{
    const magma_ota_snapshot *s = &a->ota;
    const update_layout l = compute_layout(dash);
    const float f_body = l.compact ? 13 : 14;
    const float f_small = l.compact ? 11 : 12;

    /* 1. Left Main Card: Sistem Güncellemesi · A/B Çift Yuva */
    nui_handle left = ur_surface(ui, root, l.left_card, NUI_CRIMSON_PANEL, 15);
    float inner_w = l.left_card.width - 2 * l.pad;
    ur_text(ui, left, (nui_rect){l.pad + 34, 6, inner_w - 34, l.header_h - 10},
            "Sistem Güncellemesi · A/B Çift Yuva", l.compact ? 17 : 19, INK,
            NUI_TEXT_BOLD | NUI_TEXT_FIT);
    ur_divider(ui, left, l.pad, l.header_h, inner_w);

    /* Top slot status badges */
    char active_label[64], passive_label[64];
    char active_ch = (s->active_slot == 'B') ? 'B' : 'A';
    char passive_ch = (s->passive_slot == 'A') ? 'A' : 'B';
    snprintf(active_label, sizeof(active_label), "Yuva %c · %s", active_ch,
             s->active_healthy ? "Aktif ve Sağlıklı" : "Deneme Açılışı");
    const char *passive_text =
        s->passive_status == MAGMA_OTA_PASSIVE_STAGED ? "Denemeye Hazır" :
        s->passive_status == MAGMA_OTA_PASSIVE_PROTECTED ? "Geri Dönüş Korumalı" : "Hazır";
    snprintf(passive_label, sizeof(passive_label), "Yuva %c · %s", passive_ch, passive_text);

    ur_surface(ui, left, l.active_badge,
               s->active_healthy ? NUI_CRIMSON_DONE : NUI_CRIMSON_IN_PROGRESS, 9);
    ur_text(ui, left, (nui_rect){l.active_badge.x + 30, l.active_badge.y,
                                 l.active_badge.width - 38, l.active_badge.height},
            active_label, f_small, s->active_healthy ? GREEN_INK : ERROR_INK,
            NUI_TEXT_BOLD | NUI_TEXT_FIT);

    ur_surface(ui, left, l.passive_badge,
               s->passive_status == MAGMA_OTA_PASSIVE_STAGED ? NUI_CRIMSON_DONE : NUI_CRIMSON_WAITING, 9);
    ur_text(ui, left, (nui_rect){l.passive_badge.x + 30, l.passive_badge.y,
                                 l.passive_badge.width - 38, l.passive_badge.height},
            passive_label, f_small,
            s->passive_status == MAGMA_OTA_PASSIVE_STAGED ? GREEN_INK : NEUTRAL_INK,
            NUI_TEXT_BOLD | NUI_TEXT_FIT);

    /* System information rows */
    ur_text(ui, left, (nui_rect){l.pad, l.info_y, 160, l.info_step},
            "Mevcut Sürüm", f_body, MUTED, NUI_TEXT_BOLD);
    ur_text(ui, left, (nui_rect){l.pad + 160, l.info_y, inner_w - 160, l.info_step},
            s->current_version[0] ? s->current_version : "1.0.0", f_body, INK,
            NUI_TEXT_BOLD | NUI_TEXT_END);
    ur_divider(ui, left, l.pad, l.info_y + l.info_step - 1, inner_w);

    float y_kernel = l.info_y + l.info_step;
    ur_text(ui, left, (nui_rect){l.pad, y_kernel, 140, l.info_step},
            "Çekirdek", f_body, MUTED, NUI_TEXT_BOLD);
    ur_text(ui, left, (nui_rect){l.pad + 140, y_kernel, inner_w - 140, l.info_step},
            s->kernel_release[0] ? s->kernel_release : "—", f_body, INK, NUI_TEXT_END);
    ur_divider(ui, left, l.pad, y_kernel + l.info_step - 1, inner_w);

    float y_chan = l.info_y + 2 * l.info_step;
    ur_text(ui, left, (nui_rect){l.pad, y_chan, 140, l.info_step},
            "Kanal", f_body, MUTED, NUI_TEXT_BOLD);
    nui_rect toggle_shell = {
        l.toggle_stable.x - 3, l.toggle_stable.y - 2,
        l.toggle_stable.width + l.toggle_dev.width + 6, l.toggle_stable.height + 4
    };
    ur_panel(ui, left, toggle_shell, INSET_BG, LINE, 8);
    if (s->channel == MAGMA_OTA_CHANNEL_STABLE)
        ur_surface(ui, left, l.toggle_stable, NUI_CRIMSON_ACTIVE, 6);
    else
        ur_surface(ui, left, l.toggle_dev, NUI_CRIMSON_ACTIVE, 6);
    ur_text(ui, left, l.toggle_stable, "Kararlı", f_small,
            s->channel == MAGMA_OTA_CHANNEL_STABLE ? INK : MUTED,
            NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);
    ur_text(ui, left, l.toggle_dev, "Geliştirme", f_small,
            s->channel == MAGMA_OTA_CHANNEL_DEV ? INK : MUTED,
            NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);

    /* Candidate version box */
    nui_handle cand = ur_panel(ui, left, l.candidate_box, INSET_BG, LINE, 11);
    float c_pad = l.compact ? 12 : 14;
    float c_inner = l.candidate_box.width - 2 * c_pad;
    char cand_title[72], cand_size[32];
    if (s->candidate_version[0])
        snprintf(cand_title, sizeof(cand_title), "Aday Sürüm · NopenOS %s", s->candidate_version);
    else if (s->state == MAGMA_OTA_STATE_UP_TO_DATE)
        snprintf(cand_title, sizeof(cand_title), "Sistem Güncel · NopenOS %s",
                 s->current_version[0] ? s->current_version : "1.0.0");
    else
        snprintf(cand_title, sizeof(cand_title), "Aday Sürüm");
    format_size(s->candidate_size, cand_size);
    ur_text(ui, cand, (nui_rect){c_pad, c_pad - 2, c_inner - 96, 26},
            cand_title, l.compact ? 14 : 15, INK, NUI_TEXT_BOLD | NUI_TEXT_FIT);
    ur_text(ui, cand, (nui_rect){c_pad + c_inner - 94, c_pad - 2, 94, 26},
            cand_size, f_small, MUTED, NUI_TEXT_END | NUI_TEXT_BOLD);

    float msg_y = c_pad + 28;
    float msg_h = fmaxf(24, l.sha_badge.y - msg_y - 8);
    if (s->state == MAGMA_OTA_STATE_ERROR && s->error_message[0]) {
        ur_surface(ui, cand, (nui_rect){c_pad, msg_y, c_inner, fminf(34, msg_h)},
                   NUI_CRIMSON_IN_PROGRESS, 7);
        ur_text(ui, cand, (nui_rect){c_pad + 28, msg_y, c_inner - 36, fminf(34, msg_h)},
                s->error_message, f_small, ERROR_INK, NUI_TEXT_FIT);
    } else {
        const char *status_text =
            s->state == MAGMA_OTA_STATE_STAGED
                ? "Pasif yuvaya yazıldı · Yeniden başlatıldığında deneme açılışı başlar" :
            s->state == MAGMA_OTA_STATE_ROLLED_BACK
                ? "Önceki sağlıklı yuva seçildi · Yeniden başlatmaya hazır" :
            s->state == MAGMA_OTA_STATE_READY
                ? "Doğrulamalar tamamlandı · Kur ve Yeniden Başlat etkin" :
            s->state == MAGMA_OTA_STATE_CHECKING
                ? "İmzalı güncelleme bildirimi denetleniyor…" :
            s->state == MAGMA_OTA_STATE_DOWNLOADING
                ? "Aday paket önbelleğe indiriliyor…" :
            s->state == MAGMA_OTA_STATE_VERIFYING
                ? "SHA-256 ve Ed25519 bütünlük denetimi sürüyor…" :
            s->state == MAGMA_OTA_STATE_WRITING
                ? "Doğrulanmış imaj pasif yuvaya yazılıyor…" :
            s->state == MAGMA_OTA_STATE_UP_TO_DATE
                ? "Seçili kanalda daha yeni bir sürüm bulunmuyor" :
                "Yeni sürüm denetlemek için Güncellemeleri Denetle düğmesini kullanın";
        uint32_t status_color =
            (s->state == MAGMA_OTA_STATE_STAGED || s->state == MAGMA_OTA_STATE_ROLLED_BACK)
                ? GREEN_INK : MUTED;
        ur_text(ui, cand, (nui_rect){c_pad, msg_y, c_inner, fminf(28, msg_h)},
                status_text, f_small, status_color, NUI_TEXT_FIT);
    }

    /* Verification badges — NEVER green until cryptographically verified */
    int sha_err = s->state == MAGMA_OTA_STATE_ERROR && s->ed25519_verified && !s->sha256_verified;
    int ed_err = s->state == MAGMA_OTA_STATE_ERROR && !s->ed25519_verified &&
                 strstr(s->error_message, "Ed25519") != NULL;

    ur_surface(ui, cand, l.sha_badge,
               s->sha256_verified ? NUI_CRIMSON_DONE :
               sha_err ? NUI_CRIMSON_IN_PROGRESS : NUI_CRIMSON_WAITING, 8);
    ur_text(ui, cand, (nui_rect){l.sha_badge.x + 26, l.sha_badge.y,
                                 l.sha_badge.width - 32, l.sha_badge.height},
            s->sha256_verified ? "SHA-256 Doğrulandı" :
            sha_err ? "SHA-256 Başarısız" : "SHA-256 Bekleniyor",
            f_small, s->sha256_verified ? GREEN_INK : sha_err ? ERROR_INK : NEUTRAL_INK,
            NUI_TEXT_BOLD | NUI_TEXT_FIT);

    ur_surface(ui, cand, l.ed_badge,
               s->ed25519_verified ? NUI_CRIMSON_DONE :
               ed_err ? NUI_CRIMSON_IN_PROGRESS : NUI_CRIMSON_WAITING, 8);
    ur_text(ui, cand, (nui_rect){l.ed_badge.x + 26, l.ed_badge.y,
                                 l.ed_badge.width - 32, l.ed_badge.height},
            s->ed25519_verified ? "Ed25519 İmza Geçerli" :
            ed_err ? "Ed25519 İmza Geçersiz" : "Ed25519 İmza Bekleniyor",
            f_small, s->ed25519_verified ? GREEN_INK : ed_err ? ERROR_INK : NEUTRAL_INK,
            NUI_TEXT_BOLD | NUI_TEXT_FIT);

    /* Bottom action buttons */
    int busy = orbit_update_room_busy(a);
    int can_inst = install_enabled(s);
    int can_rb = s->can_rollback && !busy;

    ur_panel(ui, left, l.btn_check, busy ? DISABLED_BG : BUTTON_BG, LINE, 9);
    ur_text(ui, left, l.btn_check, "Güncellemeleri Denetle", f_small,
            busy ? DISABLED_INK : INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);

    if (can_inst)
        ur_surface(ui, left, l.btn_install, NUI_CRIMSON_ACTIVE, 9);
    else
        ur_panel(ui, left, l.btn_install, DISABLED_BG, LINE, 9);
    ur_text(ui, left, l.btn_install, "Kur ve Yeniden Başlat", f_small,
            can_inst ? INK : DISABLED_INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);

    ur_panel(ui, left, l.btn_rollback, can_rb ? NUI_CRIMSON_CARD : DISABLED_BG,
             can_rb ? 0x3b4152ffu : LINE, 9);
    ur_text(ui, left, l.btn_rollback, "Önceki Sürüme Dön", f_small,
            can_rb ? INK : DISABLED_INK, NUI_TEXT_CENTER | NUI_TEXT_BOLD | NUI_TEXT_FIT);

    /* 2. Right Card: Değişiklik Notları ve İşlem Günlüğü */
    nui_handle right = ur_surface(ui, root, l.right_card, NUI_CRIMSON_PANEL, 15);
    float r_inner = l.right_card.width - 2 * l.pad;
    ur_text(ui, right, (nui_rect){l.pad + 34, 6, r_inner - 34, l.header_h - 10},
            "Değişiklik Notları ve İşlem Günlüğü", l.compact ? 16 : 18, INK,
            NUI_TEXT_BOLD | NUI_TEXT_FIT);
    ur_divider(ui, right, l.pad, l.header_h, r_inner);

    float notes_top = l.header_h + 12;
    float body_h = l.right_card.height - notes_top - 16;
    float split_y = notes_top + roundf(body_h * 0.52f);

    ur_text(ui, right, (nui_rect){l.pad, notes_top, r_inner - 110, 22},
            "Değişiklik Notları", f_small, MUTED, NUI_TEXT_BOLD);
    if (s->candidate_published[0]) {
        char date_only[12];
        snprintf(date_only, sizeof(date_only), "%.10s", s->candidate_published);
        ur_text(ui, right, (nui_rect){l.pad + r_inner - 106, notes_top, 106, 22},
                date_only, f_small, MUTED, NUI_TEXT_END);
    }

    float line_y = notes_top + 26;
    float line_step = l.compact ? 22 : 25;
    if (!s->candidate_notes[0]) {
        ur_text(ui, right, (nui_rect){l.pad, line_y, r_inner, 44},
                "İmzalı manifest doğrulandığında sürüm değişiklikleri burada listelenir.",
                f_small, MUTED, 0);
    } else {
        const char *cursor = s->candidate_notes;
        while (*cursor && line_y + line_step <= split_y - 6) {
            const char *nl = strchr(cursor, '\n');
            size_t len = nl ? (size_t)(nl - cursor) : strlen(cursor);
            while (len > 0 && (cursor[len - 1] == '\r' || cursor[len - 1] == ' '))
                --len;
            if (len > 0) {
                char row[140];
                if (len >= sizeof(row))
                    len = sizeof(row) - 1;
                memcpy(row, cursor, len);
                row[len] = 0;
                ur_panel(ui, right, (nui_rect){l.pad + 2, line_y + line_step * 0.5f - 2.5f, 5, 5},
                         RED, 0, 2.5f);
                ur_text(ui, right, (nui_rect){l.pad + 14, line_y, r_inner - 14, line_step},
                        row, f_small, INK, 0);
                line_y += line_step;
            }
            if (!nl)
                break;
            cursor = nl + 1;
        }
    }

    ur_divider(ui, right, l.pad, split_y, r_inner);
    float log_top = split_y + 10;
    ur_text(ui, right, (nui_rect){l.pad, log_top, r_inner, 22},
            "İşlem Günlüğü", f_small, MUTED, NUI_TEXT_BOLD);
    float log_y = log_top + 26;
    float log_step = l.compact ? 21 : 23;
    unsigned visible_logs = (unsigned)fmaxf(1, floorf((l.right_card.height - 14 - log_y) / log_step));
    unsigned start_log = s->log_count > visible_logs ? s->log_count - visible_logs : 0;
    for (unsigned i = start_log; i < s->log_count && log_y + log_step <= l.right_card.height - 10; ++i) {
        const char *entry = s->logs[i];
        int is_err = strncmp(entry, "Hata:", 5) == 0;
        int is_ok = strstr(entry, "doğrulandı") != NULL || strstr(entry, "hazır") != NULL ||
                    strstr(entry, "ayarlandı") != NULL;
        uint32_t dot = is_err ? RED : is_ok ? GREEN_INK : MUTED;
        uint32_t ink = is_err ? ERROR_INK : is_ok ? INK : NEUTRAL_INK;
        ur_panel(ui, right, (nui_rect){l.pad + 2, log_y + log_step * 0.5f - 2.5f, 5, 5},
                 dot, 0, 2.5f);
        ur_text(ui, right, (nui_rect){l.pad + 14, log_y, r_inner - 14, log_step},
                entry, f_small, ink, 0);
        log_y += log_step;
    }

    /* 3. Progress bar + percentage emitted consecutively as final elements of left card.
     * During active ticks only the fill rect and percentage text change, ensuring
     * Vulkan batch_damage isolates damage_rect to this area with LOAD_OP_LOAD + pixel_diff=0. */
    if (progress_visible(s)) {
        const char *phase = s->state == MAGMA_OTA_STATE_WRITING
            ? "Pasif yuvaya yazılıyor…" :
            s->state == MAGMA_OTA_STATE_VERIFYING
            ? "SHA-256 doğrulanıyor…" : "Aday paket indiriliyor…";
        ur_text(ui, left, (nui_rect){l.progress_box.x, l.progress_box.y,
                                     l.progress_box.width - 66, 18},
                phase, f_small, INK, NUI_TEXT_BOLD | NUI_TEXT_FIT);
        ur_panel(ui, left, l.progress_bar, LINE, 0, l.progress_bar.height * 0.5f);
        char pct[16];
        snprintf(pct, sizeof(pct), "%%%u", s->progress_percent);
        ur_text(ui, left, l.progress_pct, pct, f_small, INK, NUI_TEXT_END | NUI_TEXT_BOLD);
        float frac = (float)s->progress_percent * 0.01f;
        if (frac > 0)
            ur_surface(ui, left, (nui_rect){l.progress_bar.x, l.progress_bar.y,
                                            fmaxf(l.progress_bar.height, l.progress_bar.width * fminf(1.f, frac)),
                                            l.progress_bar.height},
                       NUI_CRIMSON_ACTIVE, l.progress_bar.height * 0.5f);
    }
}

void orbit_update_room_effects(orbit_host *a, nui_rect dash)
{
    preview_canvas *c = &a->canvas;
    const magma_ota_snapshot *s = &a->ota;
    const update_layout l = compute_layout(dash);
    const nui_rect screen = {0, 0, a->width / orbit_ui_scale(a), a->height / orbit_ui_scale(a)};

    canvas_icon(c, screen, NUI_ICON_SYNC,
                l.left_card.x + l.pad + 4, l.left_card.y + (l.header_h - 20) * 0.5f, 20, RED);
    canvas_icon(c, screen, NUI_ICON_DOCUMENT,
                l.right_card.x + l.pad + 4, l.right_card.y + (l.header_h - 20) * 0.5f, 20, RED);

    canvas_icon(c, screen, s->active_healthy ? NUI_ICON_CHECK : NUI_ICON_SHIELD,
                l.left_card.x + l.active_badge.x + 10,
                l.left_card.y + l.active_badge.y + (l.active_badge.height - 14) * 0.5f,
                14, s->active_healthy ? GREEN_INK : ERROR_INK);
    canvas_icon(c, screen, NUI_ICON_SHIELD,
                l.left_card.x + l.passive_badge.x + 10,
                l.left_card.y + l.passive_badge.y + (l.passive_badge.height - 14) * 0.5f,
                14, s->passive_status == MAGMA_OTA_PASSIVE_STAGED ? GREEN_INK : NEUTRAL_INK);

    float cx = l.left_card.x + l.candidate_box.x;
    float cy = l.left_card.y + l.candidate_box.y;
    if (s->state == MAGMA_OTA_STATE_ERROR && s->error_message[0]) {
        float c_pad = l.compact ? 12 : 14;
        float msg_y = c_pad + 28;
        float msg_h = fminf(34, fmaxf(24, l.sha_badge.y - msg_y - 8));
        canvas_icon_path(c, screen, NUI_PATH_ICON_WARNING,
                         cx + c_pad + 8, cy + msg_y + (msg_h - 14) * 0.5f, 14, ERROR_INK);
    }

    int sha_err = s->state == MAGMA_OTA_STATE_ERROR && s->ed25519_verified && !s->sha256_verified;
    int ed_err = s->state == MAGMA_OTA_STATE_ERROR && !s->ed25519_verified &&
                 strstr(s->error_message, "Ed25519") != NULL;
    canvas_icon(c, screen, s->sha256_verified ? NUI_ICON_CHECK : NUI_ICON_SHIELD,
                cx + l.sha_badge.x + 8, cy + l.sha_badge.y + (l.sha_badge.height - 14) * 0.5f,
                14, s->sha256_verified ? GREEN_INK : sha_err ? ERROR_INK : NEUTRAL_INK);
    canvas_icon(c, screen, s->ed25519_verified ? NUI_ICON_CHECK : NUI_ICON_LOCK,
                cx + l.ed_badge.x + 8, cy + l.ed_badge.y + (l.ed_badge.height - 14) * 0.5f,
                14, s->ed25519_verified ? GREEN_INK : ed_err ? ERROR_INK : NEUTRAL_INK);
}

static void dispatch_ota(orbit_host *a, magma_ota_request req)
{
    magma_ota_snapshot reply = {0};
    int rc = magma_ota_call(req, &reply);
    if (rc == 0) {
        a->ota = reply;
        a->ota_connected = 1;
        a->model.changed = 1;
        return;
    }
    if (reply.version == MAGMA_OTA_IPC_VERSION && reply.error_message[0]) {
        a->ota = reply;
        a->model.changed = 1;
        return;
    }
    if (req.op == MAGMA_OTA_OP_SET_CHANNEL) {
        a->ota.channel = req.channel;
        a->ota.candidate_ready = 0;
        a->ota.sha256_verified = 0;
        a->ota.ed25519_verified = 0;
        a->model.changed = 1;
        return;
    }
    a->ota.state = MAGMA_OTA_STATE_ERROR;
    snprintf(a->ota.error_message, sizeof(a->ota.error_message),
             rc == -EACCES ? "Yetkisiz erişim · os:guncelleme izni gerekli"
                           : "Magma güncelleme servisine ulaşılamadı");
    a->model.changed = 1;
}

int orbit_update_room_click(orbit_host *a, nui_rect dash, float x, float y, uint32_t action)
{
    if (action != NPI_UP)
        return 1;
    const update_layout l = compute_layout(dash);
    float lx = x - l.left_card.x;
    float ly = y - l.left_card.y;
    if (lx < 0 || ly < 0 || lx >= l.left_card.width || ly >= l.left_card.height)
        return 1;

    int busy = orbit_update_room_busy(a);
    if (!busy && hit_rect(l.toggle_stable, lx, ly)) {
        if (a->ota.channel != MAGMA_OTA_CHANNEL_STABLE) {
            magma_ota_request req = magma_ota_make_request(MAGMA_OTA_OP_SET_CHANNEL);
            req.channel = MAGMA_OTA_CHANNEL_STABLE;
            dispatch_ota(a, req);
        }
        return 1;
    }
    if (!busy && hit_rect(l.toggle_dev, lx, ly)) {
        if (a->ota.channel != MAGMA_OTA_CHANNEL_DEV) {
            magma_ota_request req = magma_ota_make_request(MAGMA_OTA_OP_SET_CHANNEL);
            req.channel = MAGMA_OTA_CHANNEL_DEV;
            dispatch_ota(a, req);
        }
        return 1;
    }
    if (!busy && hit_rect(l.btn_check, lx, ly)) {
        dispatch_ota(a, magma_ota_make_request(MAGMA_OTA_OP_CHECK));
        return 1;
    }
    if (install_enabled(&a->ota) && hit_rect(l.btn_install, lx, ly)) {
        magma_ota_request req = magma_ota_make_request(MAGMA_OTA_OP_INSTALL);
        req.flags = MAGMA_OTA_FLAG_REBOOT;
        dispatch_ota(a, req);
        return 1;
    }
    if (a->ota.can_rollback && !busy && hit_rect(l.btn_rollback, lx, ly)) {
        magma_ota_request req = magma_ota_make_request(MAGMA_OTA_OP_ROLLBACK);
        req.flags = MAGMA_OTA_FLAG_REBOOT;
        dispatch_ota(a, req);
        return 1;
    }
    return 1;
}
