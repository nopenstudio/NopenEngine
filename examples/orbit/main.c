#define _GNU_SOURCE
#include "orbit.h"
#include "utf8.h"
#include "nopenos/orbit_admin.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ASSETS "/usr/share/nopenium"
#define JOB_BYTES (ORBIT_W*ORBIT_H*4)

uint64_t orbit_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    return (uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;
}

uint64_t orbit_cpu_ns(void)
{
    struct timespec clock;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &clock) != 0)
        return 0;
    return (uint64_t)clock.tv_sec * UINT64_C(1000000000) + (uint64_t)clock.tv_nsec;
}

static int worker_control(const orbit_process *process, unsigned command, unsigned value)
{
    orbit_admin_reply reply;
    return orbit_admin_call((orbit_admin_request){.op=command,.ticket=process->worker_uid,.action=value},&reply);
}

int orbit_start(orbit_host *a, int index)
{
    _Static_assert((int)ORBIT_APPS == (int)ORBIT_WORKER_COUNT, "Magma worker catalog");
    if (index < 0 || index >= ORBIT_APPS)
        return 0;
    orbit_process *process = &a->jobs[index];
    if (process->life != ORBIT_OFF)
        return 1;
    uint32_t *snapshot = malloc(JOB_BYTES);
    if (!snapshot)
        return 0;
    int fds[2];
    orbit_admin_reply reply = {0};
    pid_t pid;
    if (a->socket >= 0) {
        if (orbit_admin_launch((unsigned)index,&reply,fds) < 0) {
            free(snapshot);
            return 0;
        }
        pid = (pid_t)reply.action;
    } else if (!orbit_verify_worker(a,index,&pid,fds)) {
        free(snapshot);
        return 0;
    }
    int flags = fcntl(fds[0],F_GETFL);
    const void *shared = MAP_FAILED;
    if (flags >= 0 && fcntl(fds[0],F_SETFL,flags | O_NONBLOCK) == 0 && orbit_frame_valid(fds[1],0,ORBIT_W,ORBIT_H))
        shared = mmap(NULL,JOB_BYTES,PROT_READ,MAP_SHARED,fds[1],0);
    close(fds[1]);
    if (shared == MAP_FAILED) {
        close(fds[0]);
        free(snapshot);
        if (!reply.ticket) {
            kill(pid,SIGKILL);
            while (waitpid(pid,NULL,0) < 0 && errno == EINTR) {}
        } else {
            worker_control(&(orbit_process){.worker_uid=reply.ticket},ORBIT_WORKER_KILL,0);
        }
        return 0;
    }
    *process = (orbit_process){.pid=pid,.socket=fds[0],.group=-1,.cpu=-1,.life=ORBIT_LIVE,
                               .worker_uid=reply.ticket,.shared=shared,.snapshot=snapshot,
                               .surface=1,.width=ORBIT_W,.height=ORBIT_H};
    orbit_open(&a->model,index);
    fprintf(stderr,"nopenium-orbit: child=%ld %s started\n",(long)pid,orbit_app_names[index]);
    return 1;
}

static void open_application(orbit_host *a,int id);

static void resize_worker_surface(orbit_host *a,int index)
{
    orbit_process *p=&a->jobs[index];
    uint32_t units=a->width*16/1024;
    if (units>a->height*16/720)
        units=a->height*16/720;
    if (units>16)
        units=16;
    if (units<8)
        units=8;
    uint32_t width=ORBIT_W*units/16,height=ORBIT_H*units/16;
    if (p->life!=ORBIT_LIVE || !p->pixels || (p->width==width && p->height==height))
        return;
    orbit_admin_reply reply={.action=p->surface+1};
    int fd=-1;
    int status=p->worker_uid ? orbit_admin_resize(p->worker_uid,width,height,&reply,&fd) :
        orbit_worker_surface(p->socket,(unsigned)index,reply.action,width,height,&fd);
    if (status<0) {
        fprintf(stderr,"nopenium-orbit: child=%ld surface resize status=%d\n",(long)p->pid,status);
        return;
    }
    const void *map=MAP_FAILED;
    if (reply.action==p->surface+1 && orbit_frame_valid(fd,0,width,height))
        map=mmap(NULL,(size_t)width*height*4,PROT_READ,MAP_SHARED,fd,0);
    close(fd);
    if (map==MAP_FAILED) {
        orbit_stop(a,index);
        return;
    }
    munmap((void *)p->shared,(size_t)p->width*p->height*4);
    p->shared=map;
    p->surface=reply.action;
    p->width=width;
    p->height=height;
    p->pixels=NULL;
}

