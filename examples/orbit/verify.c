#define _POSIX_C_SOURCE 200809L
#include "orbit.h"
#include "nopenos/sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#condition); return 0; \
} } while (0)

/* Desktop regression harness. The installed shell always uses Magma IPC. */
int orbit_verify_worker(orbit_host *a, int slot, pid_t *pid, int fds[2])
{
    int pixels=-1, ends[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET | SOCK_CLOEXEC,0,ends) < 0)
        return 0;
    *pid = -1;
    if (orbit_worker_buffers(ends[0],(unsigned)slot,&pixels) == 0) {
        char fd[20], index[20];
        snprintf(fd,sizeof(fd),"%d",ends[1]);
        snprintf(index,sizeof(index),"%d",slot);
        *pid = fork();
        if (!*pid) {
            sigset_t signals;
            sigemptyset(&signals);
            if (sigprocmask(SIG_SETMASK,&signals,NULL) == 0 && setsid() > 0 &&
                fcntl(ends[1],F_SETFD,0) == 0 && magma_sandbox_filter(MAGMA_PROFILE_B) == 0)
                execl("/proc/self/exe","nopenium-orbit","--worker",fd,index,a->app_path,(char *)NULL);
            _exit(127);
        }
    }
    close(ends[1]);
    if (*pid < 0) {
        close(ends[0]);
        if (pixels>=0)
            close(pixels);
        return 0;
    }
    fds[0] = ends[0];
    fds[1] = pixels;
    return 1;
}

static int iterate(orbit_host *a,unsigned duration)
{
    uint64_t next=orbit_time(), end=next+duration;
    do {
        struct pollfd fd[ORBIT_APPS];
        for (int i=0;i<ORBIT_APPS;++i)
            fd[i]=(struct pollfd){.fd=a->jobs[i].socket,.events=POLLIN};
        int motion;
        if (!orbit_step(a,next,&motion))
            return 0;
        if (poll(fd,ORBIT_APPS,motion?16:8)<0 && errno!=EINTR)
            return 0;
        for (int i=0;i<ORBIT_APPS;++i)
            if (fd[i].revents)
                orbit_receive_job(a,i);
        orbit_reap(a);
        next=orbit_time();
    } while (next<end);
    return 1;
}

static int settle(orbit_host *a)
{
    /* The software Vulkan driver can render a 1080p transition more slowly. */
    uint64_t deadline=orbit_time()+12000;
    do {
        if (!iterate(a,32))
            return 0;
        if (!a->model.edge && a->model.center==a->model.selected &&
            a->model.depth==a->model.target && !a->model.velocity && !a->model.changed)
            return 1;
    } while (orbit_time()<deadline);
    return 0;
}

static int capture(orbit_host *a,const char *dir,const char *name)
{
    char path[512];
    int length=snprintf(path,sizeof(path),"%s/%s.ppm",dir,name);
    if (length<0 || (size_t)length>=sizeof(path))
        return 0;
    FILE *f=fopen(path,"wb");
    if (!f)
        return 0;
    fprintf(f,"P6\n%u %u\n255\n",a->width,a->height);
    unsigned char row[NPI_MAX_W*3];
    for (uint32_t y=0;y<a->height;++y) {
        for (uint32_t x=0;x<a->width;++x) {
            uint32_t p=a->image[(size_t)y*a->width+x];
            row[x*3]=(unsigned char)(p>>16);
            row[x*3+1]=(unsigned char)(p>>8);
            row[x*3+2]=(unsigned char)p;
        }
        if (fwrite(row,3,a->width,f)!=a->width) {
            fclose(f);
            return 0;
        }
    }
    return fclose(f)==0;
}

static int mouse(orbit_host *a,float x,float y)
{
    orbit_pointer(a,x,y,NPI_DOWN);
    orbit_pointer(a,x,y,NPI_UP);
    return iterate(a,32);
}

static int message(orbit_host *a,const char *text)
{
    struct npi_message msg={.op=NPI_TEXT,.id=a->id,.serial=a->serial};
    if (snprintf(msg.text,sizeof(msg.text),"%s",text)>=(int)sizeof(msg.text))
        return 0;
    return orbit_handle(a,&msg);
}

static unsigned loaded(const orbit_host *a)
{
    unsigned count=0;
    for (unsigned i=0;i<ORBIT_APPS;++i)
        count+=a->jobs[i].pixels!=NULL;
    return count;
}

static float project_x(orbit_projection p,float u)
{
    float theta=p.angle*.01745329252f, x=(u-.5f)*p.w;
    return p.x+x*cosf(theta)*820/(820+p.depth-x*sinf(theta));
}

static int damage_test(orbit_host *a, int graph)
{
    size_t bytes=(size_t)a->width*a->height*4;
    uint32_t *partial=malloc(bytes);
    if (!partial)
        return 0;
    const uint64_t telemetry_due = a->telemetry_due;
    a->telemetry_due = UINT64_MAX;
    if (graph)
        a->cpu_history[31] = .55f;
    else
        a->telemetry.cpu=a->telemetry.cpu==37?82:37;
    a->model.changed=1;
    int ok=iterate(a,45);
    nui_vk_damage_v1 gpu=a->gpu_damage;
    struct npi_damage composed=a->damage;
    unsigned draws = nui_vk_draw_calls(a->vk);
    memcpy(partial,a->image,bytes);
    a->reference_full=1;
    ok=ok && orbit_canvas(a);
    a->reference_full=0;
    a->telemetry_due = telemetry_due;
    size_t mismatches=0;
    for (size_t i=0;i<bytes/4;++i)
        mismatches+=partial[i]!=a->image[i];
    free(partial);
    double percentage=100.0*gpu.rect.extent.width*gpu.rect.extent.height/(a->width*a->height);
    printf("DAMAGE %s GPU x=%d y=%d %ux%u area=%.4f%% LOAD_OP_%s, KMS rect %u,%u %ux%u, pixel_diff=%zu draw_calls=%u\n",
           graph ? "sparkline" : "telemetri",
           gpu.rect.offset.x,gpu.rect.offset.y,gpu.rect.extent.width,gpu.rect.extent.height,
           percentage,gpu.loaded?"LOAD":"CLEAR",composed.x,composed.y,composed.width,composed.height,mismatches,draws);
    return ok && draws == 1 && gpu.loaded && percentage>0 && percentage<15 && composed.width && !mismatches;
}

