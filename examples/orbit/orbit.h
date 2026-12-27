#ifndef NOPENIUM_ORBIT_H
#define NOPENIUM_ORBIT_H
#include "model.h"
#include "canvas.h"
#include "nopenos/nopenium.h"
#include "nopenos/orbit.h"
#include <stddef.h>

#define ORBIT_W 512u
#define ORBIT_H 320u
typedef struct {
    pid_t pid;
    int socket, group, cpu;
    enum orbit_life life;
    const uint32_t *pixels;
    uint32_t events;
    char text[32];
    uint64_t deadline;
} orbit_process;
typedef struct {
    orbit_model model;
    orbit_process jobs[ORBIT_APPS];
    preview_canvas canvas;
    nui_vk *vk;
    uint32_t *image, width,height,id,serial,pending;
    int socket,cgroup,run,drag,part,divider,input_part,super_from_content,ready_scene;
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
extern const nui_tokens orbit_palette;

nui_handle orbit_item(nui_context *,nui_handle, nui_kind,nui_rect,const char *,uint32_t,uint32_t);
nui_handle orbit_base(nui_context **);
int orbit_canvas(orbit_host *);
void orbit_cursor_paint(orbit_host *);
int orbit_handle(orbit_host *, const struct npi_message *);
int orbit_worker(int socket,int type,const char *app_path);
int orbit_start(orbit_host *,int id);
void orbit_reap(orbit_host *);
int orbit_hold(orbit_host *,int id,int freeze);
int orbit_stop(orbit_host *,int id);
void orbit_command(orbit_host *);
uint64_t orbit_time(void);
int orbit_step(orbit_host *,uint64_t,int *);
int orbit_verify(orbit_host *,const char *);
int orbit_receive_job(orbit_host *,int index);
void orbit_pointer(orbit_host *,float x,float y,uint32_t action);
void orbit_key(orbit_host *,uint32_t key,uint32_t mods);
void orbit_destroy(orbit_host *);
#endif