int orbit_receive_job(orbit_host *a,int index)
{
    orbit_process *p=&a->jobs[index];
    struct npi_message msg = {0};
    int fd=-1, received=npi_receive(p->socket,&msg,&fd);
    if (received<0 && (errno==EAGAIN || errno==EWOULDBLOCK))
        return 1;
    if (received>0 && index==0 && fd<0 && msg.op==ORBIT_NOTE_APPEND) {
        orbit_note_fragment(a,&msg);
        return 1;
    }
    if (received>0 && index==1 && fd<0 && msg.op==ORBIT_APP_LAUNCH) {
        open_application(a,0);
        return 1;
    }
    if (fd >= 0)
        close(fd);
    if (received <= 0 || fd >= 0 || msg.op != NPI_FRAME || msg.id != (uint32_t)index ||
        !msg.serial || msg.serial != p->frame_serial + 1 || !msg.b || msg.b>p->surface ||
        !p->shared || !p->snapshot) {
        if (p->life != ORBIT_CLOSING)
            fprintf(stderr,"nopenium-orbit: child=%ld frame channel receive=%d op=%u id=%u serial=%u fd=%d\n",
                    (long)p->pid,received,msg.op,msg.id,msg.serial,fd);
        close(p->socket);
        p->socket=-1;
        orbit_stop(a,index);
        return 0;
    }
    /* The writer owns only bounded pixel bytes. Copy once to a renderer-private
       snapshot and acknowledge afterwards so normal writers can reuse the buffer. */
    if (msg.b==p->surface)
        memcpy(p->snapshot,p->shared,(size_t)p->width*p->height*4);
    struct npi_message ack = {.op=NPI_FRAME_DONE,.id=msg.id,.serial=msg.serial};
    if (npi_send(p->socket,&ack,-1) < 0) {
        orbit_stop(a,index);
        return 0;
    }
    p->frame_serial = msg.serial;
    if (msg.b!=p->surface)
        return 1;
    if (!p->pixels) {
        if (p->surface==1)
            fprintf(stderr,"nopenium-orbit: child=%ld %s Vulkan surface ready (private snapshot)\n",
                    (long)p->pid,orbit_app_names[index]);
        else
            fprintf(stderr,"nopenium-orbit: child=%ld %s Vulkan surface resized %ux%u generation=%u\n",
                    (long)p->pid,orbit_app_names[index],p->width,p->height,p->surface);
        if (!index && p->surface==1)
            orbit_notes_sync(a);
    }
    p->pixels = p->snapshot;
    p->events=msg.a;
    memcpy(p->text,msg.text,sizeof(p->text));
    p->text[sizeof(p->text)-1]=0;
    a->model.changed=1;
    resize_worker_surface(a,index);
    return 1;
}

static void release_job(orbit_host *a,int index)
{
    orbit_process *p=&a->jobs[index];
    if (p->socket>=0)
        close(p->socket);
    if (p->shared)
        munmap((void *)p->shared,(size_t)p->width*p->height*4);
    free(p->snapshot);
    *p=(orbit_process){.socket=-1,.group=-1,.cpu=-1};
    orbit_remove(&a->model,index);
    a->drag=-1;
}

static int signal_group(const orbit_process *p,int signal)
{
    if (p->worker_uid)
        return worker_control(p,ORBIT_WORKER_KILL,0);
    if (p->pid<=1 || getpgid(p->pid)!=p->pid) {
        errno=ESRCH;
        return -1;
    }
    return kill(-p->pid,signal);
}

void orbit_reap(orbit_host *a)
{
    for (int i=0;i<ORBIT_APPS;++i) {
        orbit_process *p = &a->jobs[i];
        if (p->worker_uid) {
            struct pollfd channel = {.fd=p->socket,.events=POLLIN};
            if (p->socket < 0 || (poll(&channel,1,0) > 0 && (channel.revents & (POLLHUP | POLLERR))))
                release_job(a,i);
            continue;
        }
        pid_t pid=p->pid;
        siginfo_t event={0};
        /* Keep the process-group leader's PID allocated until all remaining
         * group members have been signalled. */
        if (pid>1 && waitid(P_PID,(id_t)pid,&event,WEXITED|WNOHANG|WNOWAIT)==0 && event.si_pid==pid) {
            signal_group(&a->jobs[i],SIGKILL);
            if (waitpid(pid,NULL,WNOHANG)==pid)
                release_job(a,i);
        }
    }
}

int orbit_hold(orbit_host *a,int index,int freeze)
{
    if (index<0 || index>=ORBIT_APPS)
        return 0;
    orbit_process *p=&a->jobs[index];
    enum orbit_life expected=freeze?ORBIT_LIVE:ORBIT_FROZEN;
    if (p->life!=expected)
        return 0;
    int result = p->worker_uid ? worker_control(p,freeze ? ORBIT_WORKER_FREEZE : ORBIT_WORKER_THAW,0)
                              : magma_orbit_freeze(p->pid,p->group,freeze);
    if (result<0)
        return 0;
    if (result==MAGMA_FREEZE_SIGNAL)
        signal_group(p,freeze?SIGSTOP:SIGCONT);
    p->life=freeze?ORBIT_FROZEN:ORBIT_LIVE;
    if (!freeze)
        resize_worker_surface(a,index);
    fprintf(stderr,"nopenium-orbit: child=%ld %s %s\n",(long)p->pid,orbit_app_names[index],freeze?"frozen":"resumed");
    a->model.changed=1;
    return 1;
}

int orbit_stop(orbit_host *a,int index)
{
    if (index<0 || index>=ORBIT_APPS)
        return 0;
    orbit_process *p=&a->jobs[index];
    if (p->life!=ORBIT_LIVE && p->life!=ORBIT_FROZEN)
        return 0;
    if (p->life==ORBIT_FROZEN && !orbit_hold(a,index,0))
        return 0;
    if (p->socket<0 || npi_send(p->socket,&(struct npi_message){.op=NPI_CLOSE},-1)<0)
        if (signal_group(p,SIGTERM)<0 && magma_orbit_end(p->pid,p->group,0)<0 && errno!=ESRCH)
            return 0;
    p->life=ORBIT_CLOSING;
    fprintf(stderr,"nopenium-orbit: child=%ld %s close requested\n",(long)p->pid,orbit_app_names[index]);
    p->deadline=orbit_time()+1500;
    a->model.changed=1;
    return 1;
}

static int selected(const orbit_host *a)
{
    return a->model.count?a->model.scenes[a->model.selected].left:-1;
}

