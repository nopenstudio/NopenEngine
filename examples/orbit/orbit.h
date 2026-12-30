#ifndef NOPENIUM_ORBIT_H
#define NOPENIUM_ORBIT_H
#include "model.h"
#include "canvas.h"
#include "nopenos/nopenium.h"
#include "nopenos/orbit.h"
#include "nopenos/orbit_admin.h"
#include "nopenos/ota_ipc.h"
#include "nopenos/files.h"
#include "nopenos/perm.h"
#include <stdbool.h>
#include <stddef.h>

#define ORBIT_W ORBIT_WORKER_WIDTH
#define ORBIT_H ORBIT_WORKER_HEIGHT
#define ORBIT_NOTES 24u
#define ORBIT_NOTE_BYTES 160u
enum { ORBIT_NOTE_APPEND=128, ORBIT_NOTE_SNAPSHOT, ORBIT_APP_LAUNCH };
typedef struct { unsigned done; char text[ORBIT_NOTE_BYTES+1]; } orbit_note;
typedef struct {
    pid_t pid;
    int socket, group, cpu;
    enum orbit_life life;
    const uint32_t *pixels, *shared;
    uint32_t *snapshot;
    uint32_t worker_uid, frame_serial, surface, width, height;
    uint32_t events;
    char text[32];
    uint64_t deadline, ticks, rss, stats_at;
    unsigned cpu_percent;
} orbit_process;
enum {
    ORBIT_ROOM_UPDATES = 1, ORBIT_ROOM_FIRST_FILE = 2, ORBIT_ROOM_LAST_FILE = 6,
    ORBIT_ROOM_DISPLAY = 7, ORBIT_ROOM_SYSTEM = 8, ORBIT_ROOM_DATA = 9
};
enum { ORBIT_SYS_TAB_PERMS = 0, ORBIT_SYS_TAB_AUDIT = 1, ORBIT_SYS_TAB_SUMMARY = 2 };
enum {
    ORBIT_POPOVER_NONE = 0, ORBIT_POPOVER_NET = 1, ORBIT_POPOVER_AUDIO = 2,
    ORBIT_POPOVER_NOTIFY = 3, ORBIT_POPOVER_POWER = 4
};
enum { ORBIT_POWER_CONFIRM_NONE = 0, ORBIT_POWER_CONFIRM_REBOOT = 1, ORBIT_POWER_CONFIRM_POWEROFF = 2 };
enum { ORBIT_NOTIFY_MAX = 8 };
typedef struct {
    char title[48];
    char detail[96];
    char time_text[12];
    uint8_t severity;
} orbit_notification;
typedef struct {
    char perm_socket[128];
    uid_t perm_server_uid;
    int perm_connected;
    int landlock_abi;
    unsigned sys_tab;
    unsigned selected_group;
    unsigned group_count;
    magma_perm_group_summary groups[MAGMA_PERM_MAX_GROUPS];
    unsigned rule_count;
    magma_perm_rule rules[MAGMA_PERM_REPLY_RULES];
    unsigned selected_rule;
    unsigned audit_count;
    magma_perm_audit_entry audit[MAGMA_PERM_REPLY_AUDIT];
    char target_path[MAGMA_PERM_PATH];
    char status[96];
    int status_good;
    char kernel_release[64];
    unsigned brightness;
    unsigned night_light;
    char display_status[64];
    unsigned popover;
    unsigned volume;
    unsigned muted;
    int audio_available;
    magma_orbit_network net;
    unsigned power_confirm;
    unsigned locked;
    unsigned notify_count;
    orbit_notification notifications[ORBIT_NOTIFY_MAX];
} orbit_settings;
typedef struct {
    char path[MAGMA_FILES_PATH], filter[48], selected[MAGMA_FILES_NAME];
    unsigned list_view, scroll;
} orbit_files_tab;
typedef struct {
    orbit_files_tab tab[6];
    magma_file_entry entry[MAGMA_FILES_MAX];
    uint16_t order[MAGMA_FILES_MAX];
    size_t listed;
    unsigned count, shown;
    int selected, mounted, input, confirm, status_good, preview_state, click_index;
    unsigned text_bytes, lines;
    uint64_t click_at;
    uint16_t line_at[20];
    char home_sub[32];
    char text[MAGMA_FILES_NAME], status[96], preview[MAGMA_FILES_PREVIEW];
} orbit_files;
typedef struct {
    orbit_model model;
    orbit_process jobs[ORBIT_APPS];
    preview_canvas canvas;
    nui_vk *vk;
    nui_context *ui;
    nui_handle root;
    float layout_ms, cpu_history[32];
    uint32_t home_entry_bytes, devtools, focus_mode;
    uint32_t home_room;
    orbit_files files;
    orbit_settings settings;
    char home_entry[ORBIT_NOTE_BYTES + 1], clock_label[8], date_label[40], weekday_label[16];
    int home_editing;
    uint64_t frame_time, shimmer_started;
    uint32_t shimmer_duration;
    nui_particle_burst burst;
    magma_orbit_storage storage;
    int battery_percent;
    const char *data_path;
    magma_ota_snapshot ota;
    int ota_watch_fd, ota_connected;
    uint32_t *image, *previous_pixels, width,height,id,serial,pending,dpi;
    struct npi_damage damage, compose_area;
    enum orbit_mode painted_mode;
    int painted, cursor_x, cursor_y;
    nui_vk_damage_v1 gpu_damage;
    int damage_supported, has_previous, force_full, reference_full;
    bool cursor_delegated;
    int menu, task_services, task_expanded, demo;
    unsigned note_count, note_scroll, note_sequence, note_pending, search_bytes;
    orbit_note notes[ORBIT_NOTES];
    const char *notes_file;
    char note_input[ORBIT_NOTE_BYTES+1], search[96];
    unsigned history_count, history_index, critical, root_online;
    char history[6][96];
    int socket,signal_fd,run,drag,part,divider,input_part,super_from_content,ready_scene;
    float mx,my,down_x,down_y;
    unsigned select_core;
    uint64_t due,frames,telemetry_due;
    magma_orbit_sampler sampler;
    magma_orbit_telemetry telemetry;
    const char *app_path;
    char command[96],response[136];
    unsigned command_bytes;
} orbit_host;
extern const char *const orbit_app_names[ORBIT_APPS];

