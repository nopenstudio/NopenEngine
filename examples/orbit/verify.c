#define _POSIX_C_SOURCE 200809L
#include "orbit.h"

#include <errno.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#condition); return 0; \
} } while (0)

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
    uint64_t deadline=orbit_time()+2500;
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

int orbit_verify(orbit_host *a,const char *dir)
{
    struct npi_message config={.op=NPI_CONFIGURE,.id=1,.serial=1,.a=1280,.b=720,.c=1000};
    CHECK(orbit_handle(a,&config));
    /* One second between samples, including during this idle interval. */
    a->telemetry_due=orbit_time()+1000;
    CHECK(iterate(a,35));
    CHECK(a->frames==1);
    uint64_t baseline=a->frames, stamp=orbit_time();
    CHECK(iterate(a,320));
    CHECK(a->frames==baseline);
    printf("IDLE cockpit ms=%llu frames=%llu\n",(unsigned long long)(orbit_time()-stamp),
           (unsigned long long)(a->frames-baseline));
    unsigned old=0;
    for (size_t i=0;i<(size_t)a->width*a->height;++i) {
        uint32_t color=a->image[i]&0xffffff;
        old+=color==0x244e84 || color==0x5179ab || color==0x842b46;
    }
    CHECK(old==0 && (a->image[0]&0xffffff)==0x0b0c10);
    CHECK(capture(a,dir,"cockpit"));
    printf("PASS cockpit legacy pixels=%u RAM=%u MiB\n",old,a->telemetry.ram_total_mib);

    float left=(a->width-624.0f)/2, dock_y=a->height-47.0f;
    CHECK(mouse(a,left+131,dock_y) && a->model.mode==ORBIT_REALM && a->model.realm==1);
    CHECK(orbit_realms[1].start(NULL)==-ENOTSUP && orbit_realms[2].status(NULL)==ORBIT_OFF);
    CHECK(capture(a,dir,"realm"));
    orbit_key(a,NPI_ESCAPE,0);
    orbit_key(a,NPI_F1,0);
    CHECK(a->model.mode==ORBIT_DECK && a->model.count==5);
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
    CHECK(fabsf(a->model.edge-.25f)<.001f && iterate(a,480) && a->model.center>2.15f);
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

    CHECK(mouse(a,left+402,dock_y) && a->model.mode==ORBIT_TASKS);
    CHECK(iterate(a,1070) && a->telemetry.cores>0 && capture(a,dir,"tasks"));
    int cpus[MAGMA_ORBIT_CORES];
    uint32_t count=magma_orbit_affinity(0,cpus,MAGMA_ORBIT_CORES);
    CHECK(count>0 && mouse(a,a->width-315,322));
    CHECK(a->jobs[0].cpu>=0 && magma_orbit_affinity(a->jobs[0].pid,cpus,MAGMA_ORBIT_CORES)==1 &&
          cpus[0]==a->jobs[0].cpu);
    printf("PASS reserved child affinity CPU=%d measured cores=%u\n",a->jobs[0].cpu,a->telemetry.cores);
    CHECK(mouse(a,left+540,dock_y) && a->model.mode==ORBIT_SHELL);
    CHECK(message(a,"ortam durum"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(iterate(a,30) && strstr(a->response,"5 sahne") && capture(a,dir,"shell"));
    id=a->model.scenes[a->model.selected].left;
    CHECK(message(a,"dondur"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(a->jobs[id].life==ORBIT_FROZEN && message(a,"uyandır"));
    orbit_key(a,NPI_ENTER,0);
    CHECK(a->jobs[id].life==ORBIT_LIVE);
    printf("PASS task manager and allowlisted NopenShell status/freeze/wake\n");

    orbit_key(a,NPI_F1,0);
    for (unsigned i=0;i<a->model.count;++i)
        if (a->model.scenes[i].left==0)
            a->model.selected=i;
    orbit_key(a,NPI_SUPER_UP,0);
    CHECK(settle(a) && a->model.mode==ORBIT_CONTENT && a->model.depth==0);
    CHECK(mouse(a,160,350) && message(a,"İğüş ÇÖ"));
    CHECK(iterate(a,35) && mouse(a,180,450));
    deadline=orbit_time()+2000;
    while (!a->jobs[0].events && orbit_time()<deadline)
        CHECK(iterate(a,24));
    CHECK(a->jobs[0].events==1 && !strcmp(a->jobs[0].text,"İğüş ÇÖ") && iterate(a,32) && capture(a,dir,"runtime"));
    printf("PASS NopenScript Runtime events=%u, Turkish input=%s\n",a->jobs[0].events,a->jobs[0].text);
    return 1;
}