static void assign_cpu(orbit_host *a,int id,int box)
{
    if (id<0 || a->jobs[id].life==ORBIT_OFF || a->jobs[id].life==ORBIT_CLOSING)
        return;
    int cpus[MAGMA_ORBIT_CORES], next=0;
    uint32_t count=magma_orbit_affinity(0,cpus,MAGMA_ORBIT_CORES);
    if (!count) {
        snprintf(a->response,sizeof(a->response),"Çekirdek ataması kullanılamıyor");
        return;
    }
    if (box>=0) {
        if (box>=(int)count)
            return;
        next=box;
    } else {
        for (unsigned i=0;i<count;++i)
            if (cpus[i]==a->jobs[id].cpu)
                next=(int)((i+1)%count);
    }
    orbit_process *p = &a->jobs[id];
    int status = p->worker_uid ? worker_control(p,ORBIT_WORKER_AFFINITY,(unsigned)cpus[next])
                              : magma_orbit_limit(p->pid,cpus[next]);
    if (status == 0)
        a->jobs[id].cpu=cpus[next];
    else
        snprintf(a->response,sizeof(a->response),"Çekirdek atanamadı");
}

static int system_command(orbit_host *a)
{
    unsigned action=0;
    orbit_admin_reply reply={0};
    if (!strcmp(a->command,"servis durum")) {
        int state=orbit_admin_call((orbit_admin_request){.op=ORBIT_ADMIN_STATUS},&reply);
        a->root_online=state==0;
        if (!state && reply.ticket)
            snprintf(a->response,sizeof(a->response),"Root onayı bekleniyor · nopenctl us onay %u",reply.ticket);
        else
            snprintf(a->response,sizeof(a->response),"Nopenium çalışıyor · root aracı %s",state?"kapalı":"hazır");
    } else if (!strcmp(a->command,"servis durdur nopenium")) {
        action=ORBIT_ADMIN_STOP_GRAPHICS;
    } else if (!strcmp(a->command,"yeniden başlat")) {
        action=ORBIT_ADMIN_REBOOT;
    } else if (!strcmp(a->command,"sistemi kapat")) {
        action=ORBIT_ADMIN_POWEROFF;
    } else if (!strcmp(a->command,"iptal")) {
        a->critical=0;
        orbit_admin_call((orbit_admin_request){.op=ORBIT_ADMIN_CANCEL},&reply);
        snprintf(a->response,sizeof(a->response),"Kritik işlem iptal edildi");
    } else if (!strcmp(a->command,"onayla") && a->critical) {
        int state=orbit_admin_call((orbit_admin_request){.op=ORBIT_ADMIN_REQUEST,.action=a->critical},&reply);
        if (!state) {
            snprintf(a->response,sizeof(a->response),"Root konsolunda 45 sn içinde: nopenctl us onay %u",reply.ticket);
            a->critical=0;
        } else {
            snprintf(a->response,sizeof(a->response),state==-EBUSY?"Bir root isteği zaten bekliyor":"Root aracı erişilemiyor");
        }
    } else {
        return 0;
    }
    if (action) {
        a->critical=action;
        snprintf(a->response,sizeof(a->response),"Kritik işlem: %s · onayla veya iptal",a->command);
    }
    return 1;
}

void orbit_command(orbit_host *a)
{
    int id=selected(a), result=0;
    if (*a->command) {
        memmove(a->history+1,a->history,(sizeof(a->history)/sizeof(a->history[0])-1)*sizeof(a->history[0]));
        snprintf(a->history[0],sizeof(a->history[0]),"%s",a->command);
        if (a->history_count<sizeof(a->history)/sizeof(a->history[0]))
            ++a->history_count;
        a->history_index=0;
    }
    const char *response="Bilinmeyen komut";
    if (system_command(a))
        goto done;
    if (!strcmp(a->command,"ortam durum")) {
        snprintf(a->response,sizeof(a->response),"Nopenium · %u sahne  |  Android / Windows · 0 MB",a->model.count);
        goto done;
    }
    if (!strcmp(a->command,"dondur")) {
        result=orbit_hold(a,id,1);
        response="Donduruldu";
    } else if (!strcmp(a->command,"uyandır")) {
        result=orbit_hold(a,id,0);
        response="Uyandırıldı";
    } else if (!strcmp(a->command,"kapat")) {
        result=orbit_stop(a,id);
        response="Kapatılıyor";
    } else {
        snprintf(a->response,sizeof(a->response),"%s",response);
        goto done;
    }
    snprintf(a->response,sizeof(a->response),"%s",result?response:"Seçili süreç bu işlemi desteklemiyor");
done:
    a->command[0]=0;
    a->command_bytes=0;
    a->model.changed=1;
}

static void switch_view(orbit_host *a,enum orbit_mode mode)
{
    a->drag=-1;
    a->divider=0;
    a->ready_scene=-1;
    if (a->model.mode!=mode) {
        if (mode==ORBIT_SHELL) {
            orbit_admin_reply reply;
            a->root_online=orbit_admin_call((orbit_admin_request){.op=ORBIT_ADMIN_STATUS},&reply)==0;
        }
        a->force_full=1;
        a->menu=0;
    }
    orbit_show(&a->model,mode);
}

static void show_apps(orbit_host *a)
{
    if (a->demo && !a->model.count) {
        for (int i=0;i<ORBIT_APPS;++i)
            orbit_start(a,i);
        a->model.selected=a->model.count/2;
        a->model.center=(float)a->model.selected;
    }
    switch_view(a,ORBIT_DECK);
}

static void dive(orbit_host *a)
{
    if (!a->model.count)
        return;
    orbit_scene *scene=&a->model.scenes[a->model.selected];
    orbit_hold(a,scene->left,0);
    orbit_hold(a,scene->right,0);
    a->model.velocity=0;
    switch_view(a,ORBIT_CONTENT);
}

int orbit_send_job(orbit_host *a,int id,const struct npi_message *msg)
{
    if (id<0 || id>=ORBIT_APPS || a->jobs[id].life!=ORBIT_LIVE || a->jobs[id].socket<0)
        return 0;
    struct pollfd fd={.fd=a->jobs[id].socket,.events=POLLOUT};
    return poll(&fd,1,0)>0 && (fd.revents&POLLOUT) && npi_send(fd.fd,msg,-1)>0;
}

