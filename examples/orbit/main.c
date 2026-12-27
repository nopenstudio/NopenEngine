#define _GNU_SOURCE
#include "orbit.h"
#include "utf8.h"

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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ASSETS "/usr/share/nopenium"
#define JOB_BYTES (ORBIT_W*ORBIT_H*4)
static volatile sig_atomic_t stop_requested;
static void request_stop(int signal) { (void)signal; stop_requested=1; }

uint64_t orbit_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    return (uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;
}

static void group_name(char name[32],pid_t pid)
{
    snprintf(name,32,"orbit-%ld",(long)pid);
}

static int attach_group(int parent,pid_t pid)
{
    if (parent<0)
        return -1;
    char name[32], value[32];
    group_name(name,pid);
    if (mkdirat(parent,name,0700)<0)
        return -1;
    int group=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    int member=group<0?-1:openat(group,"cgroup.procs",O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
    int count=snprintf(value,sizeof(value),"%ld\n",(long)pid);
    int ok=member>=0 && write(member,value,(size_t)count)==count;
    if (member>=0)
        close(member);
    if (!ok) {
        if (group>=0)
            close(group);
        unlinkat(parent,name,AT_REMOVEDIR);
        return -1;
    }
    return group;
}

int orbit_start(orbit_host *a,int index)
{
    orbit_process *p=&a->jobs[index];
    if (p->life!=ORBIT_OFF)
        return 1;
    int peers[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,peers)<0)
        return 0;
    char socket_arg[16],type_arg[16];
    snprintf(socket_arg,sizeof(socket_arg),"%d",peers[1]);
    snprintf(type_arg,sizeof(type_arg),"%d",index);
    pid_t owner=getpid();
    pid_t pid=fork();
    if (!pid) {
        close(peers[0]);
        if (prctl(PR_SET_PDEATHSIG,SIGKILL)==0 && getppid()==owner && fcntl(peers[1],F_SETFD,0)==0)
            execl("/proc/self/exe","nopenium-orbit","--worker",socket_arg,type_arg,a->app_path,(char *)NULL);
        _exit(127);
    }
    close(peers[1]);
    if (pid<0) {
        close(peers[0]);
        return 0;
    }
    int flags=fcntl(peers[0],F_GETFL);
    if (flags<0 || fcntl(peers[0],F_SETFL,flags|O_NONBLOCK)<0) {
        close(peers[0]);
        kill(pid,SIGKILL);
        while (waitpid(pid,NULL,0)<0 && errno==EINTR) {}
        return 0;
    }
    *p=(orbit_process){.pid=pid,.socket=peers[0],.group=attach_group(a->cgroup,pid),.cpu=-1,.life=ORBIT_LIVE};
    orbit_open(&a->model,index);
    fprintf(stderr,"nopenium-orbit: child=%ld %s started\n",(long)pid,orbit_app_names[index]);
    return 1;
}

int orbit_receive_job(orbit_host *a,int index)
{
    orbit_process *p=&a->jobs[index];
    struct npi_message msg;
    int fd=-1, received=npi_receive(p->socket,&msg,&fd);
    if (received<0 && (errno==EAGAIN || errno==EWOULDBLOCK))
        return 1;
    static const int want=F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL;
    struct stat st;
    int seals=fd<0?-1:fcntl(fd,F_GET_SEALS);
    const void *image=MAP_FAILED;
    if (received>0 && msg.op==NPI_FRAME && msg.id==(uint32_t)index && msg.serial>0 &&
        seals>=0 && (seals&want)==want && fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_size==JOB_BYTES)
        image=mmap(NULL,JOB_BYTES,PROT_READ,MAP_SHARED,fd,0);
    if (fd>=0)
        close(fd);
    if (image==MAP_FAILED) {
        close(p->socket);
        p->socket=-1;
        orbit_stop(a,index);
        return 0;
    }
    if (p->pixels)
        munmap((void *)p->pixels,JOB_BYTES);
    else
        fprintf(stderr,"nopenium-orbit: child=%ld %s immutable Vulkan surface ready\n",(long)p->pid,orbit_app_names[index]);
    p->pixels=image;
    p->events=msg.a;
    memcpy(p->text,msg.text,sizeof(p->text));
    p->text[sizeof(p->text)-1]=0;
    a->model.changed=1;
    return 1;
}

