#define _POSIX_C_SOURCE 200809L
#include "view.h"
#include "nopenos/nopenium.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ASSETS "/usr/share/nopenium"

typedef struct {
    showcase view;
    preview_canvas canvas;
    nui_vk *vk;
    uint32_t id, serial, pending, width, height;
    int fd, opened, closing;
    uint64_t revision, start, due, frames;
} native_host;

static uint64_t milliseconds(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC,&now))
        return 0;
    return (uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;
}

static int send_on(native_host *host, uint32_t code, int fd)
{
    return npi_send(host->fd,&(struct npi_message){.op=code,.id=host->id,.serial=host->serial},fd)>0;
}

static void reset(native_host *host)
{
    if (host->opened)
        showcase_close(&host->view);
    memset(&host->view,0,sizeof(host->view));
    host->opened=host->closing=0;
    host->id=host->serial=host->pending=0;
    host->revision=host->due=0;
}

static int configure(native_host *host, const struct npi_message *message, uint64_t now)
{
    if (!message->id || !message->serial || !message->a || message->a>NPI_MAX_W ||
        !message->b || message->b>NPI_MAX_H || message->c<500 || message->c>4000 ||
        (host->id && (message->id!=host->id || message->serial<=host->serial)))
        return 0;
    if (!host->opened) {
        host->opened=1;
        if (!showcase_open(&host->view,ASSETS) ||
            nui_set_visible(host->view.ui,host->view.minimize,0)!=NUI_OK)
            return 0;
        host->start=now;
    }
    host->id=message->id;
    host->serial=message->serial;
    host->width=message->a;
    host->height=message->b;
    host->revision=0;
    /* Compact NPI windows fit the dashboard viewport. The separate SDL
       development host uses the full user-selected DPI. */
    float fit=fmaxf(.5f,fminf(message->a/1020.0f,message->b/650.0f));
    float scale=fminf(message->c/1000.0f,fit);
    fprintf(stderr,"nopenium-showcase: native surface=%u %ux%u logical scale=%.3f\n",
            host->id,host->width,host->height,scale);
    return showcase_size(&host->view,&host->canvas,host->width,host->height,scale);
}

static int receive(native_host *host, const struct npi_message *message, uint64_t now)
{
    if (message->op==NPI_CONFIGURE)
        return configure(host,message,now);
    if (message->op==NPI_ACTIVATE && !host->opened)
        return send_on(host,NPI_CREATE,-1);
    if (!host->opened || host->id!=message->id || host->serial!=message->serial)
        return 1;
    switch (message->op) {
    case NPI_CLOSED: reset(host); return 1;
    case NPI_FRAME_DONE:
        if (message->a==host->pending)
            host->pending=0;
        return 1;
    default: break;
    }
    if (host->closing)
        return 1;
    nui_input input={0};
    switch (message->op) {
    case NPI_FOCUS:
        if (message->a)
            return 1;
        input.action=NUI_WINDOW_BLUR;
        break;
    case NPI_POINTER: {
        static const uint32_t actions[]={0,NUI_POINTER_MOVE,NUI_POINTER_DOWN,NUI_POINTER_UP};
        if (!message->c || message->c>NPI_UP)
            return 0;
        input=(nui_input){.action=actions[message->c],.x=(int32_t)message->a,.y=(int32_t)message->b};
        break;
    }
    case NPI_KEY: {
        static const uint32_t keys[]={0,NUI_KEY_TAB,NUI_KEY_ENTER,NUI_KEY_SPACE,NUI_KEY_BACKSPACE,
            NUI_KEY_DELETE,NUI_KEY_LEFT,NUI_KEY_RIGHT,NUI_KEY_HOME,NUI_KEY_END,NUI_KEY_SELECT_ALL};
        if (!message->a || message->a>NPI_SELECT_ALL)
            return 0;
        input=(nui_input){.action=NUI_KEY_DOWN,.key=keys[message->a],.modifiers=message->b&(NUI_MOD_SHIFT|NUI_MOD_REPEAT)};
        break;
    }
    case NPI_TEXT: {
        const char *end=memchr(message->text,0,sizeof(message->text));
        if (!end)
            return 0;
        input=(nui_input){.action=NUI_TEXT_COMMIT,.text=message->text,.text_bytes=(uint32_t)(end-message->text)};
        break;
    }
    default: return 0;
    }
    nui_animate(host->view.ui,now);
    uint32_t previous=host->view.scripts_run;
    if (!showcase_input(&host->view,&input))
        return 0;
    if (host->view.scripts_run!=previous)
        fprintf(stderr,"nopenium-showcase: Runtime events=%u theme=%u\n",host->view.scripts_run,nui_get_theme(host->view.ui));
    if (host->view.request) {
        host->closing=1;
        host->start=now;
    }
    return 1;
}