nui_handle orbit_item(nui_context *,nui_handle, nui_kind,nui_rect,const char *,uint32_t,uint32_t);
nui_handle orbit_base(nui_context **);
int orbit_canvas(orbit_host *);
float orbit_ui_scale(const orbit_host *);
nui_rect orbit_dock_bounds(const orbit_host *);
nui_rect orbit_dock_item(const orbit_host *, unsigned index);
int orbit_dock_hit(const orbit_host *, float x, float y);
void orbit_dock(orbit_host *, nui_context *, nui_handle);
void orbit_dock_icons(orbit_host *);
void orbit_wallpaper_load(orbit_host *);
nui_rect orbit_home_launcher(const orbit_host *);
nui_rect orbit_home_dashboard(const orbit_host *);
nui_rect orbit_home_sidebar_item(const orbit_host *, unsigned index);
nui_rect orbit_home_quick_item(const orbit_host *, unsigned index);
nui_rect orbit_home_list(const orbit_host *);
unsigned orbit_home_rows(const orbit_host *);
void orbit_home(orbit_host *, nui_context *, nui_handle);
void orbit_home_effects(orbit_host *);
void orbit_home_sample(orbit_host *);
int orbit_home_click(orbit_host *, float x, float y, uint32_t action);
void orbit_update_room_init(orbit_host *);
void orbit_update_room_open(orbit_host *);
void orbit_update_room_close(orbit_host *);
int orbit_update_room_event(orbit_host *);
int orbit_update_room_busy(const orbit_host *);
void orbit_update_room(orbit_host *, nui_context *, nui_handle, nui_rect);
void orbit_update_room_effects(orbit_host *, nui_rect);
int orbit_update_room_click(orbit_host *, nui_rect, float x, float y, uint32_t action);
nui_handle orbit_ui_panel(nui_context *, nui_handle, nui_rect, uint32_t fill, uint32_t edge, float radius);
nui_handle orbit_ui_surface(nui_context *, nui_handle, nui_rect, enum nui_crimson_surface, float radius);
void orbit_ui_text(nui_context *, nui_handle, nui_rect, const char *, float font, uint32_t color, uint32_t flags);
int orbit_files_room(unsigned room);
const char *orbit_files_title(unsigned room);
void orbit_files_open(orbit_host *, unsigned room);
void orbit_files_refresh(orbit_host *);
void orbit_files_view(orbit_host *, nui_context *, nui_handle, nui_rect);
void orbit_files_icons(orbit_host *, nui_rect screen);
int orbit_files_click(orbit_host *, float x, float y, uint32_t action);
int orbit_files_text(orbit_host *, const char *, unsigned size);
int orbit_files_key(orbit_host *, uint32_t key);
int orbit_files_wheel(orbit_host *, int32_t delta);
int orbit_files_try_open(orbit_host *, const char *relative);
nui_rect orbit_files_control_rect(const orbit_host *, unsigned id);
nui_rect orbit_files_item_rect(const orbit_host *, unsigned visible);
nui_rect orbit_files_action_rect(const orbit_host *, unsigned index);
nui_rect orbit_files_manage_perm_rect(const orbit_host *);
nui_rect orbit_home_data_item(const orbit_host *);
nui_rect orbit_home_status_item(const orbit_host *, unsigned index);
void orbit_settings_init(orbit_host *);
void orbit_settings_open_system(orbit_host *, const char *focus_path);
void orbit_settings_open_display(orbit_host *);
void orbit_settings_perm_refresh(orbit_host *);
void orbit_settings_system_view(orbit_host *, nui_context *, nui_handle, nui_rect);
void orbit_settings_system_effects(orbit_host *, nui_rect);
int orbit_settings_system_click(orbit_host *, nui_rect, float x, float y, uint32_t action);
void orbit_settings_display_view(orbit_host *, nui_context *, nui_handle, nui_rect);
void orbit_settings_display_effects(orbit_host *, nui_rect);
int orbit_settings_display_click(orbit_host *, nui_rect, float x, float y, uint32_t action);
void orbit_settings_popover_toggle(orbit_host *, unsigned popover);
void orbit_settings_popover_close(orbit_host *);
void orbit_settings_popover_view(orbit_host *, nui_context *, nui_handle);
void orbit_settings_popover_effects(orbit_host *, nui_rect screen);
int orbit_settings_popover_click(orbit_host *, float x, float y, uint32_t action);
void orbit_settings_notify_push(orbit_host *, const char *title, const char *detail, unsigned severity);
void orbit_settings_load_display_prefs(orbit_host *);
nui_rect orbit_settings_sys_tab_rect(const orbit_host *, unsigned tab);
nui_rect orbit_settings_group_rect(const orbit_host *, unsigned index);
nui_rect orbit_settings_perm_toggle_rect(const orbit_host *, unsigned bit_index);
nui_rect orbit_settings_dpi_rect(const orbit_host *, unsigned index);
nui_rect orbit_settings_power_btn_rect(const orbit_host *, unsigned index);
nui_rect orbit_settings_popover_bounds(const orbit_host *);
void orbit_note_add(orbit_host *, const char *, uint32_t);
void orbit_note_active(orbit_host *, unsigned);
float orbit_task_top(const orbit_host *);
void orbit_cursor_paint(orbit_host *);
int orbit_handle(orbit_host *, const struct npi_message *);
int orbit_worker(int socket,int type,const char *app_path);
int orbit_verify_worker(orbit_host *, int slot, pid_t *, int fds[2]);
int orbit_start(orbit_host *,int id);
void orbit_reap(orbit_host *);
int orbit_hold(orbit_host *,int id,int freeze);
int orbit_stop(orbit_host *,int id);
void orbit_command(orbit_host *);
uint64_t orbit_time(void);
uint64_t orbit_cpu_ns(void);
int orbit_step(orbit_host *,uint64_t,int *);
int orbit_verify(orbit_host *,const char *);
int orbit_send_job(orbit_host *,int,const struct npi_message *);
void orbit_notes_load(orbit_host *);
void orbit_notes_sync(orbit_host *);
void orbit_note_fragment(orbit_host *,const struct npi_message *);
void orbit_note_toggle(orbit_host *,unsigned);
int orbit_search_matches(const orbit_host *,const char *);
int orbit_task_row(const orbit_host *,unsigned);
int orbit_proc_read(pid_t,uint64_t *,uint64_t *);
void orbit_process_sample(orbit_host *,uint64_t);
int orbit_receive_job(orbit_host *,int index);
void orbit_pointer(orbit_host *,float x,float y,uint32_t action);
void orbit_key(orbit_host *,uint32_t key,uint32_t mods);
void orbit_destroy(orbit_host *);
#endif
