#include "orbit.h"
#include "cursor.inc"

#include <math.h>
#include <stdio.h>
#include <string.h>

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
const char *const orbit_app_names[]={"Notlar","Düzenleyici","Görevler","Donanım","Oturum"};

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

static void dock(orbit_host *a,nui_context *u,nui_handle root)
{
    static const char *const choices[]={"Nopenium","Android","Windows","Görev Yöneticisi","NopenShell"};
    float width=(float)a->width, y=a->height-65, left=(width-624)/2;
    label(u,root,left+331,y+1,12,35,"·",NUI_BODY,NUI_TONE_MUTED);
    for (unsigned i=0;i<5;++i) {
        float w=i>=3?144:105, x=i>=3?left+355+(i-3)*155:left+i*113;
        unsigned selected=a->model.mode==ORBIT_REALM?(unsigned)a->model.realm:
                          a->model.mode==ORBIT_TASKS?3u:a->model.mode==ORBIT_SHELL?4u:0u;
        nui_handle node=orbit_item(u,root,NUI_TEXT,(nui_rect){x,y,w,37},choices[i],NUI_BODY,
                                   selected==i?NUI_TONE_AUTO:NUI_TONE_MUTED);
        (void)node;
        if (selected==i)
            rect(u,root,x,y+37,w-19,2,NUI_TONE_ACCENT);
    }
}

static void telemetry(orbit_host *a,nui_context *u,nui_handle root)
{
    float x=(a->width-408)/2.0f,y=a->height*.29f;
    rect(u,root,x,y,408,252,NUI_TONE_CARD);
    label(u,root,x+22,y+12,350,30,"Magma",NUI_HEADING,0);
    const char *names[]={"CPU","Sıcaklık","GPU","RAM","Ağ"};
    char values[5][48];
    int readings[]={a->telemetry.cpu,a->telemetry.temperature,a->telemetry.gpu};
    for (unsigned i=0;i<3;++i)
        if (readings[i]<0) snprintf(values[i],48,"Kullanılamıyor");
        else snprintf(values[i],48,i==1?"%d °C":"%%%d",readings[i]);
    snprintf(values[3],48,"%u / %u MiB",a->telemetry.ram_used_mib,a->telemetry.ram_total_mib);
    snprintf(values[4],48,"%s",a->telemetry.network<0?"Kullanılamıyor":a->telemetry.network?"Bağlı":"Bağlantı yok");
    for (unsigned i=0;i<5;++i) {
        float dy=y+48+i*38;
        label(u,root,x+22,dy,160,32,names[i],NUI_BODY,0);
        label(u,root,x+202,dy,190,32,values[i],NUI_BODY,NUI_TONE_MUTED);
    }
}

