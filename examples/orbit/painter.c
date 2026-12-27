#include "orbit.h"
#include "cursor.inc"
#include "launcher_icon.inc"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define C_BG 0x0b0c10ffu
#define C_CARD 0x14161dffu
#define C_LINE 0x262a36ffu
#define C_ACCENT 0xe51926ffu
#define C_TEXT 0xf2f4f8ffu
#define C_MUTED 0x8b93a6ffu
#define C_ICE 0x7dd3fcffu

const nui_tokens orbit_palette={
    C_BG,C_CARD,0x191c25ff,C_CARD,C_ACCENT,C_ACCENT,C_ICE,C_TEXT,C_MUTED,C_LINE,C_TEXT
};
const char *const orbit_app_names[]={"Not Defteri","NopenApps","Görevler","Donanım","Oturum"};

nui_handle orbit_base(nui_context **ui)
{
    nui_handle root;
    if (nui_create(NUI_ABI_VERSION,ui)!=NUI_OK ||
        nui_set_tokens(*ui,&orbit_palette)!=NUI_OK ||
        nui_node_create(*ui,NUI_PANEL,&root)!=NUI_OK || nui_set_root(*ui,root)!=NUI_OK ||
        nui_set_appearance(*ui,root,&(nui_appearance){.version=1,.tone=NUI_TONE_CANVAS})!=NUI_OK)
        return 0;
    return root;
}

nui_handle orbit_item(nui_context *ui,nui_handle parent,nui_kind kind,nui_rect box,const char *name,uint32_t role,uint32_t tone)
{
    nui_handle node;
    nui_appearance style={.version=1,.tone=tone,.typography=role,.corner={8,8,8,8},.shrink=1,
                          .flags=NUI_ELLIPSIS,.variant=NUI_SECONDARY};
    if (kind==NUI_PANEL && tone==NUI_TONE_ACCENT)
        memset(style.corner,0,sizeof(style.corner));
    if (nui_node_create(ui,kind,&node)!=NUI_OK ||
        nui_set_appearance(ui,node,&style)!=NUI_OK ||
        (name && nui_set_text(ui,node,name,(uint32_t)strlen(name))!=NUI_OK) ||
        nui_append(ui,parent,node)!=NUI_OK || nui_place(ui,node,&box)!=NUI_OK)
        return 0;
    return node;
}

static void rect(nui_context *u,nui_handle r,float x,float y,float w,float h,uint32_t tone)
{
    orbit_item(u,r,NUI_PANEL,(nui_rect){x,y,w,h},NULL,NUI_BODY,tone);
}

static void label(nui_context *u,nui_handle r,float x,float y,float w,float h,const char *s,uint32_t role,uint32_t tone)
{
    orbit_item(u,r,NUI_TEXT,(nui_rect){x,y,w,h},s,role,tone);
}

float orbit_dock_width(const orbit_host *a)
{
    return fminf(660,a->width-48);
}

nui_rect orbit_home_list(const orbit_host *a)
{
    float left=fmaxf(32,(a->width-976)*.5f);
    float total=a->width-2*left;
    return (nui_rect){left+total*.45f+18,a->height*.24f,total*.55f-18,fminf(360,a->height*.58f)};
}

float orbit_task_top(const orbit_host *a)
{
    return a->height>=600?287:240;
}

static void dock(orbit_host *a,nui_context *u,nui_handle root)
{
    static const char *const choices[]={"Ev","Nopenium","Windows","Android","Üs"};
    float width=orbit_dock_width(a), y=a->height-65, left=(a->width-width)/2, cell=width/5;
    unsigned selected=a->model.mode==ORBIT_REALM?(a->model.realm==2?2u:3u):
                      a->model.mode==ORBIT_SHELL?4u:a->model.mode==ORBIT_COCKPIT?0u:1u;
    for (unsigned i=0;i<5;++i) {
        float x=left+i*cell, inset=i==1?21:i==2?24:i==3?25:42;
        label(u,root,x+inset,y,cell-inset,37,choices[i],NUI_BODY,selected==i?NUI_TONE_AUTO:NUI_TONE_MUTED);
        if (selected==i)
            rect(u,root,x+16,y+37,cell-32,3,NUI_TONE_ACCENT);
    }
}