static void release_job(orbit_host *a,int index)
{
    orbit_process *p=&a->jobs[index];
    if (p->socket>=0)
        close(p->socket);
    if (p->pixels)
        munmap((void *)p->pixels,JOB_BYTES);
    if (p->group>=0) {
        close(p->group);
        char name[32];
        group_name(name,p->pid);
        unlinkat(a->cgroup,name,AT_REMOVEDIR);
    }
    *p=(orbit_process){.socket=-1,.group=-1,.cpu=-1};
    orbit_remove(&a->model,index);
    a->drag=-1;
}

void orbit_reap(orbit_host *a)
{
    for (int i=0;i<ORBIT_APPS;++i) {
        pid_t pid=a->jobs[i].pid;
        if (pid>0 && waitpid(pid,NULL,WNOHANG)==pid)
            release_job(a,i);
    }
}

int orbit_hold(orbit_host *a,int index,int freeze)
{
    if (index<0 || index>=ORBIT_APPS)
        return 0;
    orbit_process *p=&a->jobs[index];
    enum orbit_life expected=freeze?ORBIT_LIVE:ORBIT_FROZEN;
    if (p->life!=expected || magma_orbit_freeze(p->pid,p->group,freeze)<0)
        return 0;
    p->life=freeze?ORBIT_FROZEN:ORBIT_LIVE;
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
    if (p->life==ORBIT_FROZEN && magma_orbit_freeze(p->pid,p->group,0)<0)
        return 0;
    if (p->socket<0 || npi_send(p->socket,&(struct npi_message){.op=NPI_CLOSE},-1)<0)
        if (magma_orbit_end(p->pid,p->group,0)<0 && errno!=ESRCH)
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
    if (magma_orbit_limit(a->jobs[id].pid,cpus[next])==0)
        a->jobs[id].cpu=cpus[next];
    else
        snprintf(a->response,sizeof(a->response),"Çekirdek atanamadı");
}

void orbit_command(orbit_host *a)
{
    int id=selected(a), result=0;
    const char *response="Bilinmeyen komut";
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
    orbit_show(&a->model,mode);
}