static int active_job(const orbit_host *a)
{
    if (!a->model.count)
        return -1;
    const orbit_scene *s=&a->model.scenes[a->model.selected];
    return a->input_part && s->right>=0?s->right:s->left;
}

void orbit_key(orbit_host *a,uint32_t key,uint32_t mods)
{
    orbit_model *m=&a->model;
    if (key == NPI_F12) {
        a->devtools ^= 1u;
        m->changed = 1;
        return;
    }
    if (m->mode == ORBIT_COCKPIT && a->settings.locked) {
        if (key == NPI_ENTER) {
            a->settings.locked = 0;
            m->changed = 1;
        }
        return;
    }
    if (m->mode == ORBIT_COCKPIT && a->settings.popover && key == NPI_ESCAPE) {
        orbit_settings_popover_close(a);
        return;
    }
    if (m->mode == ORBIT_COCKPIT && orbit_files_room(a->home_room) && orbit_files_key(a, key))
        return;
    if (m->mode == ORBIT_COCKPIT && a->home_room && key == NPI_ESCAPE) {
        a->home_room = 0;
        m->changed = 1;
        return;
    }
    if (m->mode == ORBIT_COCKPIT && a->home_editing) {
        if (key == NPI_ENTER) {
            orbit_note_add(a, a->home_entry, a->home_entry_bytes);
            a->home_entry_bytes = 0;
            a->home_entry[0] = 0;
            a->shimmer_duration = 0;
            a->home_editing = 0;
        } else if (key == NPI_BACKSPACE) {
            a->home_entry_bytes = nui_utf8_previous(a->home_entry, a->home_entry_bytes);
            a->home_entry[a->home_entry_bytes] = 0;
        } else if (key == NPI_ESCAPE) {
            a->home_editing = 0;
            a->shimmer_duration = 0;
        } else {
            return;
        }
        m->changed = 1;
        return;
    }
    if (key==NPI_SUPER_DOWN) {
        a->super_from_content=m->mode==ORBIT_CONTENT;
        if (m->mode==ORBIT_COCKPIT)
            show_apps(a);
        else if (m->mode==ORBIT_CONTENT)
            switch_view(a,ORBIT_DECK);
    } else if (key==NPI_SUPER_UP) {
        if (m->mode==ORBIT_DECK)
            dive(a);
        a->super_from_content=0;
    } else if ((key==NPI_Q || key==NPI_E) && (mods&NPI_MOD_SUPER)) {
        int direction=key==NPI_Q?-1:1;
        if (mods&NPI_SHIFT) {
            int next=(int)m->selected+direction;
            if (next>=0 && next<(int)m->count &&
                orbit_merge(m,m->selected,(unsigned)next,direction<0) && a->super_from_content)
                dive(a);
        } else if (m->mode==ORBIT_DECK) {
            m->velocity=m->edge=0;
            orbit_select(m,direction);
        }
    } else if (key==NPI_F1 || (key==NPI_TAB && (m->mode==ORBIT_COCKPIT || m->mode==ORBIT_DECK))) {
        if (m->mode==ORBIT_COCKPIT)
            show_apps(a);
        else if (m->mode==ORBIT_DECK)
            dive(a);
        else
            switch_view(a,m->count?ORBIT_DECK:ORBIT_COCKPIT);
    } else if (key==NPI_ESCAPE && a->menu) {
        a->menu=0;
        m->changed=1;
    } else if (key==NPI_ESCAPE) {
        switch_view(a,m->mode==ORBIT_CONTENT?ORBIT_DECK:m->mode==ORBIT_SHELL?m->resume:ORBIT_COCKPIT);
    } else if (m->mode==ORBIT_SHELL) {
        if (key==NPI_ENTER)
            orbit_command(a);
        if (key==NPI_HOME && a->history_index<a->history_count) {
            a->command_bytes=(unsigned)snprintf(a->command,sizeof(a->command),"%s",a->history[a->history_index++]);
            m->changed=1;
        }
        if (key==NPI_BACKSPACE) {
            a->command_bytes=nui_utf8_previous(a->command,a->command_bytes);
            a->command[a->command_bytes]=0;
            m->changed=1;
        }
    } else if (m->mode==ORBIT_TASKS && key==NPI_BACKSPACE) {
        a->search_bytes=nui_utf8_previous(a->search,a->search_bytes);
        a->search[a->search_bytes]=0;
        m->changed=1;
    } else if (m->mode==ORBIT_CONTENT) {
        orbit_send_job(a,active_job(a),&(struct npi_message){.op=NPI_KEY,.a=key,.b=mods});
    } else if (key==NPI_ENTER && m->mode==ORBIT_DECK) {
        dive(a);
    }
}

static int dock_pointer(orbit_host *a,float x,float y)
{
    if (a->model.mode == ORBIT_CONTENT)
        return 0;
    const int section = orbit_dock_hit(a, x, y);
    switch (section) {
    case 0: switch_view(a,ORBIT_COCKPIT); break;
    case 1: case 5: show_apps(a); break;
    case 2: case 3:
        a->model.realm=section==2?2:1;
        switch_view(a,ORBIT_REALM);
        a->model.changed=1;
        break;
    case 4:
        if (a->model.mode!=ORBIT_SHELL)
            a->model.resume=a->model.mode;
        switch_view(a,ORBIT_SHELL);
        break;
    default: return 0;
    }
    return 1;
}

static void open_application(orbit_host *a,int id)
{
    if (!orbit_start(a,id))
        return;
    for (unsigned i=0;i<a->model.count;++i)
        if (a->model.scenes[i].left==id || a->model.scenes[i].right==id) {
            a->model.selected=i;
            a->input_part=a->model.scenes[i].right==id;
            dive(a);
            return;
        }
}