static int update_progress_damage_test(orbit_host *a)
{
    size_t bytes = (size_t)a->width * a->height * 4;
    uint32_t *partial = malloc(bytes);
    if (!partial)
        return 0;
    const uint64_t telemetry_due = a->telemetry_due;
    a->telemetry_due = UINT64_MAX;
    a->ota.state = MAGMA_OTA_STATE_DOWNLOADING;
    a->ota.progress_done = 320;
    a->ota.progress_total = 1000;
    a->ota.progress_percent = 32;
    a->model.changed = 1;
    int ok = iterate(a, 45);
    a->ota.progress_done = 680;
    a->ota.progress_percent = 68;
    a->model.changed = 1;
    ok = ok && iterate(a, 45);
    nui_vk_damage_v1 gpu = a->gpu_damage;
    struct npi_damage composed = a->damage;
    unsigned draws = nui_vk_draw_calls(a->vk);
    memcpy(partial, a->image, bytes);
    a->reference_full = 1;
    ok = ok && orbit_canvas(a);
    a->reference_full = 0;
    a->telemetry_due = telemetry_due;
    size_t mismatches = 0;
    for (size_t i = 0; i < bytes / 4; ++i)
        mismatches += partial[i] != a->image[i];
    free(partial);
    double percentage = 100.0 * gpu.rect.extent.width * gpu.rect.extent.height / (a->width * a->height);
    printf("DAMAGE update-progress GPU x=%d y=%d %ux%u area=%.4f%% LOAD_OP_%s, KMS rect %u,%u %ux%u, pixel_diff=%zu draw_calls=%u\n",
           gpu.rect.offset.x, gpu.rect.offset.y, gpu.rect.extent.width, gpu.rect.extent.height,
           percentage, gpu.loaded ? "LOAD" : "CLEAR", composed.x, composed.y, composed.width, composed.height,
           mismatches, draws);
    return ok && draws == 1 && gpu.loaded && percentage > 0 && percentage < 15 && composed.width && !mismatches;
}

static int update_room_test(orbit_host *a, const char *dir)
{
    const float s = orbit_ui_scale(a);
    const float saved_cpu = a->cpu_history[31];
    const unsigned saved_notes = a->note_count;

    /* 1. Enter Güncelleme Odası from Ev via Hızlı İşlemler -> Güncellemeler */
    nui_rect quick_upd = orbit_home_quick_item(a, 3);
    CHECK(mouse(a, (quick_upd.x + quick_upd.width * .5f) * s, (quick_upd.y + quick_upd.height * .5f) * s));
    CHECK(a->home_room == 1);
    CHECK(iterate(a, 45) && capture(a, dir, "update-room-idle"));

    /* 2. Measure idle >=300ms 0 FPS */
    uint64_t baseline = a->frames, stamp = orbit_time();
    a->telemetry_due = stamp + 1000;
    CHECK(iterate(a, 320) && a->frames == baseline);
    printf("IDLE update-room ms=%llu frames=%llu\n", (unsigned long long)(orbit_time() - stamp),
           (unsigned long long)(a->frames - baseline));

    /* 3. Progress bar partial refresh: LOAD_OP_LOAD + pixel_diff=0 */
    CHECK(update_progress_damage_test(a));

    /* 4. Verified candidate state + 0 FPS idle after completion */
    a->ota.state = MAGMA_OTA_STATE_READY;
    a->ota.ed25519_verified = 1;
    a->ota.sha256_verified = 1;
    a->ota.candidate_ready = 1;
    a->ota.can_rollback = 1;
    a->ota.passive_status = MAGMA_OTA_PASSIVE_PROTECTED;
    snprintf(a->ota.candidate_version, sizeof(a->ota.candidate_version), "2.0.0");
    a->ota.candidate_size = 25794969u;
    snprintf(a->ota.candidate_published, sizeof(a->ota.candidate_published), "2026-12-30T12:00:00Z");
    snprintf(a->ota.candidate_notes, sizeof(a->ota.candidate_notes),
             "Güncelleme Odası Magma A/B IPC bağlantısı.\n"
             "Ed25519 ve SHA-256 doğrulama rozetleri eklendi.\n"
             "Kısmi yenileme ile 0 FPS boşta çalışma korundu.");
    snprintf(a->ota.logs[0], MAGMA_OTA_LOG_LINE, "Yuva A (1.0.0) aktif ve sağlıklı");
    snprintf(a->ota.logs[1], MAGMA_OTA_LOG_LINE, "Ed25519 imza doğrulandı");
    snprintf(a->ota.logs[2], MAGMA_OTA_LOG_LINE, "Paket SHA-256 özeti doğrulandı");
    snprintf(a->ota.logs[3], MAGMA_OTA_LOG_LINE, "Aday sürüm pasif yuvaya kuruluma hazır");
    a->ota.log_count = 4;
    a->model.changed = 1;
    CHECK(iterate(a, 45) && capture(a, dir, "update-room-verified"));
    baseline = a->frames;
    stamp = orbit_time();
    a->telemetry_due = stamp + 1000;
    CHECK(iterate(a, 320) && a->frames == baseline);
    printf("IDLE update-room-verified ms=%llu frames=%llu\n", (unsigned long long)(orbit_time() - stamp),
           (unsigned long long)(a->frames - baseline));

    /* 5. Return to Ev via sidebar and verify state preserved; re-enter via sidebar */
    nui_rect ev_tab = orbit_home_sidebar_item(a, 0);
    nui_rect upd_tab = orbit_home_sidebar_item(a, 1);
    CHECK(mouse(a, (ev_tab.x + ev_tab.width * .5f) * s, (ev_tab.y + ev_tab.height * .5f) * s));
    CHECK(a->home_room == 0 && a->note_count == saved_notes && a->cpu_history[31] == saved_cpu);
    CHECK(mouse(a, (upd_tab.x + upd_tab.width * .5f) * s, (upd_tab.y + upd_tab.height * .5f) * s));
    CHECK(a->home_room == 1);
    CHECK(mouse(a, (ev_tab.x + ev_tab.width * .5f) * s, (ev_tab.y + ev_tab.height * .5f) * s));
    CHECK(a->home_room == 0);
    orbit_update_room_init(a);
    puts("PASS Ev <-> Güncelleme Odası navigation, state preservation, 0 FPS idle and progress LOAD_OP_LOAD");
    return 1;
}

