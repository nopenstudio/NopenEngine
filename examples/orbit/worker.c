#define _GNU_SOURCE
#include "orbit.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include "nopenui/script.h"
#include "utf8.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    nui_context *ui;
    nui_vk *vk;
    preview_canvas canvas;
    nui_script *script;
    nui_handle root,input,action,status,notes[3];
    uint32_t serial,events,width,height,surface,rendered_surface;
    uint64_t revision;
    int socket,type,installed;
    void *shared;
    uint32_t pending;
} worker;

#define ORBIT_VK_ARENA_ENV "NOPENIUM_WORKER_VK_ARENA_FD"

/* Lavapipe uses one file as the backing for its private Vulkan allocator.
 * The installed worker imports that file at startup. Other requests keep
 * the kernel's ordinary behavior outside the worker and stay denied inside. */
int memfd_create(const char *name,unsigned flags)
{
    const char *descriptor=getenv(ORBIT_VK_ARENA_ENV);
    if (!descriptor)
        return (int)syscall(SYS_memfd_create,name,flags);
    if (flags==(MFD_CLOEXEC | MFD_ALLOW_SEALING) && !strcmp(name,"allocation fd")) {
        char *end;
        long fd=strtol(descriptor,&end,10);
        if (end!=descriptor && !*end && fd>=3 && fd<=INT_MAX && orbit_worker_arena_valid((int)fd))
            return fcntl((int)fd,F_DUPFD_CLOEXEC,3);
    }
    errno=EPERM;
    return -1;
}

static nui_handle widget(worker *w,nui_kind kind,float x,float y,float width,float height,const char *text,
                         uint32_t typography,uint32_t tone)
{
    nui_handle node=orbit_item(w->ui,w->root,kind,(nui_rect){x,y,width,height},kind==NUI_SWITCH?NULL:text,typography,tone);
    if (node && text && (kind==NUI_BUTTON || kind==NUI_SWITCH))
        nui_set_access_label(w->ui,node,text,(uint32_t)strlen(text));
    return node;
}

static int tree(worker *w,const char *script)
{
    static const char *const subtitles[]={
        "Ev ekranıyla eşzamanlı not ve görev listesi",
        "Kurulu uygulamaları aç",
        "Oturum işlerini işaretle",
        "Magma donanım ölçümlerini görüntüle",
        "Bu Nopenium sahnesinin durumunu denetle"
    };
    w->root=orbit_base(&w->ui);
    if (!w->root || nui_resize(w->ui,ORBIT_W,ORBIT_H,1)!=NUI_OK)
        return 0;
    canvas_scale(&w->canvas,w->ui,1);
    widget(w,NUI_TEXT,26,23,460,40,orbit_app_names[w->type],NUI_DISPLAY,0);
    widget(w,NUI_TEXT,26,66,460,35,subtitles[w->type],NUI_BODY,NUI_TONE_MUTED);
    widget(w,NUI_PANEL,24,115,464,168,NULL,NUI_BODY,NUI_TONE_CARD);
    if (w->type==0) {
        w->input=widget(w,NUI_TEXTBOX,42,130,428,43,NULL,NUI_BODY,NUI_TONE_SURFACE);
        const char *placeholder="Not veya görev yaz…";
        nui_set_placeholder(w->ui,w->input,placeholder,(uint32_t)strlen(placeholder));
        nui_set_access_label(w->ui,w->input,placeholder,(uint32_t)strlen(placeholder));
        w->action=widget(w,NUI_BUTTON,42,184,171,38,"Görev ekle",NUI_BODY,NUI_TONE_SURFACE);
        for (unsigned row=0;row<3;++row)
            w->notes[row]=widget(w,NUI_TEXT,239,180+29*row,222,28,"",NUI_LABEL,NUI_TONE_MUTED);
    } else if (w->type==1) {
        w->installed=access(script,R_OK)==0;
        widget(w,NUI_TEXT,42,131,421,38,w->installed?"Not Defteri · launch.app":"Kurulu paket bulunamadı",NUI_BODY,0);
        if (w->installed)
            w->action=widget(w,NUI_BUTTON,42,180,128,37,"Başlat",NUI_BODY,NUI_TONE_SURFACE);
    } else if (w->type==2) {
        widget(w,NUI_SWITCH,418,131,52,27,"Not başlığı ekle",NUI_BODY,NUI_TONE_SURFACE);
        widget(w,NUI_TEXT,42,128,336,34,"Not başlığı ekle",NUI_BODY,0);
        widget(w,NUI_SWITCH,418,172,52,27,"Sahne kartlarını düzenle",NUI_BODY,NUI_TONE_SURFACE);
        widget(w,NUI_TEXT,42,170,336,34,"Sahne kartlarını düzenle",NUI_BODY,0);
        widget(w,NUI_SWITCH,418,213,52,27,"Donanımı kontrol et",NUI_BODY,NUI_TONE_SURFACE);
        widget(w,NUI_TEXT,42,211,336,34,"Donanımı kontrol et",NUI_BODY,0);
    } else {
        w->action=widget(w,NUI_BUTTON,42,140,198,42,w->type==3?"Ölçümleri yenile":"Sahne durumu",NUI_BODY,NUI_TONE_SURFACE);
    }
    const char *initial=w->type==2?"Seçimler bu sahnede kalır.":"Hazır";
    w->status=widget(w,NUI_TEXT,42,w->type==2?245:227,428,w->type==2?25:37,initial,NUI_LABEL,NUI_TONE_MUTED);
    if (w->type==0) {
        char diagnostic[200]={0};
        nui_status state=nui_script_open(w->ui,&(nui_script_binding){.event=NUI_CLICK,.source=w->action,
                                         .read_text=w->input,.write_text=w->status},script,&w->script,
                                         diagnostic,sizeof(diagnostic));
        if (state!=NUI_OK) {
            fprintf(stderr,"nopenium-orbit: NopenScript load result=%u %s\n",state,diagnostic);
            return 0;
        }
    }
    return w->status!=0;
}