static int menu_pointer(orbit_host *a,float x,float y,uint32_t action)
{
    if (a->model.mode!=ORBIT_DECK)
        return 0;
    if (x>=28 && x<=211 && y>=24 && y<=70) {
        if (action==NPI_UP) {
            a->menu=!a->menu;
            a->model.changed=1;
        }
        return 1;
    }
    if (!a->menu)
        return 0;
    if (action==NPI_UP) {
        a->menu=0;
        a->model.changed=1;
        if (x>=28 && x<=298 && y>=87 && y<234) {
            unsigned item=(unsigned)((y-87)/49);
            if (item==2) {
                switch_view(a,ORBIT_TASKS);
                orbit_process_sample(a,orbit_time());
            } else {
                open_application(a,item==0?1:0);
            }
        }
    }
    return 1;
}

static void task_pointer(orbit_host *a,float x,float y)
{
    float top=orbit_task_top(a),width=a->width-72;
    if (y>=top-46 && y<top-7 && x>=36 && x<330) {
        a->task_services=x>=170;
        a->task_expanded=-1;
        a->model.changed=1;
        return;
    }
    if (a->task_services || y<top || x<36 || x>a->width-36)
        return;
    for (unsigned row=0;row<ORBIT_APPS;++row) {
        int id=orbit_task_row(a,row);
        if (id<0)
            return;
        if (y>=top && y<top+48) {
            float position=(x-36)/width;
            if (position>=.88f) orbit_stop(a,id);
            else if (position>=.73f) orbit_hold(a,id,a->jobs[id].life!=ORBIT_FROZEN);
            else if (position>=.57f) assign_cpu(a,id,-1);
            else a->task_expanded=a->task_expanded==id?-1:id;
            return;
        }
        top+=53+(id==a->task_expanded?39:0);
    }
}

static void deck_pointer(orbit_host *a,float x,float y,uint32_t action)
{
    orbit_model *m=&a->model;
    int at=orbit_hit(m,x,y,a->width,a->height);
    if (action==NPI_MOVE) {
        orbit_pointer_edge(m,a->drag<0?x/a->width:.5f);
        return;
    }
    if (action==NPI_DOWN) {
        a->drag=at;
        a->down_x=x;
        a->down_y=y;
        if (at>=0) {
            float u,v;
            orbit_map(orbit_geometry(m,(unsigned)at,a->width,a->height),x,y,&u,&v);
            a->part=m->scenes[at].right>=0 && u>=m->scenes[at].ratio;
            orbit_pointer_edge(m,.5f);
        }
        return;
    }
    if (action==NPI_MIDDLE) {
        if (at>=0)
            orbit_stop(a,m->scenes[at].left);
        return;
    }
    if (action!=NPI_UP)
        return;
    int from=a->drag;
    a->drag=-1;
    if (from>=0 && from<(int)m->count) {
        orbit_scene *s=&m->scenes[from];
        int id=a->part?s->right:s->left;
        float dy=y-a->down_y, dx=x-a->down_x;
        if (m->scenes[from].right>=0 && at<0 && fabsf(dx)>55)
            orbit_detach(m,(unsigned)from,a->part);
        else if (dy>55 && fabsf(dy)>fabsf(dx))
            orbit_hold(a,id,1);
        else if (dy< -55 && fabsf(dy)>fabsf(dx))
            orbit_stop(a,id);
        else if (at>=0 && from!=at && fabsf(dx)>23) {
            float u,v;
            orbit_map(orbit_geometry(m,(unsigned)at,a->width,a->height),x,y,&u,&v);
            if ((u>=.4f && u<=.6f) || !orbit_merge(m,(unsigned)at,(unsigned)from,u<.4f))
                orbit_reorder(m,(unsigned)from,(unsigned)at);
        } else if (at==from && hypotf(dx,dy)<20) {
            m->selected=(unsigned)from;
            a->input_part=a->part;
            dive(a);
        }
    } else if (y>=a->height*.68f && y<=a->height*.68f+48) {
        float delta=x-a->width*.5f;
        int id=selected(a);
        if (delta>=-130 && delta< -10 && id>=0)
            orbit_hold(a,id,a->jobs[id].life!=ORBIT_FROZEN);
        else if (delta>=-10 && delta<120)
            assign_cpu(a,id,-1);
        else if (delta>=120 && delta<222)
            orbit_stop(a,id);
    }
}

static void content_pointer(orbit_host *a,float x,float y,uint32_t action)
{
    orbit_scene *s=&a->model.scenes[a->model.selected];
    if (s->right>=0) {
        if (action==NPI_DOWN && fabsf(x-a->width*s->ratio)<12)
            a->divider=1;
        if (a->divider) {
            orbit_ratio(&a->model,x/a->width);
            if (action==NPI_UP)
                a->divider=0;
            return;
        }
        if (action==NPI_DOWN) {
            int prev=active_job(a);
            a->input_part=x/a->width>=s->ratio;
            if (prev!=active_job(a))
                orbit_send_job(a,prev,&(struct npi_message){.op=NPI_FOCUS});
        }
        float fraction=x/a->width;
        x=a->width*(a->input_part?(fraction-s->ratio)/(1-s->ratio):fraction/s->ratio);
    }
    int active=active_job(a);
    if (active<0 || !a->jobs[active].pixels)
        return;
    uint32_t width=a->jobs[active].width,height=a->jobs[active].height;
    uint32_t px=(uint32_t)fminf(width-1,fmaxf(0,x/a->width*width));
    uint32_t py=(uint32_t)fminf(height-1,fmaxf(0,y/a->height*height));
    orbit_send_job(a,active,&(struct npi_message){.op=NPI_POINTER,.a=px,.b=py,.c=action});
}