static void home(orbit_host *a,nui_context *u,nui_handle root)
{
    nui_rect list=orbit_home_list(a);
    float x=fmaxf(32,(a->width-976)*.5f),y=list.y,w=list.x-x-18;
    rect(u,root,x,y,w,253,NUI_TONE_CARD);
    label(u,root,x+20,y+11,w-38,31,"Magma donanım durumu",NUI_HEADING,0);
    const char *names[]={"CPU","Sıcaklık","GPU","RAM","Ağ"};
    char values[5][48];
    int readings[]={a->telemetry.cpu,a->telemetry.temperature,a->telemetry.gpu};
    for (unsigned i=0;i<3;++i)
        if (readings[i]<0) snprintf(values[i],48,"Ölçüm yok");
        else snprintf(values[i],48,i==1?"%d °C":"%%%d",readings[i]);
    snprintf(values[3],48,"%u / %u MiB",a->telemetry.ram_used_mib,a->telemetry.ram_total_mib);
    snprintf(values[4],48,"%s",a->telemetry.network<0?"Ölçüm yok":a->telemetry.network?"Bağlı":"Bağlantı yok");
    for (unsigned i=0;i<5;++i) {
        float dy=y+48+i*38;
        label(u,root,x+20,dy,w*.44f,32,names[i],NUI_BODY,0);
        label(u,root,x+w*.48f,dy,w*.47f,32,values[i],NUI_BODY,NUI_TONE_MUTED);
    }
    rect(u,root,list.x,list.y,list.width,list.height,NUI_TONE_CARD);
    label(u,root,list.x+20,list.y+12,list.width-40,34,"Görev Listesi",NUI_HEADING,0);
    if (!a->note_count) {
        label(u,root,list.x+20,list.y+61,list.width-40,38,"Not Defteri’ne eklenen görevler burada görünür.",NUI_BODY,NUI_TONE_MUTED);
        return;
    }
    unsigned rows=(unsigned)((list.height-68)/36);
    for (unsigned row=0;row<rows && row+a->note_scroll<a->note_count;++row) {
        orbit_note *note=&a->notes[a->note_count-row-a->note_scroll-1];
        float dy=list.y+58+36*row;
        rect(u,root,list.x+16,dy+6,22,22,note->done?NUI_TONE_ACCENT:NUI_TONE_ELEVATED);
        if (note->done)
            label(u,root,list.x+20,dy+2,18,28,"✓",NUI_BODY,NUI_TONE_AUTO);
        label(u,root,list.x+50,dy,list.width-150,33,note->text,NUI_BODY,note->done?NUI_TONE_MUTED:0);
        label(u,root,list.x+list.width-100,dy,90,33,note->done?"Yapıldı":"Bekliyor",NUI_LABEL,NUI_TONE_MUTED);
    }
    if (a->note_count>rows) {
        char count[40];
        snprintf(count,sizeof(count),"%u–%u / %u",a->note_scroll+1,
                 a->note_count<a->note_scroll+rows?a->note_count:a->note_scroll+rows,a->note_count);
        label(u,root,list.x+20,list.y+list.height-30,150,25,count,NUI_LABEL,NUI_TONE_MUTED);
    }
}

static void application_menu(orbit_host *a,nui_context *u,nui_handle root)
{
    rect(u,root,28,24,183,46,NUI_TONE_CARD);
    label(u,root,80,25,126,45,"Uygulamalar",NUI_BODY,0);
    if (!a->menu)
        return;
    rect(u,root,28,78,270,170,NUI_TONE_CARD);
    const char *items[]={"NopenApps","Not Defteri","Görev Yöneticisi"};
    for (unsigned row=0;row<3;++row) {
        float y=87+49*row;
        rect(u,root,37,y,251,43,NUI_TONE_SURFACE);
        label(u,root,53,y,226,42,items[row],NUI_BODY,0);
    }
}