static void note_send(worker *w,const char *text,uint32_t bytes)
{
    for (uint32_t offset=0;offset<bytes;offset+=32) {
        struct npi_message message={.op=ORBIT_NOTE_APPEND,.serial=w->events,.a=bytes,.b=offset};
        uint32_t chunk=bytes-offset>sizeof(message.text)?sizeof(message.text):bytes-offset;
        memcpy(message.text,text+offset,chunk);
        if (npi_send(w->socket,&message,-1)<0)
            return;
    }
}

static void notes_update(worker *w,const struct npi_message *packet)
{
    if (w->type || packet->a>=3)
        return;
    const char *end=memchr(packet->text,0,sizeof(packet->text));
    if (!end || !nui_utf8_line(packet->text,(uint32_t)(end-packet->text)))
        return;
    char label[45]={0};
    if (*packet->text)
        snprintf(label,sizeof(label),"%s %s",packet->b?"✓":"·",packet->text);
    nui_set_text(w->ui,w->notes[packet->a],label,(uint32_t)strlen(label));
}

static void actions(worker *w)
{
    nui_event event;
    while (nui_poll(w->ui,&event)==NUI_OK) {
        if (w->script && event.kind==NUI_FOCUS_IN && event.source==w->input)
            fprintf(stderr,"nopenium-orbit: Notlar input focused\n");
        if (event.kind!=NUI_CLICK || event.source!=w->action)
            continue;
        char text[ORBIT_NOTE_BYTES+1];
        if (w->script) {
            uint32_t written=0;
            if (nui_get_text(w->ui,w->input,text,sizeof(text),&written)!=NUI_OK) {
                const char *limit="Görev en fazla 160 bayt olabilir.";
                nui_set_text(w->ui,w->status,limit,(uint32_t)strlen(limit));
                continue;
            }
            if (nui_script_dispatch(w->script,&event)==NUI_OK) {
                ++w->events;
                if (written) note_send(w,text,written);
                uint32_t size=0;
                if (nui_get_text(w->ui,w->status,text,sizeof(text),&size)==NUI_OK)
                    fprintf(stderr,"nopenium-orbit: NopenScript → Runtime → NopenUI events=%u text=%s\n",w->events,text);
            } else {
                fprintf(stderr,"nopenium-orbit: NopenScript event failed: %s\n",nui_script_error(w->script));
            }
            continue;
        }
        if (w->type==1) {
            if (w->installed)
                npi_send(w->socket,&(struct npi_message){.op=ORBIT_APP_LAUNCH},-1);
            snprintf(text,sizeof(text),"Not Defteri başlatıldı");
        } else if (w->type==3) {
            magma_orbit_sampler sampler={0};
            magma_orbit_telemetry sample;
            magma_orbit_sample(&sampler,&sample);
            snprintf(text,sizeof(text),"%u çekirdek  ·  %u / %u MiB",sample.cores,sample.ram_used_mib,sample.ram_total_mib);
        } else {
            snprintf(text,sizeof(text),"Nopenium · Sahne etkin · PID %ld",(long)getpid());
        }
        nui_set_text(w->ui,w->status,text,(uint32_t)strlen(text));
    }
}