void orbit_pointer(orbit_host *a,float x,float y,uint32_t action)
{
    if (action != NPI_MOVE || ((!a->cursor_delegated || a->model.mode == ORBIT_DECK) &&
                               (a->mx != x || a->my != y)))
        a->model.changed = 1;
    a->mx=x;
    a->my=y;
    if (a->model.mode!=ORBIT_CONTENT && action==NPI_DOWN && orbit_dock_hit(a,x,y)>=0)
        return;
    if (a->model.mode==ORBIT_CONTENT && a->model.count && a->model.depth==0) {
        content_pointer(a,x,y,action);
    } else if (action==NPI_UP && a->drag<0 && dock_pointer(a,x,y)) {
        return;
    } else if (menu_pointer(a,x,y,action)) {
        return;
    } else if (a->model.mode==ORBIT_DECK) {
        deck_pointer(a,x,y,action);
    } else if (a->model.mode==ORBIT_TASKS && action==NPI_UP) {
        task_pointer(a,x,y);
    } else if (a->model.mode==ORBIT_COCKPIT) {
        orbit_home_click(a, x, y, action);
    }
}

int orbit_handle(orbit_host *a,const struct npi_message *msg)
{
    if (msg->op==NPI_CONFIGURE) {
        if (!msg->id || !msg->serial || msg->a<640 || msg->b<480 || msg->a>NPI_MAX_W || msg->b>NPI_MAX_H)
            return 0;
        if (a->id && (msg->id!=a->id || msg->serial<=a->serial))
            return 0;
        void *image=realloc(a->image,(size_t)msg->a*msg->b*4);
        if (!image)
            return 0;
        a->image=image;
        image=realloc(a->previous_pixels,(size_t)msg->a*msg->b*4);
        if (!image)
            return 0;
        a->previous_pixels=image;
        a->has_previous=0;
        a->painted=0;
        a->damage_supported=!memcmp(msg->text,"damage-v1",sizeof("damage-v1"));
        a->id=msg->id;
        a->serial=msg->serial;
        a->width=msg->a;
        a->height=msg->b;
        a->dpi = msg->c == 1250 || msg->c == 1500 ? msg->c : 1000;
        if (msg->serial == 1)
            orbit_settings_load_display_prefs(a);
#ifdef NPI_CURSOR_FEATURE
        a->cursor_delegated = a->socket >= 0 &&
            !memcmp(msg->text + sizeof("damage-v1"), NPI_CURSOR_FEATURE, sizeof(NPI_CURSOR_FEATURE));
        if (a->cursor_delegated && npi_send(a->socket, &(struct npi_message){
                .op = NPI_CURSOR_DELEGATE, .id = a->id, .serial = a->serial
            }, -1) < 0)
            return 0;
#endif
        a->pending=0;
        a->model.changed=1;
        for (int i=0;i<ORBIT_APPS;++i)
            resize_worker_surface(a,i);
        fprintf(stderr,"nopenium-orbit: surface=%u %ux%u scale=%u.%02u\n",
                a->id,a->width,a->height,a->dpi/1000,(a->dpi%1000)/10);
        return 1;
    }
    if (!a->id || msg->id!=a->id || msg->serial!=a->serial)
        return 1;
    switch (msg->op) {
    case NPI_CLOSED: a->run=0; break;
    case NPI_FRAME_DONE:
        if (a->pending==msg->a)
            a->pending=0;
        break;
    case NPI_POINTER:
        orbit_pointer(a,(float)msg->a,(float)msg->b,msg->c);
        break;
    case NPI_KEY: orbit_key(a,msg->a,msg->b); break;
    case NPI_WHEEL:
        if (a->model.mode==ORBIT_DECK && msg->a) {
            a->model.edge=a->model.velocity=0;
            orbit_select(&a->model,(int32_t)msg->a>0?-1:1);
        } else if (a->model.mode==ORBIT_COCKPIT && orbit_files_room(a->home_room) && msg->a) {
            orbit_files_wheel(a, (int32_t)msg->a);
        } else if (a->model.mode==ORBIT_COCKPIT && !a->home_room && msg->a) {
            unsigned rows = orbit_home_rows(a);
            if ((int32_t)msg->a<0 && a->note_scroll+rows<a->note_count)
                ++a->note_scroll;
            else if ((int32_t)msg->a>0 && a->note_scroll)
                --a->note_scroll;
            a->model.changed=1;
        }
        break;
    case NPI_FOCUS:
        if (!msg->a) {
            a->drag=-1;
            orbit_pointer_edge(&a->model,.5f);
            orbit_send_job(a,active_job(a),msg);
        }
        break;
    case NPI_TEXT: {
        const char *end=memchr(msg->text,0,sizeof(msg->text));
        uint32_t size=end?(uint32_t)(end-msg->text):0;
        if (!size || !nui_utf8_line(msg->text,size))
            break;
        if (a->model.mode==ORBIT_SHELL && a->command_bytes+size<sizeof(a->command)) {
            memcpy(a->command+a->command_bytes,msg->text,size+1);
            a->command_bytes+=size;
            a->model.changed=1;
        } else if (a->model.mode == ORBIT_COCKPIT && orbit_files_room(a->home_room) &&
                   orbit_files_text(a, msg->text, size)) {
            break;
        } else if (a->model.mode == ORBIT_COCKPIT && a->home_editing &&
                   a->home_entry_bytes + size <= ORBIT_NOTE_BYTES) {
            memcpy(a->home_entry + a->home_entry_bytes, msg->text, size + 1);
            a->home_entry_bytes += size;
            a->model.changed = 1;
        } else if (a->model.mode==ORBIT_TASKS && a->search_bytes+size<sizeof(a->search)) {
            memcpy(a->search+a->search_bytes,msg->text,size+1);
            a->search_bytes+=size;
            a->model.changed=1;
        } else if (a->model.mode==ORBIT_CONTENT) {
            orbit_send_job(a,active_job(a),msg);
        }
        break;
    }
    default: break;
    }
    return 1;
}