static void summary_cards(orbit_host *a,nui_context *u,nui_handle root)
{
    float w=(a->width-96)/3.0f, y=92, height=a->height>=600?132:100;
    for (unsigned i=0;i<3;++i)
        rect(u,root,36+i*(w+12),y,w,height,NUI_TONE_CARD);
    label(u,root,51,y+3,w-24,33,"CPU",NUI_HEADING,0);
    label(u,root,63+w,y+3,w-24,33,"GPU",NUI_HEADING,0);
    label(u,root,75+2*w,y+3,w-24,33,"RAM",NUI_HEADING,0);
    const float graph=height-65;
    float bar=fminf(22,(w-34)/fmaxf(1,a->telemetry.cores));
    for (unsigned i=0;i<a->telemetry.cores;++i) {
        float h=graph*fmaxf(0,a->telemetry.load[i])/100;
        rect(u,root,51+i*bar,y+40,bar-2,graph,NUI_TONE_ELEVATED);
        if (h>1)
            rect(u,root,51+i*bar,y+40+graph-h,bar-2,h,NUI_TONE_ACCENT);
    }
    char line[96];
    if (a->telemetry.cpu>=0)
        snprintf(line,sizeof(line),"%u çekirdek  ·  %%%d yük",a->telemetry.cores,a->telemetry.cpu);
    else
        snprintf(line,sizeof(line),"%u çekirdek  ·  Ölçüm alınıyor",a->telemetry.cores);
    label(u,root,51,y+height-25,w-24,22,line,NUI_LABEL,NUI_TONE_MUTED);
    unsigned used=a->telemetry.ram_used_mib,total=a->telemetry.ram_total_mib;
    unsigned cache=a->telemetry.ram_cached_mib, available=total>=used?total-used:0;
    if (cache>available) cache=available;
    float gw=w-32;
    if (a->telemetry.gpu>=0) {
        rect(u,root,63+w,y+49,gw,12,NUI_TONE_ELEVATED);
        float filled=gw*a->telemetry.gpu/100;
        if (filled>0) rect(u,root,63+w,y+49,filled,12,NUI_TONE_ACCENT);
        snprintf(line,sizeof(line),"%%%d yük",a->telemetry.gpu);
    } else {
        snprintf(line,sizeof(line),"Sürücü yük bilgisi sunmuyor");
    }
    label(u,root,63+w,y+height-30,w-24,23,line,NUI_LABEL,NUI_TONE_MUTED);
    rect(u,root,75+2*w,y+49,gw,12,NUI_TONE_ELEVATED);
    if (total && used)
        rect(u,root,75+2*w,y+49,gw*used/total,12,NUI_TONE_ACCENT);
    if (total && cache)
        rect(u,root,75+2*w+gw*used/total,y+49,gw*cache/total,12,NUI_TONE_MUTED);
    snprintf(line,sizeof(line),"%u aktif · %u önbellek · %u boş MiB",used,cache,available-cache);
    label(u,root,75+2*w,y+height-30,w-21,25,line,NUI_LABEL,NUI_TONE_MUTED);
}

static void service_rows(orbit_host *a,nui_context *u,nui_handle root,float y,float w)
{
    const char *const names[]={"NopenOS Başlatıcısı","Magma Donanım Matrisi","Nopenium Görüntü Sunucusu","Çekirdek İş Parçacıkları"};
    const long pids[]={1,(long)getpid(),(long)getppid(),0};
    for (unsigned row=0;row<4;++row) {
        if (!orbit_search_matches(a,names[row]))
            continue;
        rect(u,root,36,y,w,41,NUI_TONE_CARD);
        label(u,root,50,y,w*.48f,41,names[row],NUI_BODY,0);
        char detail[64];
        if (pids[row])
            snprintf(detail,sizeof(detail),"PID %ld · Sistem",pids[row]);
        else
            snprintf(detail,sizeof(detail),"Linux çekirdeği · Sistem");
        label(u,root,40+w*.50f,y,w*.32f,41,detail,NUI_LABEL,NUI_TONE_MUTED);
        label(u,root,w-112,y,140,41,"Sonlandır · Kilitli",NUI_LABEL,NUI_TONE_MUTED);
        y+=46;
    }
}