static void show_apps(orbit_host *a)
{
    if (!a->model.count) {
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

static int send_job(orbit_host *a,int id,const struct npi_message *msg)
{
    if (id<0 || a->jobs[id].life!=ORBIT_LIVE || a->jobs[id].socket<0)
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
    } else if (key==NPI_ESCAPE) {
        switch_view(a,m->mode==ORBIT_CONTENT?ORBIT_DECK:m->mode==ORBIT_SHELL?m->resume:ORBIT_COCKPIT);
    } else if (m->mode==ORBIT_SHELL) {
        if (key==NPI_ENTER)
            orbit_command(a);
        if (key==NPI_BACKSPACE) {
            a->command_bytes=nui_utf8_previous(a->command,a->command_bytes);
            a->command[a->command_bytes]=0;
            m->changed=1;
        }
    } else if (m->mode==ORBIT_CONTENT) {
        send_job(a,active_job(a),&(struct npi_message){.op=NPI_KEY,.a=key,.b=mods});
    } else if (key==NPI_ENTER && m->mode==ORBIT_DECK) {
        dive(a);
    }
}

static int dock_pointer(orbit_host *a,float x,float y)
{
    if (y<a->height-65 || y>a->height-21)
        return 0;
    float offset=x-(a->width-624.0f)/2;
    int section=offset<0?-1:offset<310?(int)(offset/113):offset<355?-1:offset<654?3+(int)((offset-355)/155):-1;
    switch (section) {
    case 0: show_apps(a); break;
    case 1: case 2:
        a->model.realm=section;
        switch_view(a,ORBIT_REALM);
        a->model.changed=1;
        break;
    case 3: switch_view(a,ORBIT_TASKS); break;
    case 4:
        if (a->model.mode!=ORBIT_SHELL)
            a->model.resume=a->model.mode;
        switch_view(a,ORBIT_SHELL);
        break;
    default: return 0;
    }
    return 1;
}

static void task_pointer(orbit_host *a,float x,float y)
{
    if (y<302 || x>a->width-56)
        return;
    int row=(int)((y-302)/55);
    if (row>=ORBIT_APPS || y-302-row*55>=47)
        return;
    float right=a->width-56-x;
    if (right<79)
        orbit_stop(a,row);
    else if (right<179)
        orbit_hold(a,row,a->jobs[row].life!=ORBIT_FROZEN);
    else if (right<308)
        assign_cpu(a,row,(int)((308-right)/40));
    else if (x>56 && a->jobs[row].life==ORBIT_OFF)
        orbit_start(a,row);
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
                send_job(a,prev,&(struct npi_message){.op=NPI_FOCUS});
        }
        float fraction=x/a->width;
        x=a->width*(a->input_part?(fraction-s->ratio)/(1-s->ratio):fraction/s->ratio);
    }
    uint32_t px=(uint32_t)fminf(ORBIT_W-1,fmaxf(0,x/a->width*ORBIT_W));
    uint32_t py=(uint32_t)fminf(ORBIT_H-1,fmaxf(0,y/a->height*ORBIT_H));
    send_job(a,active_job(a),&(struct npi_message){.op=NPI_POINTER,.a=px,.b=py,.c=action});
}

void orbit_pointer(orbit_host *a,float x,float y,uint32_t action)
{
    if (a->mx!=x || a->my!=y || action!=NPI_MOVE)
        a->model.changed=1;
    a->mx=x;
    a->my=y;
    if (a->model.mode==ORBIT_CONTENT && a->model.count && a->model.depth==0) {
        content_pointer(a,x,y,action);
    } else if (action==NPI_UP && a->drag<0 && dock_pointer(a,x,y)) {
        return;
    } else if (a->model.mode==ORBIT_DECK) {
        deck_pointer(a,x,y,action);
    } else if (a->model.mode==ORBIT_TASKS && action==NPI_UP) {
        task_pointer(a,x,y);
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
        a->id=msg->id;
        a->serial=msg->serial;
        a->width=msg->a;
        a->height=msg->b;
        a->pending=0;
        a->model.changed=1;
        fprintf(stderr,"nopenium-orbit: surface=%u %ux%u\n",a->id,a->width,a->height);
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
        }
        break;
    case NPI_FOCUS:
        if (!msg->a) {
            a->drag=-1;
            orbit_pointer_edge(&a->model,.5f);
            send_job(a,active_job(a),msg);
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
        } else if (a->model.mode==ORBIT_CONTENT) {
            send_job(a,active_job(a),msg);
        }
        break;
    }
    default: break;
    }
    return 1;
}