static int write_text_file(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    size_t len = strlen(content);
    int ok = fwrite(content, 1, len, f) == len;
    return fclose(f) == 0 && ok;
}

static int files_damage_click(orbit_host *a, const char *tag, float px, float py)
{
    size_t bytes = (size_t)a->width * a->height * 4;
    uint32_t *partial = malloc(bytes);
    if (!partial)
        return 0;
    const uint64_t telemetry_due = a->telemetry_due;
    a->telemetry_due = UINT64_MAX;
    orbit_pointer(a, px, py, NPI_DOWN);
    orbit_pointer(a, px, py, NPI_UP);
    int ok = iterate(a, 45);
    nui_vk_damage_v1 gpu = a->gpu_damage;
    struct npi_damage composed = a->damage;
    unsigned draws = nui_vk_draw_calls(a->vk);
    memcpy(partial, a->image, bytes);
    a->reference_full = 1;
    ok = ok && orbit_canvas(a);
    a->reference_full = 0;
    a->telemetry_due = telemetry_due;
    size_t mismatches = 0;
    for (size_t i = 0; i < bytes / 4; ++i)
        mismatches += partial[i] != a->image[i];
    free(partial);
    double percentage = 100.0 * gpu.rect.extent.width * gpu.rect.extent.height / (a->width * a->height);
    printf("DAMAGE %s GPU x=%d y=%d %ux%u area=%.4f%% LOAD_OP_%s, KMS rect %u,%u %ux%u, pixel_diff=%zu draw_calls=%u\n",
           tag, gpu.rect.offset.x, gpu.rect.offset.y, gpu.rect.extent.width, gpu.rect.extent.height,
           percentage, gpu.loaded ? "LOAD" : "CLEAR", composed.x, composed.y, composed.width, composed.height,
           mismatches, draws);
    return ok && draws == 1 && gpu.loaded && percentage > 0 && composed.width && !mismatches;
}

static int files_find_visible(const orbit_host *a, const char *name)
{
    for (unsigned v = 0; v < a->files.shown; ++v)
        if (!strcmp(a->files.entry[a->files.order[v]].name, name))
            return (int)v;
    return -1;
}