static void task_manager(orbit_host *a,nui_context *u,nui_handle root)
{
    float w=a->width-72, y=orbit_task_top(a);
    label(u,root,36,27,w-190,43,"Görev Yöneticisi",NUI_DISPLAY,0);
    summary_cards(a,u,root);
    label(u,root,39,y-46,125,38,"Uygulamalar",NUI_BODY,a->task_services?NUI_TONE_MUTED:0);
    label(u,root,174,y-46,175,38,"Sistem Servisleri",NUI_BODY,a->task_services?0:NUI_TONE_MUTED);
    rect(u,root,a->task_services?175:39,y-9,a->task_services?127:107,3,NUI_TONE_ACCENT);
    rect(u,root,a->width-278,y-44,242,34,NUI_TONE_SURFACE);
    label(u,root,a->width-264,y-45,218,34,*a->search?a->search:"Süreç ara…",NUI_LABEL,*a->search?0:NUI_TONE_MUTED);
    if (a->task_services) {
        service_rows(a,u,root,y,w);
        return;
    }
    if (orbit_task_row(a,0)<0) {
        label(u,root,39,y+15,w-20,43,"Açık uygulama bulunamadı.",NUI_BODY,NUI_TONE_MUTED);
        return;
    }
    for (unsigned row=0;row<ORBIT_APPS && y+42<a->height-62;++row) {
        int id=orbit_task_row(a,row);
        if (id<0)
            break;
        const orbit_process *p=&a->jobs[id];
        char cpu[32],ram[32],core[32];
        snprintf(cpu,sizeof(cpu),"CPU %%%u",p->cpu_percent);
        snprintf(ram,sizeof(ram),"RAM %llu MiB",(unsigned long long)(p->rss/1048576));
        if (p->cpu<0) snprintf(core,sizeof(core),"Çekirdek ata");
        else snprintf(core,sizeof(core),"Çekirdek %d",p->cpu);
        rect(u,root,36,y,w,48,NUI_TONE_CARD);
        label(u,root,48,y+1,w*.26f,24,orbit_app_names[id],NUI_BODY,0);
        label(u,root,48,y+25,w*.2f,18,"Nopenium",NUI_LABEL,NUI_TONE_MUTED);
        label(u,root,36+w*.29f,y+1,w*.13f,45,cpu,NUI_LABEL,NUI_TONE_MUTED);
        label(u,root,36+w*.42f,y+1,w*.15f,45,ram,NUI_LABEL,NUI_TONE_MUTED);
        label(u,root,36+w*.57f,y+1,w*.17f,45,core,NUI_LABEL,0);
        int frozen=p->life==ORBIT_FROZEN;
        label(u,root,36+w*.73f,y+1,w*.107f,45,frozen?"Uyandır":"Dondur",NUI_LABEL,
              frozen?NUI_TONE_SUCCESS:0);
        float toggle=36+w*.831f;
        rect(u,root,toggle,y+16,26,15,frozen?NUI_TONE_SUCCESS:NUI_TONE_ELEVATED);
        rect(u,root,toggle+(frozen?14:3),y+19,9,9,NUI_TONE_MUTED);
        label(u,root,36+w*.88f,y+1,w*.11f,45,p->life==ORBIT_CLOSING?"Kapanıyor":"Sonlandır",NUI_LABEL,NUI_TONE_DANGER);
        y+=53;
        if (a->task_expanded==id && y+33<a->height-62) {
            char chain[256], path[96], children[68]={0};
            snprintf(path,sizeof(path),"/proc/%ld/task/%ld/children",(long)p->pid,(long)p->pid);
            FILE *file=fopen(path,"r");
            if (file) {
                if (!fgets(children,sizeof(children),file))
                    children[0]=0;
                fclose(file);
            }
            snprintf(chain,sizeof(chain),"Üst: Nopenium PID %ld  →  %s PID %ld  →  Alt süreçler: %s",
                     (long)getpid(),orbit_app_names[id],(long)p->pid,children[0]?children:"Yok");
            rect(u,root,48,y,w-24,34,NUI_TONE_ELEVATED);
            label(u,root,63,y,w-49,32,chain,NUI_LABEL,NUI_TONE_MUTED);
            y+=39;
        }
    }
}