static void input(worker *w,const struct npi_message *packet)
{
    static const uint32_t keys[]={0,NUI_KEY_TAB,NUI_KEY_ENTER,NUI_KEY_SPACE,NUI_KEY_BACKSPACE,NUI_KEY_DELETE,
                                   NUI_KEY_LEFT,NUI_KEY_RIGHT,NUI_KEY_HOME,NUI_KEY_END,NUI_KEY_SELECT_ALL};
    nui_input event={0};
    switch (packet->op) {
    case ORBIT_NOTE_SNAPSHOT: notes_update(w,packet); return;
    case NPI_POINTER:
        if (packet->c<NPI_MOVE || packet->c>NPI_UP || packet->a>=w->width || packet->b>=w->height)
            return;
        event.action=packet->c==NPI_MOVE?NUI_POINTER_MOVE:packet->c==NPI_DOWN?NUI_POINTER_DOWN:NUI_POINTER_UP;
        event.x=(float)packet->a;
        event.y=(float)packet->b;
        break;
    case NPI_KEY:
        if (!packet->a || packet->a>=sizeof(keys)/sizeof(keys[0]))
            return;
        event.action=NUI_KEY_DOWN;
        event.key=keys[packet->a];
        event.modifiers=((packet->b&NPI_SHIFT)?NUI_MOD_SHIFT:0)|((packet->b&NPI_REPEAT)?NUI_MOD_REPEAT:0);
        break;
    case NPI_TEXT: {
        const char *end=memchr(packet->text,0,sizeof(packet->text));
        if (!end)
            return;
        event.action=NUI_TEXT_COMMIT;
        event.text=packet->text;
        event.text_bytes=(uint32_t)(end-packet->text);
        break;
    }
    case NPI_FOCUS: event.action=NUI_WINDOW_BLUR; break;
    default: return;
    }
    if (nui_dispatch(w->ui,&event)==NUI_OK)
        actions(w);
}

static int draw(worker *w)
{
    uint64_t revision=nui_revision(w->ui);
    if (w->pending || (w->serial && revision==w->revision && w->surface==w->rendered_surface))
        return 1;
    const void *pixels=NULL;
    if (!canvas_draw_modern(&w->canvas,w->ui,w->width,w->height,1,1))
        return 0;
    VkResult status=nui_vk_read_shapes_damage_v1(w->vk,w->width,w->height,w->canvas.shapes,w->canvas.shape_count,
                                               VK_FALSE,&pixels,NULL);
    if (status==VK_ERROR_DEVICE_LOST) {
        nui_vk_destroy(w->vk);
        w->vk=NULL;
        if (nui_vk_create_offscreen(VK_TRUE,&w->vk)==VK_SUCCESS)
            status=nui_vk_read_shapes_v1(w->vk,w->width,w->height,w->canvas.shapes,w->canvas.shape_count,&pixels);
    }
    if (status!=VK_SUCCESS) {
        fprintf(stderr,"nopenium-orbit: worker %d Vulkan readback status=%d\n",w->type,status);
        return 0;
    }
    if (w->serial == UINT32_MAX)
        return 0;
    memcpy(w->shared,pixels,(size_t)w->width*w->height*4);
    struct npi_message packet={.op=NPI_FRAME,.id=(uint32_t)w->type,.serial=++w->serial,.a=w->events,.b=w->surface};
    uint32_t bytes=0;
    if (w->events)
        nui_get_text(w->ui,w->status,packet.text,sizeof(packet.text),&bytes);
    int sent=npi_send(w->socket,&packet,-1);
    w->pending = packet.serial;
    w->revision=revision;
    w->rendered_surface=w->surface;
    return sent>0;
}

static unsigned cgroup_limit(const char *group,const char *limit)
{
    char path[128];
    int length=snprintf(path,sizeof(path),"/sys/fs/cgroup%s/%s",group,limit);
    if (length<0 || (size_t)length>=sizeof(path))
        return 0;
    FILE *file=fopen(path,"r");
    if (!file)
        return 0;
    unsigned value=0;
    if (fscanf(file,"%u",&value)!=1)
        value=0;
    fclose(file);
    return value;
}