static int files_room_test(orbit_host *a, const char *dir)
{
    const float s = orbit_ui_scale(a);
    const char *saved_data = a->data_path;
    const magma_orbit_storage saved_storage = a->storage;
    const unsigned saved_notes = a->note_count;

    char root[512], outside[512], path[640];
    snprintf(root, sizeof(root), "%s/nopen-data", dir);
    snprintf(outside, sizeof(outside), "%s/outside-secret", dir);
    char cleanup[1200];
    CHECK(snprintf(cleanup, sizeof(cleanup), "rm -rf '%s' '%s'", root, outside) < (int)sizeof(cleanup));
    CHECK(system(cleanup) == 0);

    CHECK(mkdir(root, 0700) == 0 && mkdir(outside, 0700) == 0);
    snprintf(path, sizeof(path), "%s/gizli.txt", outside);
    CHECK(write_text_file(path, "yetkisiz içerik\n"));

    snprintf(path, sizeof(path), "%s/Ortak", root);
    CHECK(mkdir(path, 0755) == 0);
    snprintf(path, sizeof(path), "%s/Kopru", root);
    CHECK(mkdir(path, 0755) == 0);
    snprintf(path, sizeof(path), "%s/Kullanicilar", root);
    CHECK(mkdir(path, 0755) == 0);
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/Projeler", root);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/Projeler/alt.ns", root);
    CHECK(write_text_file(path, "\"Alt klasör hazır\" >> yaz.\n"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/merhaba.ns", root);
    CHECK(write_text_file(path,
        "Fiil oluştur selamla: Metin Ad {\n"
        "    \"Merhaba \" >> bas.\n"
        "    Ad >> yaz.\n"
        "}\n"
        "\"NopenOS\" >> selamla.\n"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/notlar.txt", root);
    CHECK(write_text_file(path, "Türkçe doğrulama: ğüşıİöç\nİkinci satır.\n"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/ayar.json", root);
    CHECK(write_text_file(path, "{\"kanal\":\"kararlı\",\"tema\":\"kızıl\"}\n"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/rapor.md", root);
    CHECK(write_text_file(path, "# NopenOS\nBelgeler sekmesi hazır.\n"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/ekran.png", root);
    CHECK(write_text_file(path, "PNG"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/ezgi.mp3", root);
    CHECK(write_text_file(path, "MP3"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/tanıtım.mp4", root);
    CHECK(write_text_file(path, "MP4"));
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/dışarı-bağ", root);
    CHECK(symlink(outside, path) == 0);

    a->data_path = root;
    orbit_home_sample(a);
    const uint64_t saved_telemetry_due = a->telemetry_due;
    a->telemetry_due = UINT64_MAX;
    const float post_sample_cpu = a->cpu_history[31];
    CHECK(a->storage.total > 0);

    /* 1. Enter Belgeler via sidebar; verify standard folders prepared and symlink hidden */
    nui_rect docs_tab = orbit_home_sidebar_item(a, ORBIT_ROOM_FIRST_FILE);
    CHECK(mouse(a, (docs_tab.x + docs_tab.width * .5f) * s, (docs_tab.y + docs_tab.height * .5f) * s));
    CHECK(a->home_room == ORBIT_ROOM_FIRST_FILE && a->files.mounted == 1 && a->files.count == 8);
    CHECK(files_find_visible(a, "dışarı-bağ") < 0);
    for (unsigned i = 0; i < 5; ++i) {
        struct stat st;
        snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/%s", root, magma_files_standard[i]);
        CHECK(lstat(path, &st) == 0 && S_ISDIR(st.st_mode));
    }

    /* 2. Idle >=300 ms 0 FPS in Belgeler */
    uint64_t baseline = a->frames, stamp = orbit_time();
    CHECK(iterate(a, 320) && a->frames == baseline);
    printf("IDLE files-belgeler ms=%llu frames=%llu\n", (unsigned long long)(orbit_time() - stamp),
           (unsigned long long)(a->frames - baseline));

    /* 3. Selection change: LOAD_OP_LOAD + pixel_diff=0 + preview drawer */
    int folder_v = files_find_visible(a, "Projeler");
    int script_v = files_find_visible(a, "merhaba.ns");
    CHECK(folder_v >= 0 && script_v >= 0);
    nui_rect r_folder = orbit_files_item_rect(a, (unsigned)folder_v);
    CHECK(mouse(a, (r_folder.x + r_folder.width * .5f) * s, (r_folder.y + r_folder.height * .5f) * s));
    CHECK(a->files.selected >= 0 && !strcmp(a->files.entry[a->files.selected].name, "Projeler"));
    nui_rect r_script = orbit_files_item_rect(a, (unsigned)script_v);
    CHECK(files_damage_click(a, "files-select", (r_script.x + r_script.width * .5f) * s,
                             (r_script.y + r_script.height * .5f) * s));
    CHECK(a->files.selected >= 0 && !strcmp(a->files.entry[a->files.selected].name, "merhaba.ns"));
    CHECK(a->files.preview_state == 1 && a->files.lines >= 3);
    CHECK(capture(a, dir, "files-belgeler-grid"));

    /* 4. Izgara <-> Liste toggle: LOAD_OP_LOAD + pixel_diff=0 */
    nui_rect btn_list = orbit_files_control_rect(a, 3);
    CHECK(files_damage_click(a, "files-to-list", (btn_list.x + btn_list.width * .5f) * s,
                             (btn_list.y + btn_list.height * .5f) * s));
    CHECK(a->files.tab[0].list_view == 1);
    CHECK(capture(a, dir, "files-belgeler-list"));
    nui_rect btn_grid = orbit_files_control_rect(a, 2);
    CHECK(files_damage_click(a, "files-to-grid", (btn_grid.x + btn_grid.width * .5f) * s,
                             (btn_grid.y + btn_grid.height * .5f) * s));
    CHECK(a->files.tab[0].list_view == 0);

    /* 5. Live Ara... filter */
    nui_rect btn_search = orbit_files_control_rect(a, 1);
    CHECK(mouse(a, (btn_search.x + btn_search.width * .5f) * s, (btn_search.y + btn_search.height * .5f) * s));
    CHECK(message(a, "merhaba") && iterate(a, 30) && a->files.shown == 1);
    for (unsigned i = 0; i < 7; ++i)
        orbit_key(a, NPI_BACKSPACE, 0);
    orbit_key(a, NPI_ESCAPE, 0);
    CHECK(iterate(a, 30) && a->files.shown == 8);

    /* 6. Negative path-escape tests (../, absolute path, symlink out) */
    CHECK(orbit_files_try_open(a, "..") < 0);
    CHECK(orbit_files_try_open(a, "../..") < 0);
    CHECK(orbit_files_try_open(a, "/etc") < 0);
    CHECK(orbit_files_try_open(a, "dışarı-bağ") < 0);
    CHECK(a->files.tab[0].path[0] == 0);

    /* 7. Real + Yeni Klasör -> two-step Sil (Sil -> Silmeyi Onayla) */
    nui_rect btn_newdir = orbit_files_control_rect(a, 4);
    CHECK(mouse(a, (btn_newdir.x + btn_newdir.width * .5f) * s, (btn_newdir.y + btn_newdir.height * .5f) * s));
    nui_rect btn_ok = orbit_files_action_rect(a, 0);
    CHECK(mouse(a, (btn_ok.x + btn_ok.width * .5f) * s, (btn_ok.y + btn_ok.height * .5f) * s));
    struct stat st;
    snprintf(path, sizeof(path), "%s/Kullanicilar/user-2100/Belgeler/Yeni Klasör", root);
    CHECK(lstat(path, &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(a->files.selected >= 0 && !strcmp(a->files.entry[a->files.selected].name, "Yeni Klasör"));
    /* Step 1: Sil (must ask confirm, folder still on disk) */
    nui_rect btn_del = orbit_files_action_rect(a, 2);
    CHECK(mouse(a, (btn_del.x + btn_del.width * .5f) * s, (btn_del.y + btn_del.height * .5f) * s));
    CHECK(a->files.confirm == 1 && lstat(path, &st) == 0);
    /* Step 2: Silmeyi Onayla */
    nui_rect btn_confirm = orbit_files_action_rect(a, 0);
    CHECK(mouse(a, (btn_confirm.x + btn_confirm.width * .5f) * s, (btn_confirm.y + btn_confirm.height * .5f) * s));
    CHECK(a->files.confirm == 0 && lstat(path, &st) < 0 && errno == ENOENT);

    /* 8. Open subfolder Projeler and return via Üst Klasör */
    folder_v = files_find_visible(a, "Projeler");
    CHECK(folder_v >= 0);
    r_folder = orbit_files_item_rect(a, (unsigned)folder_v);
    CHECK(mouse(a, (r_folder.x + r_folder.width * .5f) * s, (r_folder.y + r_folder.height * .5f) * s));
    nui_rect btn_open = orbit_files_action_rect(a, 0);
    CHECK(mouse(a, (btn_open.x + btn_open.width * .5f) * s, (btn_open.y + btn_open.height * .5f) * s));
    CHECK(!strcmp(a->files.tab[0].path, "Projeler") && files_find_visible(a, "alt.ns") >= 0);
    nui_rect btn_up = orbit_files_control_rect(a, 0);
    CHECK(mouse(a, (btn_up.x + btn_up.width * .5f) * s, (btn_up.y + btn_up.height * .5f) * s));
    CHECK(a->files.tab[0].path[0] == 0);

    /* 9. All remaining tabs (Fotoğraflar..Videolar + NOPEN_DATA) */
    for (unsigned room = ORBIT_ROOM_FIRST_FILE + 1; room <= ORBIT_ROOM_LAST_FILE; ++room) {
        nui_rect tab = orbit_home_sidebar_item(a, room);
        CHECK(mouse(a, (tab.x + tab.width * .5f) * s, (tab.y + tab.height * .5f) * s));
        CHECK(a->home_room == room && a->files.mounted == 1);
    }
    nui_rect data_tab = orbit_home_data_item(a);
    CHECK(mouse(a, (data_tab.x + data_tab.width * .5f) * s, (data_tab.y + data_tab.height * .5f) * s));
    CHECK(a->home_room == ORBIT_ROOM_DATA && a->files.mounted == 1);
    CHECK(files_find_visible(a, "Kullanicilar") >= 0 && files_find_visible(a, "Ortak") >= 0);
    CHECK(capture(a, dir, "files-nopen-data"));

    /* 10. Return to Güncelleme Odası and Ev with state preserved */
    nui_rect upd_tab = orbit_home_sidebar_item(a, ORBIT_ROOM_UPDATES);
    CHECK(mouse(a, (upd_tab.x + upd_tab.width * .5f) * s, (upd_tab.y + upd_tab.height * .5f) * s));
    CHECK(a->home_room == ORBIT_ROOM_UPDATES);
    nui_rect ev_tab = orbit_home_sidebar_item(a, 0);
    CHECK(mouse(a, (ev_tab.x + ev_tab.width * .5f) * s, (ev_tab.y + ev_tab.height * .5f) * s));
    CHECK(a->home_room == 0 && a->note_count == saved_notes && a->cpu_history[31] == post_sample_cpu);

    a->telemetry_due = saved_telemetry_due;
    a->data_path = saved_data;
    a->storage = saved_storage;
    memset(&a->files, 0, sizeof(a->files));
    CHECK(system(cleanup) == 0);
    puts("PASS Ev <-> Belgeler/Medya/NOPEN_DATA navigation, 0 FPS idle, selection/view LOAD_OP_LOAD, path-escape reject and + Yeni Klasör/Sil");
    return 1;
}

static int group_test(orbit_host *a,int slot)
{
    int alive[2],started[2];
    CHECK(pipe(alive)==0 && pipe(started)==0);
    pid_t leader=fork();
    CHECK(leader>=0);
    if (!leader) {
        signal(SIGTERM,SIG_DFL);
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGTERM);
        if (sigprocmask(SIG_UNBLOCK, &signals, NULL))
            _exit(1);
        close(alive[0]);
        close(started[0]);
        if (setsid()<0) _exit(1);
        pid_t member=fork();
        if (!member) for (;;) pause();
        if (member<0 || write(started[1],&member,sizeof(member))!=sizeof(member)) _exit(1);
        for (;;) pause();
    }
    close(started[1]);
    close(alive[1]);
    pid_t member;
    CHECK(read(started[0],&member,sizeof(member))==sizeof(member) && member>1);
    close(started[0]);
    uint64_t ticks=0,rss=0;
    CHECK(orbit_proc_read(1,&ticks,&rss));
    pid_t unrelated=a->jobs[0].pid;
    CHECK(unrelated>1 && getpgid(member)==leader && getpgid(unrelated)!=leader);
    a->jobs[slot]=(orbit_process){.pid=leader,.socket=-1,.group=-1,.cpu=-1,.life=ORBIT_LIVE};
    orbit_open(&a->model,slot);
    CHECK(orbit_stop(a,slot));
    struct pollfd reader={.fd=alive[0],.events=POLLIN};
    CHECK(poll(&reader,1,1800)>0 && (reader.revents&POLLHUP));
    close(alive[0]);
    CHECK(iterate(a,100) && a->jobs[slot].life==ORBIT_OFF && kill(unrelated,0)==0 && orbit_proc_read(1,&ticks,&rss));
    printf("PASS isolated termination leader=%ld member=%ld sibling=%ld PID 1 alive\n",
           (long)leader,(long)member,(long)unrelated);
    return 1;
}

int orbit_verify(orbit_host *a,const char *dir)
{
    struct npi_message config={.op=NPI_CONFIGURE,.id=1,.serial=1,.a=NPI_DEFAULT_W,.b=NPI_DEFAULT_H,.c=1000};
    CHECK(orbit_handle(a,&config));
    char note_file[512];
    int file_length=snprintf(note_file,sizeof(note_file),"%s/tasks.tsv",dir);
    CHECK(file_length>0 && (size_t)file_length<sizeof(note_file));
    a->notes_file=note_file;
    /* The cold Vulkan frame may compile pipelines. Measure idle after it settles. */
    a->telemetry_due = 0;
    CHECK(iterate(a,35));
    CHECK(a->frames==1);
    printf("EV initial draw_calls=%u layout_ms=%.6f\n", nui_vk_draw_calls(a->vk), a->layout_ms);
    CHECK(nui_vk_draw_calls(a->vk) <= 4);
    uint64_t baseline=a->frames, stamp=orbit_time();
    a->telemetry_due = stamp + 1000;
    CHECK(iterate(a,320));
    CHECK(a->frames==baseline);
    printf("IDLE cockpit ms=%llu frames=%llu\n",(unsigned long long)(orbit_time()-stamp),
           (unsigned long long)(a->frames-baseline));
    unsigned old=0;
    for (size_t i=0;i<(size_t)a->width*a->height;++i) {
        uint32_t color=a->image[i]&0xffffff;
        old+=color==0x244e84 || color==0x5179ab || color==0x842b46;
    }
    CHECK(old==0);
    CHECK(capture(a,dir,"cockpit"));
    printf("PASS cockpit legacy pixels=%u RAM=%u MiB\n",old,a->telemetry.ram_total_mib);

    CHECK(damage_test(a, 0) && damage_test(a, 1));
    a->cpu_history[31] = .73f;
    a->model.changed = 1;
    CHECK(iterate(a, 35));
    CHECK(update_room_test(a, dir));
    CHECK(files_room_test(a, dir));
    orbit_key(a, NPI_F12, 0);
    CHECK(iterate(a, 30) && capture(a, dir, "devtools"));
    orbit_key(a, NPI_F12, 0);
    nui_rect task_box = orbit_home_list(a);
    a->telemetry_due = orbit_time() + 2000;
    CHECK(mouse(a, task_box.x + task_box.width - 45, task_box.y + 25) && a->shimmer_duration);
    uint64_t shimmer_frames = a->frames;
    CHECK(iterate(a, 380) && !a->shimmer_duration && a->frames > shimmer_frames && settle(a));
    baseline = a->frames;
    stamp = orbit_time();
    a->telemetry_due = stamp + 1000;
    CHECK(iterate(a, 320) && a->frames == baseline);
    printf("IDLE shimmer ms=%llu frames=%llu\n", (unsigned long long)(orbit_time() - stamp),
           (unsigned long long)(a->frames - baseline));
    orbit_key(a, NPI_ESCAPE, 0);
    nui_rect android = orbit_dock_item(a, 3);
    float dock_y = android.y + android.height * .5f;
    CHECK(mouse(a,android.x+android.width*.5f,dock_y) && a->model.mode==ORBIT_REALM && a->model.realm==1);
    CHECK(orbit_realms[1].start(NULL)==-ENOTSUP && orbit_realms[2].status(NULL)==ORBIT_OFF);
    CHECK(capture(a,dir,"realm"));
    orbit_key(a,NPI_ESCAPE,0);
    nui_rect launcher = orbit_home_launcher(a);
    CHECK(mouse(a, launcher.x + launcher.width * .5f, dock_y) &&
          a->model.mode == ORBIT_DECK && a->model.count == 0);
    CHECK(mouse(a,60,49) && a->menu && capture(a,dir,"applications"));
    CHECK(mouse(a,119,112) && a->jobs[1].pid>1);
    CHECK(settle(a));
    CHECK(orbit_stop(a,1));
    uint64_t catalog_deadline=orbit_time()+2500;
    while (a->jobs[1].life!=ORBIT_OFF && orbit_time()<catalog_deadline)
        CHECK(iterate(a,24));
    CHECK(a->jobs[1].life==ORBIT_OFF);
    a->demo=1;
    orbit_key(a,NPI_F1,0);
    CHECK(a->model.mode==ORBIT_DECK && a->model.count==5);
    a->demo=0;
    uint64_t deadline=orbit_time()+12000;
    while (loaded(a)<5 && orbit_time()<deadline)
        CHECK(iterate(a,32));
    CHECK(loaded(a)==5 && a->model.selected==2);
    for (int i=0;i<ORBIT_APPS;++i)
        CHECK((a->jobs[i].pixels[4*ORBIT_W+4]&0xffffff)==0x0b0c10);
    for (int i=0;i<ORBIT_APPS;++i)
        CHECK(a->jobs[i].pid>0);
    orbit_pointer(a,a->width*.5f,a->height*.24f,NPI_MOVE);
    CHECK(iterate(a,22) && capture(a,dir,"orbit"));
    orbit_projection p=orbit_geometry(&a->model,2,a->width,a->height);
    orbit_projection side=orbit_geometry(&a->model,0,a->width,a->height);
    CHECK(p.angle==0 && fabsf(side.angle)>=8 && fabsf(side.angle)<=15 && side.depth>p.depth);
    orbit_key(a,NPI_Q,NPI_MOD_SUPER);
    CHECK(settle(a) && a->model.selected==1 && a->model.center==1);
    orbit_key(a,NPI_E,NPI_MOD_SUPER);
    CHECK(settle(a) && a->model.selected==2 && a->model.center==2);
    orbit_pointer(a,a->width*.74f,160,NPI_MOVE);
    CHECK(iterate(a,100) && a->model.center==2 && a->model.edge==0);
    orbit_pointer(a,a->width*.9f,160,NPI_MOVE);
    CHECK(fabsf(a->model.edge-.25f)<.001f);
    deadline=orbit_time()+8000;
    while (a->model.center<=2.15f && orbit_time()<deadline)
        CHECK(iterate(a,32));
    CHECK(a->model.center>2.15f);
    float advanced=a->model.center;
    orbit_pointer(a,a->width*.5f,160,NPI_MOVE);
    CHECK(settle(a) && a->model.edge==0 && a->model.velocity==0);
    printf("PASS orbit clients=%u yaw=%.1f° edge 0.25 center=%.2f Q/E\n",loaded(a),fabsf(side.angle),advanced);

    unsigned target=a->model.selected>0?a->model.selected-1:1;
    orbit_projection target_card=orbit_geometry(&a->model,target,a->width,a->height);
    /* A click must keep its selection while the previous edge motion settles. */
    orbit_pointer(a,target_card.x,target_card.y,NPI_DOWN);
    CHECK(a->drag==(int)target);
    a->model.velocity=-.35f;
    orbit_pointer(a,target_card.x,target_card.y,NPI_UP);
    baseline=a->frames;
    CHECK(settle(a) && a->model.depth==0 && a->model.mode==ORBIT_CONTENT && a->model.selected==target);
    CHECK(capture(a,dir,"content"));
    uint64_t animated=a->frames-baseline;
    CHECK(animated>2);
    baseline=a->frames;
    stamp=orbit_time();
    CHECK(iterate(a,320) && baseline==a->frames);
    printf("ANIMATE dive frames=%llu settled_idle_ms=%llu settled_idle_frames=%llu\n",
           (unsigned long long)animated,(unsigned long long)(orbit_time()-stamp),
           (unsigned long long)(a->frames-baseline));
    orbit_key(a,NPI_SUPER_DOWN,0);
    CHECK(settle(a) && a->model.depth==1);
    int moving=(int)a->model.selected==0?1:(int)a->model.selected-1;
    orbit_projection from=orbit_geometry(&a->model,(unsigned)moving,a->width,a->height);
    orbit_projection to=orbit_geometry(&a->model,a->model.selected,a->width,a->height);
    orbit_pointer(a,from.x,from.y,NPI_DOWN);
    CHECK(a->drag==moving);
    float x=project_x(to,.27f);
    orbit_pointer(a,x,to.y,NPI_MOVE);
    CHECK(iterate(a,45) && capture(a,dir,"split-preview"));
    orbit_pointer(a,x,to.y,NPI_UP);
    CHECK(a->model.count==4 && a->model.scenes[a->model.selected].right>=0);
    orbit_key(a,NPI_SUPER_UP,0);
    CHECK(settle(a) && a->model.depth==0);
    orbit_pointer(a,a->width*.5f,460,NPI_DOWN);
    CHECK(a->divider);
    orbit_pointer(a,a->width*.62f,460,NPI_MOVE);
    orbit_pointer(a,a->width*.62f,460,NPI_UP);
    CHECK(fabsf(a->model.scenes[a->model.selected].ratio-.62f)<.001f);
    CHECK(iterate(a,35) && capture(a,dir,"split"));
    orbit_key(a,NPI_F1,0);
    CHECK(settle(a));
    p=orbit_geometry(&a->model,a->model.selected,a->width,a->height);
    orbit_pointer(a,project_x(p,.78f),p.y,NPI_DOWN);
    CHECK(a->drag==(int)a->model.selected && a->part);
    CHECK(orbit_hit(&a->model,p.x+229,p.y-220,a->width,a->height)<0);
    orbit_pointer(a,p.x+229,p.y-220,NPI_MOVE);
    orbit_pointer(a,p.x+229,p.y-220,NPI_UP);
    CHECK(a->model.count==5);
    CHECK(settle(a));
    unsigned previous=a->model.selected;
    orbit_key(a,NPI_Q,NPI_MOD_SUPER|NPI_SHIFT);
    CHECK(previous>0 && a->model.count==4);
    CHECK(orbit_detach(&a->model,a->model.selected,1));
    CHECK(settle(a));
    printf("PASS drag split ratio=62%% detach and Super+Shift+Q\n");

    int id=a->model.scenes[a->model.selected].left;
    p=orbit_geometry(&a->model,a->model.selected,a->width,a->height);
    orbit_pointer(a,p.x,p.y,NPI_DOWN);
    orbit_pointer(a,p.x,p.y+79,NPI_UP);
    CHECK(a->jobs[id].life==ORBIT_FROZEN);
    if (a->jobs[id].group<0) {
        int result=0;
        CHECK(waitpid(a->jobs[id].pid,&result,WUNTRACED)==a->jobs[id].pid && WIFSTOPPED(result));
    }
    CHECK(iterate(a,35) && capture(a,dir,"frozen"));
    CHECK(mouse(a,p.x,p.y) && a->jobs[id].life==ORBIT_LIVE);
    orbit_key(a,NPI_F1,0);
    CHECK(settle(a));
    p=orbit_geometry(&a->model,a->model.selected,a->width,a->height);
    orbit_pointer(a,p.x,p.y,NPI_DOWN);
    orbit_pointer(a,p.x,p.y-88,NPI_UP);
    CHECK(a->jobs[id].life==ORBIT_CLOSING);
    deadline=orbit_time()+3000;
    while (a->jobs[id].life!=ORBIT_OFF && orbit_time()<deadline)
        CHECK(iterate(a,40));
    CHECK(a->jobs[id].life==ORBIT_OFF && a->model.count==4);
    CHECK(orbit_start(a,id) && iterate(a,140) && a->model.count==5);
    printf("PASS owned-process drag freeze, click wake, upward close and reopen\n");

    CHECK(mouse(a,60,49) && a->menu && mouse(a,125,210) && a->model.mode==ORBIT_TASKS);
    CHECK(iterate(a,1070) && a->telemetry.cores>0);
    float task_y=orbit_task_top(a)+20;
    CHECK(mouse(a,90,task_y) && a->task_expanded==0);
    CHECK(capture(a,dir,"tasks"));
    CHECK(message(a,"nopenapps") && orbit_task_row(a,0)==1 && orbit_task_row(a,1)<0);
    while (a->search_bytes) orbit_key(a,NPI_BACKSPACE,0);
    CHECK(mouse(a,204,task_y-58) && a->task_services);
    pid_t intact=a->jobs[0].pid;
    CHECK(mouse(a,a->width-55,task_y) && a->jobs[0].pid==intact && a->jobs[0].life==ORBIT_LIVE);
    CHECK(capture(a,dir,"services"));
    CHECK(mouse(a,88,task_y-58) && !a->task_services);
    int cpus[MAGMA_ORBIT_CORES];
    uint32_t count=magma_orbit_affinity(0,cpus,MAGMA_ORBIT_CORES);
    CHECK(count>0 && mouse(a,36+(a->width-72)*.62f,task_y));
    CHECK(a->jobs[0].cpu>=0 && magma_orbit_affinity(a->jobs[0].pid,cpus,MAGMA_ORBIT_CORES)==1 &&
          cpus[0]==a->jobs[0].cpu);
    printf("PASS reserved child affinity CPU=%d measured cores=%u\n",a->jobs[0].cpu,a->telemetry.cores);
    CHECK(mouse(a,orbit_home_launcher(a).x-50,dock_y) && a->model.mode==ORBIT_SHELL);
    CHECK(message(a,"ortam durum"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(iterate(a,30) && strstr(a->response,"5 sahne") && capture(a,dir,"shell"));
    id=a->model.scenes[a->model.selected].left;
    CHECK(message(a,"dondur"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(a->jobs[id].life==ORBIT_FROZEN && message(a,"uyandır"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(a->jobs[id].life==ORBIT_LIVE);
    CHECK(message(a,"yeniden başlat"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(a->critical && message(a,"iptal"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(!a->critical && a->history_count>=4);
    printf("PASS task manager search, read-only services, NopenShell history and critical confirmation\n");

    orbit_key(a,NPI_F1,0);
    for (unsigned i=0;i<a->model.count;++i)
        if (a->model.scenes[i].left==0)
            a->model.selected=i;
    orbit_key(a,NPI_SUPER_UP,0);
    CHECK(settle(a) && a->model.mode==ORBIT_CONTENT && a->model.depth==0);
    CHECK(mouse(a,a->width*80.f/ORBIT_W,a->height*151.f/ORBIT_H) && message(a,"İğüş ÇÖ"));
    CHECK(iterate(a,35) && mouse(a,a->width*80.f/ORBIT_W,a->height*203.f/ORBIT_H));
    deadline=orbit_time()+6000;
    while (!a->jobs[0].events && orbit_time()<deadline)
        CHECK(iterate(a,24));
    CHECK(a->jobs[0].events==1 && !strcmp(a->jobs[0].text,"İğüş ÇÖ") && iterate(a,32) && capture(a,dir,"runtime"));
    printf("PASS NopenScript Runtime events=%u, Turkish input=%s\n",a->jobs[0].events,a->jobs[0].text);
    CHECK(a->note_count==1 && !strcmp(a->notes[0].text,"İğüş ÇÖ"));
    orbit_key(a,NPI_ESCAPE,0);
    CHECK(mouse(a,orbit_dock_item(a, 0).x+34,dock_y) && a->model.mode==ORBIT_COCKPIT);
    nui_rect list=orbit_home_list(a);
    CHECK(mouse(a,list.x+29,list.y+93) && a->notes[0].done);
    CHECK(a->burst.duration == 350 && capture(a,dir,"home-particles"));
    a->telemetry_due = orbit_time() + 2000;
    uint64_t burst_frames = a->frames;
    CHECK(iterate(a, 410) && !a->burst.duration && a->frames > burst_frames && settle(a));
    CHECK(capture(a,dir,"home"));
    baseline = a->frames;
    stamp = orbit_time();
    a->telemetry_due = stamp + 1000;
    CHECK(iterate(a, 320) && a->frames == baseline);
    printf("IDLE particles ms=%llu frames=%llu\n", (unsigned long long)(orbit_time() - stamp),
           (unsigned long long)(a->frames - baseline));
    orbit_host reopened={.notes_file=note_file};
    orbit_notes_load(&reopened);
    CHECK(reopened.note_count==1 && reopened.notes[0].done && !strcmp(reopened.notes[0].text,"İğüş ÇÖ"));
    a->notes_file=NULL;
    CHECK(orbit_stop(a,4));
    deadline=orbit_time()+2500;
    while (a->jobs[4].life!=ORBIT_OFF && orbit_time()<deadline)
        CHECK(iterate(a,25));
    CHECK(a->jobs[4].life==ORBIT_OFF && group_test(a,4));
    printf("PASS Notes → Ev synchronized text and checkbox\n");
    pid_t notes_worker=a->jobs[0].pid;
    struct npi_message resized={.op=NPI_CONFIGURE,.id=a->id,.serial=a->serial+1,.a=800,.b=600};
    CHECK(orbit_handle(a,&resized));
    deadline=orbit_time()+3000;
    while (loaded(a)<4 && orbit_time()<deadline)
        CHECK(iterate(a,25));
    CHECK(loaded(a)==4 && a->jobs[0].pid==notes_worker && a->jobs[0].surface==2 &&
          a->jobs[0].width==384 && a->jobs[0].height==240);
    CHECK((a->jobs[0].pixels[4*a->jobs[0].width+4]&0xffffff)==0x0b0c10);
    puts("PASS Orbit Profile B Vulkan surface resized by SCM_RIGHTS");
    return 1;
}