static void layer(orbit_host *a,nui_context *u,nui_handle root)
{
    float w=fminf(700,a->width-72),x=(a->width-w)*.5f;
    rect(u,root,x,78,w,334,NUI_TONE_CARD);
    rect(u,root,x,93,3,305,NUI_TONE_ACCENT);
    label(u,root,x+21,91,w-45,39,"ÜS · EN YÜKSEK YETKİ",NUI_HEADING,0);
    label(u,root,x+21,132,w-45,28,a->root_online?"Yönetici aracı bağlı · Kritik işlemlerde root onayı gerekir":"Yönetici aracı kapalı · Yerel süreç erişimi",NUI_LABEL,NUI_TONE_MUTED);
    label(u,root,x+21,163,w-45,33,"ortam durum   ·   servis durum   ·   dondur   ·   uyandır   ·   kapat",NUI_LABEL,NUI_TONE_MUTED);
    for (unsigned i=0;i<a->history_count && i<4;++i)
        label(u,root,x+23,202+23*i,w-44,22,a->history[i],NUI_LABEL,NUI_TONE_MUTED);
    char command[112];
    snprintf(command,sizeof(command),"›  %s",a->command);
    rect(u,root,x+15,309,w-30,43,NUI_TONE_SURFACE);
    label(u,root,x+24,309,w-48,43,command,NUI_BODY,0);
    label(u,root,x+23,363,w-47,32,a->response,NUI_LABEL,a->critical?NUI_TONE_DANGER:NUI_TONE_MUTED);
}

static int flash_ready(const orbit_host *a)
{
    if (a->model.count) {
        const orbit_scene *selected=&a->model.scenes[a->model.selected];
        return a->jobs[selected->left].life==ORBIT_FROZEN ||
               (selected->right>=0 && a->jobs[selected->right].life==ORBIT_FROZEN);
    }
    return 0;
}

static void gallery(orbit_host *a,nui_context *u,nui_handle root)
{
    float x=a->width*.5f,y=a->height*.68f;
    if (!a->model.count) {
        label(u,root,x-116,y-120,260,44,"Nopenium sahnesi boş",NUI_BODY,NUI_TONE_MUTED);
        return;
    }
    const orbit_scene *s=&a->model.scenes[a->model.selected];
    char title[70];
    if (s->right>=0)
        snprintf(title,sizeof(title),"%s  /  %s",orbit_app_names[s->left],orbit_app_names[s->right]);
    else
        snprintf(title,sizeof(title),"%s",orbit_app_names[s->left]);
    label(u,root,x-116,y-46,295,38,title,NUI_HEADING,0);
    rect(u,root,x-230,y,460,48,NUI_TONE_CARD);
    label(u,root,x-213,y+4,87,40,"Ses —",NUI_LABEL,NUI_TONE_MUTED);
    label(u,root,x-130,y+4,117,40,flash_ready(a)?"Uyandır":"Dondur",NUI_LABEL,0);
    label(u,root,x-8,y+4,120,40,"Çekirdek Ata",NUI_LABEL,0);
    label(u,root,x+132,y+4,80,40,"Kapat",NUI_LABEL,NUI_TONE_DANGER);
    if (flash_ready(a))
        label(u,root,x-118,y+51,296,30,"DONDURULDU · %0 CPU",NUI_LABEL,NUI_TONE_SUCCESS);
    float mini=x-(a->model.count-1)*13;
    for (unsigned i=0;i<a->model.count;++i)
        rect(u,root,mini+i*26,a->height-120,i==a->model.selected?19:12,3,
             i==a->model.selected?NUI_TONE_ACCENT:NUI_TONE_MUTED);
}