static void report_worker(void)
{
    char network[48]="", group[64]="";
    ssize_t length=readlink("/proc/self/ns/net",network,sizeof(network)-1);
    if (length>0)
        network[length]=0;
    FILE *file=fopen("/proc/self/cgroup","r");
    if (file) {
        if (fscanf(file,"0::%63s",group)!=1)
            group[0]=0;
        fclose(file);
    }
    fprintf(stderr,"SIPAHI-001 Orbit worker pid=%ld uid=%u gid=%u net=%s seccomp=%d cgroup=%s pids.max=%u memory.max=%u\n",
            (long)getpid(),(unsigned)getuid(),(unsigned)getgid(),network,prctl(PR_GET_SECCOMP,0L,0L,0L,0L),
            group,cgroup_limit(group,"pids.max"),cgroup_limit(group,"memory.max"));
}

static int map_surface(worker *w,const struct npi_message *packet,int fd)
{
    if (packet->op!=NPI_CONFIGURE || packet->id!=(uint32_t)w->type || !packet->serial ||
        packet->serial!=w->surface+1 || !orbit_frame_valid(fd,1,packet->a,packet->b))
        return 0;
    void *map=mmap(NULL,(size_t)packet->a*packet->b*4,PROT_READ | PROT_WRITE,MAP_SHARED,fd,0);
    if (map==MAP_FAILED)
        return 0;
    if (w->shared!=MAP_FAILED)
        munmap(w->shared,(size_t)w->width*w->height*4);
    w->shared=map;
    w->width=packet->a;
    w->height=packet->b;
    w->surface=packet->serial;
    return 1;
}

static int resize_surface(worker *w)
{
    float scale=(float)w->width/ORBIT_W;
    canvas_scale(&w->canvas,w->ui,scale);
    return nui_resize(w->ui,w->width,w->height,scale)==NUI_OK;
}

int orbit_worker(int socket,int type,const char *app_path)
{
    worker w={.socket=socket,.type=type,.shared=MAP_FAILED};
    struct npi_message setup;
    int arena=-1;
    int loaded=npi_receive(socket,&setup,&arena);
    bool backing=loaded>0 && setup.op==NPI_CONFIGURE && setup.id==(uint32_t)type &&
                 !setup.serial && !setup.a && !setup.b && orbit_worker_arena_valid(arena);
    char descriptor[24];
    snprintf(descriptor,sizeof(descriptor),"%d",arena);
    backing=backing && setenv(ORBIT_VK_ARENA_ENV,descriptor,1)==0;
    int buffer=-1;
    loaded=backing?npi_receive(socket,&setup,&buffer):-1;
    bool surface=loaded>0 && map_surface(&w,&setup,buffer);
    if (buffer>=0)
        close(buffer);
    report_worker();
    const char *font=getenv("NOPENIUM_ORBIT_FONT");
    if (!font)
        font="/usr/share/nopenium/DejaVuSans.ttf";
    bool initialized=surface && canvas_open(&w.canvas,font) && tree(&w,app_path) && resize_surface(&w);
    VkResult status=initialized?nui_vk_create_offscreen(VK_TRUE,&w.vk):VK_ERROR_INITIALIZATION_FAILED;
    if (status!=VK_SUCCESS)
        fprintf(stderr,"nopenium-orbit: worker %d startup bitmap=%d ui=%d Vulkan=%d\n",
                type,w.shared!=MAP_FAILED,initialized,status);
    int ok=status==VK_SUCCESS && draw(&w);
    while (ok) {
        struct npi_message packet;
        int fd=-1, result=npi_receive(socket,&packet,&fd);
        if (fd>=0) {
            ok=result>0 && map_surface(&w,&packet,fd) && resize_surface(&w);
            close(fd);
            if (ok)
                ok=draw(&w);
            continue;
        }
        if (result<=0 || packet.op==NPI_CLOSE) {
            ok=result>=0;
            break;
        }
        if (packet.op == NPI_FRAME_DONE) {
            if (!w.pending || packet.id != (uint32_t)type || packet.serial != w.pending) {
                ok = 0;
                break;
            }
            w.pending = 0;
        } else {
            input(&w,&packet);
        }
        ok=draw(&w);
    }
    if (!ok)
        fprintf(stderr,"nopenium-orbit: worker %d failed\n",type);
    nui_script_close(w.script);
    nui_destroy(w.ui);
    canvas_close(&w.canvas);
    nui_vk_destroy(w.vk);
    if (arena>=0)
        close(arena);
    if (w.shared != MAP_FAILED)
        munmap(w.shared,(size_t)w.width*w.height*4);
    close(socket);
    return ok?0:1;
}