static int frame(native_host *host, uint64_t now)
{
    float t=host->start ? fminf(1,(float)(now-host->start)/190) : 1;
    float factor=t*t*(3-2*t);
    if (host->closing)
        factor=1-factor;
    float opacity=1;
    nui_get_animated_value(host->view.ui,host->view.progress,&opacity);
    if (!canvas_draw_modern(&host->canvas,host->view.ui,host->width,host->height,.97f+.03f*factor,
                            factor*(.35f+.65f*opacity)))
        return 0;
    const void *pixels=NULL;
    VkResult result=nui_vk_read_shapes_v1(host->vk,host->width,host->height,host->canvas.shapes,
                                         host->canvas.shape_count,&pixels);
    if (result==VK_ERROR_DEVICE_LOST) {
        nui_vk_destroy(host->vk);
        host->vk=NULL;
        result=nui_vk_create_offscreen(VK_TRUE,&host->vk);
        if (result==VK_SUCCESS)
            result=nui_vk_read_shapes_v1(host->vk,host->width,host->height,host->canvas.shapes,
                                         host->canvas.shape_count,&pixels);
    }
    if (result!=VK_SUCCESS)
        return 0;
    int descriptor=npi_frame_file(pixels,host->width,host->height);
    if (descriptor<0)
        return 0;
    int ok=send_on(host,NPI_FRAME,descriptor);
    close(descriptor);
    host->pending=host->serial;
    host->revision=nui_revision(host->view.ui);
    host->due=now+16;
    if (++host->frames==1)
        fprintf(stderr,"nopenium-showcase: first Vulkan SDF frame submitted\n");
    if (t>=1) {
        host->start=0;
        if (host->closing && ok)
            ok=send_on(host,NPI_CLOSE,-1);
    }
    return ok;
}

int main(int argc, char **argv)
{
    if (argc!=3 || strcmp(argv[2],"app"))
        return 2;
    char *end;
    errno=0;
    long number=strtol(argv[1],&end,10);
    if (errno || *end || end==argv[1] || number<3 || number>INT_MAX)
        return 2;
    native_host host={.fd=(int)number};
    int valid=canvas_open(&host.canvas,ASSETS "/DejaVuSans.ttf") &&
              nui_vk_create_offscreen(VK_TRUE,&host.vk)==VK_SUCCESS;
    while (valid) {
        uint64_t now=milliseconds();
        int active=host.opened && nui_animate(host.view.ui,now);
        int pending=host.opened && !host.pending && (host.start || host.revision!=nui_revision(host.view.ui));
        if (pending && now>=host.due) {
            valid=frame(&host,now);
            continue;
        }
        int timeout=-1;
        if (host.opened && !host.pending && (active || pending))
            timeout=host.due>now ? (int)(host.due-now) : 16;
        struct pollfd descriptor={host.fd,POLLIN,0};
        int ready=poll(&descriptor,1,timeout);
        if (!ready || (ready<0 && errno==EINTR))
            continue;
        if (ready<0) {
            valid=0;
            break;
        }
        struct npi_message message;
        int extra=-1;
        int result=npi_receive(host.fd,&message,&extra);
        if (extra>=0)
            close(extra);
        if (result==0)
            break;
        valid=result>0 && extra<0 && receive(&host,&message,milliseconds());
    }
    reset(&host);
    canvas_close(&host.canvas);
    nui_vk_destroy(host.vk);
    close(host.fd);
    return valid ? 0 : 1;
}