static uint32_t blend_pixel(uint32_t dst,uint32_t src,unsigned alpha)
{
    uint32_t result=0;
    for (unsigned shift=0;shift<24;shift+=8) {
        unsigned a=(dst>>shift)&255,b=(src>>shift)&255;
        result|=((a*(255-alpha)+b*alpha+127)/255)<<shift;
    }
    return result|0xff000000;
}

static uint32_t texture(const orbit_host *a,const orbit_scene *s,float u,float v)
{
    float screen=s->ratio;
    int split=s->right>=0, right=split && u>=screen;
    int index=right?s->right:s->left;
    if (split && fabsf(u-screen)<1.05f/a->width)
        return 0xffe51926;
    if (split)
        u=right?(u-screen)/(1-screen):u/screen;
    const orbit_process *job=&a->jobs[index];
    unsigned x=(unsigned)fminf(ORBIT_W-1,fmaxf(0,u*ORBIT_W));
    unsigned y=(unsigned)fminf(ORBIT_H-1,fmaxf(0,v*ORBIT_H));
    uint32_t color=job->pixels?job->pixels[(size_t)y*ORBIT_W+x]:0xff14161d;
    return job->life==ORBIT_FROZEN?blend_pixel(color,0xff7dd3fc,48):color;
}

static void project(orbit_host *a,unsigned index)
{
    orbit_projection p=orbit_geometry(&a->model,index,a->width,a->height);
    const orbit_scene *scene=&a->model.scenes[index];
    float half_w=p.w*.62f, half_h=p.h*.60f;
    int x0=(int)fmaxf(0,p.x-half_w), y0=(int)fmaxf(0,p.y-half_h);
    int x1=(int)fminf((float)a->width,p.x+half_w+1), y1=(int)fminf((float)a->height,p.y+half_h+1);
    float theta=p.angle*.01745329252f, sine=sinf(theta), cosine=cosf(theta), z=820+p.depth;
    int center=index==a->model.selected;
    int iced=a->jobs[scene->left].life==ORBIT_FROZEN ||
              (scene->right>=0 && a->jobs[scene->right].life==ORBIT_FROZEN);
    int highlight=0;
    float side=0,vunused;
    if (a->drag>=0 && a->drag!=(int)index && a->model.mode==ORBIT_DECK &&
        orbit_hit(&a->model,a->mx,a->my,a->width,a->height)==(int)index) {
        orbit_map(p,a->mx,a->my,&side,&vunused);
        highlight=side<.4f?-1:side>.6f?1:0;
    }
    for (int x=x0;x<x1;++x) {
        float dx=x+.5f-p.x, px=dx*z/(820*cosine+dx*sine), u=.5f+px/p.w;
        if (u<0 || u>=1)
            continue;
        float vertical=(z-px*sine)/(820*p.h);
        for (int y=y0;y<y1;++y) {
            if (a->model.mode==ORBIT_DECK && x>=28 &&
                ((x<=211 && y>=24 && y<=70) || (a->menu && x<=298 && y>=78 && y<=248)))
                continue;
            float v=.5f+(y+.5f-p.y)*vertical;
            if (v<0 || v>=1)
                continue;
            float r=10*a->model.depth, bx=fminf(u,1-u)*p.w, by=fminf(v,1-v)*p.h;
            float rx=fmaxf(0,r-bx),ry=fmaxf(0,r-by);
            if (r>0 && rx*rx+ry*ry>r*r) continue;
            uint32_t color=texture(a,scene,u,v);
            if (a->model.depth>.5f && (bx<1.25f || by<1.25f))
                color=iced?0xff7dd3fc:center?0xffe51926:0xff262a36;
            if ((highlight<0 && u<.5f) || (highlight>0 && u>.5f)) {
                float sep=fabsf(u-.5f)*p.w;
                if ((sep<2 || bx<2 || by<2) && (((x+y)/6)&1))
                    color=0xffe51926;
            }
            a->image[(size_t)y*a->width+(unsigned)x]=color;
        }
    }
}