static struct npi_damage composed_damage(orbit_host *a,int full)
{
    if (!a->has_previous || full) {
        a->has_previous=1;
        memcpy(a->previous_pixels,a->image,(size_t)a->width*a->height*4);
        return (struct npi_damage){0,0,a->width,a->height};
    }
    uint32_t left=a->width, right=0, top=a->height, bottom=0;
    struct npi_damage area=a->compose_area;
    for (uint32_t y=area.y;y<area.y+area.height;++y) {
        size_t offset=(size_t)y*a->width;
        if (!memcmp(a->image+offset+area.x,a->previous_pixels+offset+area.x,4u*area.width))
            continue;
        if (y<top) top=y;
        bottom=y+1;
        for (uint32_t x=area.x;x<area.x+area.width;++x)
            if (a->image[offset+x]!=a->previous_pixels[offset+x]) {
                if (x<left) left=x;
                if (x>=right) right=x+1;
            }
        memcpy(a->previous_pixels+offset+area.x,a->image+offset+area.x,4u*area.width);
    }
    return right?(struct npi_damage){left,top,right-left,bottom-top}:(struct npi_damage){0};
}

int orbit_step(orbit_host *a,uint64_t now,int *motion)
{
    a->frame_time = now;
    if (a->model.mode == ORBIT_COCKPIT && a->shimmer_duration) {
        if (now >= a->shimmer_started + a->shimmer_duration)
            a->shimmer_duration = 0;
        a->model.changed = 1;
    }
    int burst = a->model.mode == ORBIT_COCKPIT && a->burst.duration;
    if (burst) {
        if (now >= a->burst.started + a->burst.duration)
            a->burst.duration = 0;
        a->model.changed = 1;
    }
    if (a->telemetry_due && now>=a->telemetry_due &&
        (a->model.mode==ORBIT_COCKPIT || a->model.mode==ORBIT_TASKS)) {
        magma_orbit_telemetry next;
        magma_orbit_sample(&a->sampler,&next);
        if (memcmp(&next,&a->telemetry,sizeof(next))) {
            a->telemetry=next;
            if (a->model.mode!=ORBIT_COCKPIT || !a->home_room)
                a->model.changed=1;
        }
        if (a->model.mode==ORBIT_TASKS) {
            orbit_process_sample(a,now);
            a->model.changed=1;
        }
        if (a->model.mode == ORBIT_COCKPIT)
            orbit_home_sample(a);
        a->telemetry_due=now+1000;
    }
    *motion=orbit_tick(&a->model,now);
    if (!a->image || !a->model.changed || a->pending || now<a->due)
        return 1;
    a->model.changed=0;
    a->force_full|=*motion;
    if (!orbit_canvas(a)) {
        fprintf(stderr,"nopenium-orbit: Vulkan frame failed\n");
        return 0;
    }
    a->damage=composed_damage(a,a->force_full);
    a->force_full=0;
    if (!a->damage.width) {
        --a->frames;
        return 1;
    }
    if (a->socket>=0) {
        int fd=npi_frame_file(a->image,a->width,a->height);
        if (fd<0)
            return 0;
        struct npi_message frame={.op=NPI_FRAME,.id=a->id,.serial=a->serial};
        if (a->damage_supported && (a->damage.width!=a->width || a->damage.height!=a->height)) {
            frame.op=NPI_FRAME_DAMAGE;
            frame.a=a->damage.x|(a->damage.y<<16);
            frame.b=a->damage.width|(a->damage.height<<16);
        }
        int sent=npi_send(a->socket,&frame,fd);
        close(fd);
        if (sent<0)
            return 0;
        a->pending=a->serial;
    }
    if (a->model.mode==ORBIT_CONTENT && !a->model.depth) {
        int id=selected(a);
        if (id>=0 && a->ready_scene!=id && a->jobs[id].pixels) {
            a->ready_scene=id;
            fprintf(stderr,"nopenium-orbit: fullscreen %s ready\n",orbit_app_names[id]);
        }
    }
    a->due=now+16;
    return 1;
}

static int loop(orbit_host *a)
{
    if (npi_send(a->socket,&(struct npi_message){.op=NPI_CREATE},-1)<0)
        return 0;
    while (a->run) {
        uint64_t now=orbit_time();
        orbit_reap(a);
        struct pollfd watch[3+ORBIT_APPS] = {
            {.fd=a->socket,.events=POLLIN}, {.fd=a->signal_fd,.events=POLLIN}
        };
        uint64_t next=0;
        if (a->model.mode==ORBIT_COCKPIT || a->model.mode==ORBIT_TASKS)
            next=a->telemetry_due;
        for (unsigned i=0;i<ORBIT_APPS;++i) {
            orbit_process *p=&a->jobs[i];
            watch[i+2]=(struct pollfd){.fd=p->socket,.events=POLLIN};
            if (p->life==ORBIT_CLOSING) {
                if (now>=p->deadline) {
                    if (signal_group(p,SIGKILL)<0 && !p->worker_uid) kill(p->pid,SIGKILL);
                    p->deadline=now+200;
                }
                if (!next || next>now+100)
                    next=now+100;
            }
        }
        watch[2+ORBIT_APPS]=(struct pollfd){.fd=a->ota_watch_fd,.events=POLLIN};
        int motion=0;
        if (!orbit_step(a,now,&motion))
            return 0;
        if (next && next<=now)
            next=a->telemetry_due;
        if ((motion || (a->model.mode == ORBIT_COCKPIT && (a->burst.duration || a->shimmer_duration)) || a->model.changed) && !a->pending && a->image) {
            uint64_t frame=a->due>now?a->due:now+16;
            if (!next || next>frame)
                next=frame;
        }
        int timeout=next?(next>now?(int)(next-now):0):-1;
        int ready=poll(watch,3+ORBIT_APPS,timeout);
        if (ready<0 && errno!=EINTR)
            return 0;
        if (ready<=0)
            continue;
        if (watch[1].revents)
            return 1;
        if (watch[0].revents) {
            struct npi_message msg;
            int fd=-1, result=npi_receive(a->socket,&msg,&fd);
            if (fd>=0) {
                close(fd);
                return 0;
            }
            if (result<=0)
                return result==0;
            if (!orbit_handle(a,&msg))
                return 0;
        }
        for (unsigned i=0;i<ORBIT_APPS;++i)
            if (watch[i+2].revents)
                orbit_receive_job(a,(int)i);
        if (watch[2+ORBIT_APPS].revents)
            orbit_update_room_event(a);
    }
    return 1;
}