static void task_manager(orbit_host *a,nui_context *u,nui_handle root)
{
    float width=a->width-112,x=56,y=106;
    label(u,root,x,37,400,45,"Görev Yöneticisi",NUI_DISPLAY,0);
    rect(u,root,x,y,width,145,NUI_TONE_CARD);
    label(u,root,x+18,y+7,260,33,"CPU çekirdekleri",NUI_HEADING,0);
    float step=fminf(35,(width-40)/fmaxf(1,a->telemetry.cores));
    for (unsigned i=0;i<a->telemetry.cores;++i) {
        float height=54* fmaxf(0,a->telemetry.load[i])/100;
        rect(u,root,x+20+i*step,y+53,step-5,54,NUI_TONE_ELEVATED);
        if (height>0)
            rect(u,root,x+20+i*step,y+107-height,step-5,height,NUI_TONE_MUTED);
    }
    char summary[96],gpu[25];
    if (a->telemetry.gpu<0)
        snprintf(gpu,sizeof(gpu),"GPU —");
    else
        snprintf(gpu,sizeof(gpu),"GPU %%%d",a->telemetry.gpu);
    snprintf(summary,sizeof(summary),"%s  ·  RAM %u / %u MiB",gpu,a->telemetry.ram_used_mib,a->telemetry.ram_total_mib);
    label(u,root,x+18,y+112,width-36,27,summary,NUI_LABEL,NUI_TONE_MUTED);
    label(u,root,x+3,263,380,35,"Nopenium süreçleri",NUI_HEADING,0);
    int cpus[MAGMA_ORBIT_CORES];
    uint32_t cores=magma_orbit_affinity(0,cpus,MAGMA_ORBIT_CORES);
    for (unsigned i=0;i<ORBIT_APPS;++i) {
        const orbit_process *p=&a->jobs[i];
        float dy=302+i*55;
        rect(u,root,x,dy,width,47,NUI_TONE_CARD);
        label(u,root,x+14,dy+3,166,40,orbit_app_names[i],NUI_BODY,0);
        char status[90];
        snprintf(status,sizeof(status),"Nopenium  ·  %s",
                 p->life==ORBIT_FROZEN?"DONDURULDU · %0 CPU":p->life==ORBIT_LIVE?"Çalışıyor":
                 p->life==ORBIT_CLOSING?"Kapanıyor":"Kapalı");
        label(u,root,x+180,dy+3,width-510,40,status,NUI_LABEL,p->life==ORBIT_FROZEN?NUI_TONE_SUCCESS:NUI_TONE_MUTED);
        if (!cores) {
            label(u,root,x+width-306,dy+3,121,40,"Çekirdek —",NUI_LABEL,NUI_TONE_MUTED);
        } else {
            for (unsigned core=0;core<cores && core<3;++core) {
                float cx=x+width-308+core*40;
                char cpu[12];
                snprintf(cpu,sizeof(cpu),"%d",cpus[core]);
                rect(u,root,cx,dy+10,34,27,p->cpu==cpus[core]?NUI_TONE_ACCENT:NUI_TONE_ELEVATED);
                label(u,root,cx+8,dy+10,25,27,cpu,NUI_LABEL,p->cpu==cpus[core]?NUI_TONE_AUTO:NUI_TONE_MUTED);
            }
        }
        label(u,root,x+width-179,dy+3,95,40,p->life==ORBIT_FROZEN?"Uyandır":"Dondur",NUI_LABEL,0);
        label(u,root,x+width-79,dy+3,72,40,"Kapat",NUI_LABEL,NUI_TONE_DANGER);
    }
}

static void layer(orbit_host *a,nui_context *u,nui_handle root)
{
    float x=(a->width-580)/2.0f;
    rect(u,root,x,83,580,188,NUI_TONE_SURFACE);
    rect(u,root,x,98,2,158,NUI_TONE_ACCENT);
    label(u,root,x+20,92,550,37,"NopenShell",NUI_HEADING,0);
    label(u,root,x+20,133,540,32,"ortam durum   ·   dondur   ·   uyandır   ·   kapat",NUI_LABEL,NUI_TONE_MUTED);
    char command[112];
    snprintf(command,sizeof(command),"›  %s",a->command);
    label(u,root,x+20,169,540,43,command,NUI_BODY,0);
    label(u,root,x+20,218,540,32,a->response,NUI_LABEL,NUI_TONE_MUTED);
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

int orbit_canvas(orbit_host *a)
{
    if (a->model.mode==ORBIT_CONTENT && !a->model.depth && a->model.count) {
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
    case ORBIT_COCKPIT: telemetry(a,ui,root); break;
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
        break;
    case ORBIT_TASKS: task_manager(a,ui,root); break;
    case ORBIT_SHELL: {
        nui_tokens overlay=orbit_palette;
        overlay.surface=0x14161de8;
        nui_set_tokens(ui,&overlay);
        if (a->model.resume==ORBIT_COCKPIT)
            telemetry(a,ui,root);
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
           nui_vk_read_shapes_v1(a->vk,a->width,a->height,a->canvas.shapes,a->canvas.shape_count,&pixels)==VK_SUCCESS;
    nui_destroy(ui);
    if (!ok)
        return 0;
    memcpy(a->image,pixels,(size_t)a->width*a->height*4);
    scene_images(a);
    orbit_cursor_paint(a);
    ++a->frames;
    return 1;
}