static void scene_images(orbit_host *a)
{
    if (!a->model.count || (a->model.mode!=ORBIT_DECK && a->model.mode!=ORBIT_CONTENT))
        return;
    if (a->model.mode==ORBIT_CONTENT && a->model.depth==0) {
        const orbit_scene *scene=&a->model.scenes[a->model.selected];
        for (uint32_t y=0;y<a->height;++y)
            for (uint32_t x=0;x<a->width;++x)
                a->image[(size_t)y*a->width+x]=texture(a,scene,(x+.5f)/a->width,(y+.5f)/a->height);
        return;
    }
    if (a->model.mode==ORBIT_DECK)
        for (int i=(int)a->model.count-1;i>=0;--i)
            if ((unsigned)i!=a->model.selected)
                project(a,(unsigned)i);
    project(a,a->model.selected);
}

void orbit_cursor_paint(orbit_host *a)
{
    int ox=(int)a->mx,oy=(int)a->my;
    for (int y=0;y<34 && oy+y<(int)a->height;++y)
        for (int x=0;x<34 && ox+x<(int)a->width;++x) {
            if (ox+x<0 || oy+y<0) continue;
            const unsigned char *p=orbit_cursor+(y*34+x)*4;
            if (!p[3]) continue;
            uint32_t color=(uint32_t)p[0]<<16|(uint32_t)p[1]<<8|p[2];
            uint32_t *target=a->image+(size_t)(oy+y)*a->width+(unsigned)(ox+x);
            *target=blend_pixel(*target,color,p[3]);
        }
}

static struct npi_damage cursor_area(const orbit_host *a,int x,int y)
{
    int left=x<0?0:x, top=y<0?0:y;
    int right=x+34>(int)a->width?(int)a->width:x+34;
    int bottom=y+34>(int)a->height?(int)a->height:y+34;
    if (left>=right || top>=bottom)
        return (struct npi_damage){0};
    return (struct npi_damage){(uint32_t)left,(uint32_t)top,(uint32_t)(right-left),(uint32_t)(bottom-top)};
}

static void copy_ui(orbit_host *a,const uint32_t *pixels)
{
    enum orbit_mode mode=a->model.mode;
    VkRect2D region=a->gpu_damage.rect;
    struct npi_damage area={(uint32_t)region.offset.x,(uint32_t)region.offset.y,
                            region.extent.width,region.extent.height};
    if (!a->painted || a->painted_mode!=mode || mode==ORBIT_DECK || mode==ORBIT_CONTENT) {
        area=(struct npi_damage){0,0,a->width,a->height};
    } else {
        area=npi_damage_join(area,cursor_area(a,a->cursor_x,a->cursor_y));
        area=npi_damage_join(area,cursor_area(a,(int)a->mx,(int)a->my));
    }
    for (uint32_t y=area.y;y<area.y+area.height;++y) {
        size_t offset=(size_t)y*a->width+area.x;
        memcpy(a->image+offset,pixels+offset,4u*area.width);
    }
    a->compose_area=area;
}