int orbit_step(orbit_host *a,uint64_t now,int *motion)
{
    if (a->telemetry_due && now>=a->telemetry_due &&
        (a->model.mode==ORBIT_COCKPIT || a->model.mode==ORBIT_TASKS)) {
        magma_orbit_telemetry next;
        magma_orbit_sample(&a->sampler,&next);
        if (memcmp(&next,&a->telemetry,sizeof(next))) {
            a->telemetry=next;
            a->model.changed=1;
        }
        a->telemetry_due=now+1000;
    }
    *motion=orbit_tick(&a->model,now);
    if (!a->image || !a->model.changed || a->pending || now<a->due)
        return 1;
    a->model.changed=0;
    if (!orbit_canvas(a)) {
        fprintf(stderr,"nopenium-orbit: Vulkan frame failed\n");
        return 0;
    }
    if (a->socket>=0) {
        int fd=npi_frame_file(a->image,a->width,a->height);
        if (fd<0)
            return 0;
        int sent=npi_send(a->socket,&(struct npi_message){.op=NPI_FRAME,.id=a->id,.serial=a->serial},fd);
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
    while (a->run && !stop_requested) {
        uint64_t now=orbit_time();
        orbit_reap(a);
        struct pollfd watch[1+ORBIT_APPS]={{.fd=a->socket,.events=POLLIN}};
        uint64_t next=0;
        if (a->model.mode==ORBIT_COCKPIT || a->model.mode==ORBIT_TASKS)
            next=a->telemetry_due;
        for (unsigned i=0;i<ORBIT_APPS;++i) {
            orbit_process *p=&a->jobs[i];
            watch[i+1]=(struct pollfd){.fd=p->socket,.events=POLLIN};
            if (p->life==ORBIT_CLOSING) {
                if (now>=p->deadline) {
                    kill(p->pid,SIGKILL);
                    p->deadline=now+200;
                }
                if (!next || next>now+100)
                    next=now+100;
            }
        }
        int motion=0;
        if (!orbit_step(a,now,&motion))
            return 0;
        if (next && next<=now)
            next=a->telemetry_due;
        if ((motion || a->model.changed) && !a->pending && a->image) {
            uint64_t frame=a->due>now?a->due:now+16;
            if (!next || next>frame)
                next=frame;
        }
        int timeout=next?(next>now?(int)(next-now):0):-1;
        int ready=poll(watch,1+ORBIT_APPS,timeout);
        if (ready<0 && errno!=EINTR)
            return 0;
        if (ready<=0)
            continue;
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
            if (watch[i+1].revents)
                orbit_receive_job(a,(int)i);
    }
    return 1;
}

void orbit_destroy(orbit_host *a)
{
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
            kill(a->jobs[i].pid,SIGKILL);
            while (waitpid(a->jobs[i].pid,NULL,0)<0 && errno==EINTR) {}
            release_job(a,i);
        }
    canvas_close(&a->canvas);
    nui_vk_destroy(a->vk);
    free(a->image);
    if (a->socket>=0)
        close(a->socket);
    if (a->cgroup>=0)
        close(a->cgroup);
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
    struct sigaction action={.sa_handler=request_stop};
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM,&action,NULL);
    if (socket>=0)
        fcntl(socket,F_SETFD,FD_CLOEXEC);
    orbit_host a={.socket=socket,.run=1,.cgroup=-1,.drag=-1,.width=1280,.height=720,.mx=927,.my=379,
                  .app_path=verify?argv[3]:ASSETS "/launch.app"};
    for (int i=0;i<ORBIT_APPS;++i)
        a.jobs[i]=(orbit_process){.socket=-1,.group=-1,.cpu=-1};
    const char *path=getenv("NOPENIUM_ORBIT_CGROUP");
    if (path && *path)
        a.cgroup=open(path,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    const char *font=getenv("NOPENIUM_ORBIT_FONT");
    if (!font)
        font=ASSETS "/DejaVuSans.ttf";
    orbit_init(&a.model);
    a.model.tick=orbit_time();
    magma_orbit_sample(&a.sampler,&a.telemetry);
    a.telemetry_due=a.model.tick+1000;
    VkResult vk=VK_ERROR_INITIALIZATION_FAILED;
    if (canvas_open(&a.canvas,font))
        vk=nui_vk_create_offscreen(VK_TRUE,&a.vk);
    int ok=vk==VK_SUCCESS;
    if (ok) {
        const VkPhysicalDeviceProperties *device=nui_vk_device(a.vk);
        fprintf(stderr,"nopenium-orbit: uid=%u Vulkan=%s type=%u\n",(unsigned)geteuid(),device->deviceName,device->deviceType);
        ok=verify?orbit_verify(&a,argv[2]):loop(&a);
    } else {
        fprintf(stderr,"nopenium-orbit: font/Vulkan initialization %d\n",vk);
    }
    orbit_destroy(&a);
    return ok?0:1;
}