void orbit_destroy(orbit_host *a)
{
    orbit_update_room_close(a);
    for (int i=0;i<ORBIT_APPS;++i)
        orbit_stop(a,i);
    uint64_t end=orbit_time()+1500;
    int live;
    do {
        orbit_reap(a);
        live=0;
        for (int i=0;i<ORBIT_APPS;++i)
            live|=a->jobs[i].pid>0;
        if (live)
            poll(NULL,0,10);
    } while (live && orbit_time()<end);
    for (int i=0;i<ORBIT_APPS;++i)
        if (a->jobs[i].pid>0) {
            orbit_process *p = &a->jobs[i];
            if (signal_group(p,SIGKILL)<0 && !p->worker_uid)
                kill(p->pid,SIGKILL);
            if (!p->worker_uid)
                while (waitpid(p->pid,NULL,0)<0 && errno==EINTR) {}
            release_job(a,i);
        }
    nui_destroy(a->ui);
    canvas_close(&a->canvas);
    nui_vk_destroy(a->vk);
    free(a->image);
    free(a->previous_pixels);
    if (a->socket>=0)
        close(a->socket);
    if (a->signal_fd >= 0)
        close(a->signal_fd);
}

static int integer(const char *text,int min,int max)
{
    char *end;
    errno=0;
    long value=strtol(text,&end,10);
    return errno || *end || end==text || value<min || value>max?-1:(int)value;
}

int main(int argc,char **argv)
{
    if (argc==5 && !strcmp(argv[1],"--worker")) {
        int fd=integer(argv[2],3,INT_MAX), index=integer(argv[3],0,ORBIT_APPS-1);
        return fd<0 || index<0?2:orbit_worker(fd,index,argv[4]);
    }
    int verify=argc==4 && !strcmp(argv[1],"--verify");
    int socket=argc==3 && !strcmp(argv[2],"shell")?integer(argv[1],3,INT_MAX):-1;
    if (!verify && socket<0)
        return 2;
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &signals, NULL) != 0)
        return 1;
    int signal_fd = signalfd(-1, &signals, SFD_CLOEXEC | SFD_NONBLOCK);
    if (signal_fd < 0)
        return 1;
    if (socket>=0)
        fcntl(socket,F_SETFD,FD_CLOEXEC);
    orbit_host a={.socket=socket,.signal_fd=signal_fd,.ota_watch_fd=-1,.run=1,.drag=-1,.width=NPI_DEFAULT_W,.height=NPI_DEFAULT_H,.mx=NPI_DEFAULT_W/2,.my=NPI_DEFAULT_H/2,
                  .app_path=verify?argv[3]:ASSETS "/launch.app",.task_expanded=-1};
    orbit_update_room_init(&a);
    orbit_settings_init(&a);
    a.data_path = getenv("NOPENIUM_DATA_PATH");
    a.devtools = getenv("NOPENUI_DEVTOOLS") != NULL;
    a.canvas.pil_tasarrufu = getenv("NOPENUI_PIL_TASARRUFU") != NULL;
    a.notes_file=getenv("NOPENIUM_NOTES_FILE");
    if (!verify && !a.notes_file)
        a.notes_file="/run/nopenium/user-2100/notes.tsv";
    orbit_notes_load(&a);
    for (int i=0;i<ORBIT_APPS;++i)
        a.jobs[i]=(orbit_process){.socket=-1,.group=-1,.cpu=-1};
    const char *font=getenv("NOPENIUM_ORBIT_FONT");
    if (!font)
        font=ASSETS "/DejaVuSans.ttf";
    orbit_init(&a.model);
    a.model.tick=orbit_time();
    magma_orbit_sample(&a.sampler,&a.telemetry);
    orbit_home_sample(&a);
    a.telemetry_due=a.model.tick+1000;
    VkResult vk=VK_ERROR_INITIALIZATION_FAILED;
    if (canvas_open(&a.canvas,font)) {
        const char *bold = getenv("NOPENIUM_ORBIT_BOLD_FONT");
        if (!bold)
            bold = ASSETS "/DejaVuSans-Bold.ttf";
        canvas_bold_font(&a.canvas, bold);
        vk=nui_vk_create_offscreen(VK_TRUE,&a.vk);
    }
    if (vk == VK_SUCCESS)
        vk = canvas_msdf(&a.canvas, a.vk);
    int ok=vk==VK_SUCCESS;
    if (ok) {
        orbit_wallpaper_load(&a);
        const VkPhysicalDeviceProperties *device=nui_vk_device(a.vk);
        char network[48]="";
        ssize_t length=readlink("/proc/self/ns/net",network,sizeof(network)-1);
        if (length>0)
            network[length]=0;
        fprintf(stderr,"nopenium-orbit: uid=%u Vulkan=%s type=%u net=%s\n",
                (unsigned)geteuid(),device->deviceName,device->deviceType,network);
        ok=verify?orbit_verify(&a,argv[2]):loop(&a);
    } else {
        fprintf(stderr,"nopenium-orbit: font/Vulkan initialization %d\n",vk);
    }
    orbit_destroy(&a);
    return ok?0:1;
}