int orbit_canvas(orbit_host *a)
{
    if (a->model.mode==ORBIT_CONTENT && !a->model.depth && a->model.count) {
        a->gpu_damage=(nui_vk_damage_v1){0};
        a->compose_area=(struct npi_damage){0,0,a->width,a->height};
        a->painted_mode=ORBIT_CONTENT;
        scene_images(a);
        orbit_cursor_paint(a);
        ++a->frames;
        return 1;
    }
    nui_context *ui=NULL;
    nui_handle root=orbit_base(&ui);
    if (!root || nui_resize(ui,a->width,a->height,1)!=NUI_OK) {
        nui_destroy(ui);
        return 0;
    }
    canvas_scale(&a->canvas,ui,1);
    float x=a->width-182;
    if (a->model.mode!=ORBIT_CONTENT) {
        if (a->model.mode!=ORBIT_DECK) {
            rect(ui,root,x,23,153,35,NUI_TONE_CARD);
            label(ui,root,x+13,24,141,34,"Boşta · 0 FPS",NUI_LABEL,NUI_TONE_MUTED);
        }
        dock(a,ui,root);
    }
    switch (a->model.mode) {
    case ORBIT_COCKPIT: home(a,ui,root); break;
    case ORBIT_DECK:
        gallery(a,ui,root);
        if (a->drag>=0) {
            int to=orbit_hit(&a->model,a->mx,a->my,a->width,a->height);
            if (to>=0 && to!=a->drag) {
                orbit_projection p=orbit_geometry(&a->model,(unsigned)to,a->width,a->height);
                float u,v;
                orbit_map(p,a->mx,a->my,&u,&v);
                if (u<.4f || u>.6f)
                    label(ui,root,p.x-46,p.y-p.h*.57f,118,29,u<.4f?"Sola Böl":"Sağa Böl",NUI_LABEL,NUI_TONE_DANGER);
            }
        }
        if (*a->response)
            label(ui,root,a->width*.5f-210,66,420,32,a->response,NUI_LABEL,NUI_TONE_MUTED);
        application_menu(a,ui,root);
        break;
    case ORBIT_TASKS: task_manager(a,ui,root); break;
    case ORBIT_SHELL: {
        nui_tokens overlay=orbit_palette;
        overlay.surface=0x14161de8;
        nui_set_tokens(ui,&overlay);
        if (a->model.resume==ORBIT_COCKPIT)
            home(a,ui,root);
        if (a->model.resume==ORBIT_TASKS)
            task_manager(a,ui,root);
        layer(a,ui,root);
        break;
    }
    case ORBIT_REALM: {
        const orbit_realm_adapter *adapter=&orbit_realms[a->model.realm];
        float left=(a->width-330)/2.0f, top=a->height*.33f;
        rect(ui,root,left,top,330,115,NUI_TONE_CARD);
        label(ui,root,left+20,top+13,290,40,adapter->name,NUI_HEADING,0);
        if (adapter->status(NULL)==ORBIT_OFF)
            label(ui,root,left+20,top+63,290,28,"Adaptör kapalı · 0 MB RAM",NUI_BODY,NUI_TONE_MUTED);
        break;
    }
    default: break;
    }
    const void *pixels=NULL;
    int ok=canvas_draw_modern(&a->canvas,ui,a->width,a->height,1,1) &&
           nui_vk_read_shapes_damage_v1(a->vk,a->width,a->height,a->canvas.shapes,a->canvas.shape_count,
               a->reference_full || a->force_full,&pixels,&a->gpu_damage)==VK_SUCCESS;
    nui_destroy(ui);
    if (!ok)
        return 0;
    copy_ui(a,pixels);
    scene_images(a);
    if (a->model.mode==ORBIT_DECK) {
        for (unsigned y=0;y<32;++y)
            for (unsigned x=0;x<32;++x) {
                const unsigned char *pixel=launcher_icon+4*(y*32+x);
                uint32_t *at=a->image+(size_t)(31+y)*a->width+36+x;
                uint32_t rgb=(uint32_t)pixel[0]<<16|(uint32_t)pixel[1]<<8|pixel[2];
                *at=blend_pixel(*at,rgb,pixel[3]);
            }
    }
    orbit_cursor_paint(a);
    a->painted=1;
    a->painted_mode=a->model.mode;
    a->cursor_x=(int)a->mx;
    a->cursor_y=(int)a->my;
    ++a->frames;
    return 1;
}
