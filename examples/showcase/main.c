#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_vulkan.h>
#include "view.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FONT "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
#define WIDTH 1140
#define HEIGHT 770

typedef struct {
    showcase view;
    preview_canvas canvas;
    nui_vk *renderer;
    SDL_Window *window;
    float dpi, px, py;
    double interval, next_frame;
    uint64_t revision, frames, epoch, clean_frames, deadline, begin_idle, init_present;
    unsigned phase;
    int verify, close, expose, running, recovering, opening_done;
    double layout_ms, canvas_ms, encode_ms, worst_cpu;
} host;

static VkResult surface(void *user, VkInstance instance, VkSurfaceKHR *out)
{
    return SDL_Vulkan_CreateSurface(user,instance,out) ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
}

static int init_vulkan(host *app)
{
    unsigned size = 0;
    if (!SDL_Vulkan_GetInstanceExtensions(app->window,&size,NULL) || !size)
        return 0;
    const char **extensions = calloc(size,sizeof(*extensions));
    if (!extensions)
        return 0;
    VkResult status = VK_ERROR_INITIALIZATION_FAILED;
    if (SDL_Vulkan_GetInstanceExtensions(app->window,&size,extensions))
        status = nui_vk_create(&(nui_vk_host){app->window,size,extensions,surface,VK_TRUE},&app->renderer);
    free(extensions);
    if (status != VK_SUCCESS)
        fprintf(stderr,"Vulkan init: %d (%s)\n",status,SDL_GetError());
    return status == VK_SUCCESS;
}

static int size_changed(host *app)
{
    int w,h,dw,dh;
    SDL_GetWindowSize(app->window,&w,&h);
    SDL_Vulkan_GetDrawableSize(app->window,&dw,&dh);
    if (SDL_GetWindowFlags(app->window) & SDL_WINDOW_MINIMIZED)
        dw = dh = 0;
    app->px = w > 0 && dw > 0 ? (float)dw/w : 1;
    app->py = h > 0 && dh > 0 ? (float)dh/h : 1;
    SDL_DisplayMode mode;
    int display = SDL_GetWindowDisplayIndex(app->window);
    if (display < 0 || SDL_GetCurrentDisplayMode(display,&mode) || mode.refresh_rate <= 0)
        app->interval = 1000.0/60;
    else
        app->interval = 1000.0/mode.refresh_rate;
    app->expose = 1;
    nui_vk_resize(app->renderer);
    return showcase_size(&app->view,&app->canvas,dw > 0 ? (uint32_t)dw : 0,dh > 0 ? (uint32_t)dh : 0,
                         app->dpi ? app->dpi : app->px);
}

static void ime(host *app)
{
    if (nui_focused(app->view.ui) == app->view.input) {
        if (!SDL_IsTextInputActive())
            SDL_StartTextInput();
        nui_rect box;
        if (nui_bounds(app->view.ui,app->view.input,&box) == NUI_OK) {
            float x=app->view.scale/app->px,y=app->view.scale/app->py;
            SDL_Rect rectangle = {(int)(box.x*x),(int)(box.y*y),(int)(box.width*x),(int)(box.height*y)};
            SDL_SetTextInputRect(&rectangle);
        }
    } else if (SDL_IsTextInputActive()) {
        SDL_StopTextInput();
    }
}

static uint32_t key_code(SDL_Keycode key)
{
    switch (key) {
    case SDLK_TAB: return NUI_KEY_TAB;
    case SDLK_RETURN: case SDLK_KP_ENTER: return NUI_KEY_ENTER;
    case SDLK_SPACE: return NUI_KEY_SPACE;
    case SDLK_LEFT: return NUI_KEY_LEFT;
    case SDLK_RIGHT: return NUI_KEY_RIGHT;
    case SDLK_BACKSPACE: return NUI_KEY_BACKSPACE;
    case SDLK_DELETE: return NUI_KEY_DELETE;
    case SDLK_HOME: return NUI_KEY_HOME;
    case SDLK_END: return NUI_KEY_END;
    default: return 0;
    }
}

static void start_close(host *app)
{
    if (!app->close) {
        app->close=1;
        app->epoch=SDL_GetTicks64();
        if (!app->view.width || !app->view.height)
            app->running=0;
    }
}

static int handle(host *app, const SDL_Event *event)
{
    nui_input input = {0};
    uint64_t now = SDL_GetTicks64();
    switch (event->type) {
    case SDL_QUIT: start_close(app); return 1;
    case SDL_WINDOWEVENT:
        switch (event->window.event) {
        case SDL_WINDOWEVENT_CLOSE: start_close(app); return 1;
        case SDL_WINDOWEVENT_EXPOSED: app->expose=1; return 1;
        case SDL_WINDOWEVENT_SIZE_CHANGED: case SDL_WINDOWEVENT_DISPLAY_CHANGED:
        case SDL_WINDOWEVENT_MINIMIZED: case SDL_WINDOWEVENT_RESTORED: return size_changed(app);
        case SDL_WINDOWEVENT_FOCUS_LOST: input.action=NUI_WINDOW_BLUR; break;
        default: return 1;
        }
        break;
    case SDL_MOUSEMOTION:
        input=(nui_input){.action=NUI_POINTER_MOVE,.x=event->motion.x*app->px,.y=event->motion.y*app->py};
        break;
    case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
        if (event->button.button != SDL_BUTTON_LEFT)
            return 1;
        input=(nui_input){.action=event->type==SDL_MOUSEBUTTONDOWN ? NUI_POINTER_DOWN : NUI_POINTER_UP,
                          .x=event->button.x*app->px,.y=event->button.y*app->py};
        break;
    case SDL_MOUSEWHEEL: {
        int x,y;
        SDL_GetMouseState(&x,&y);
        float delta=event->wheel.preciseY * (event->wheel.direction==SDL_MOUSEWHEEL_FLIPPED ? 42 : -42);
        nui_animate(app->view.ui,now);
        return nui_scroll(app->view.ui,x*app->px,y*app->py,delta)==NUI_OK;
    }
    case SDL_KEYDOWN: {
        SDL_Keycode key=event->key.keysym.sym;
        if (key==SDLK_ESCAPE) {
            start_close(app);
            return 1;
        }
        if ((event->key.keysym.mod & KMOD_CTRL) && (key==SDLK_EQUALS || key==SDLK_MINUS || key==SDLK_0)) {
            app->dpi=key==SDLK_0 ? 0 : fminf(2,fmaxf(.75f,app->view.scale+(key==SDLK_EQUALS ? .25f : -.25f)));
            return size_changed(app);
        }
        input.action=NUI_KEY_DOWN;
        input.key=(event->key.keysym.mod & KMOD_CTRL) && key==SDLK_a ? NUI_KEY_SELECT_ALL : key_code(key);
        input.modifiers=((event->key.keysym.mod&KMOD_SHIFT) ? NUI_MOD_SHIFT : 0) |
                        (event->key.repeat ? NUI_MOD_REPEAT : 0);
        if (!input.key)
            return 1;
        break;
    }
    case SDL_TEXTINPUT:
        input=(nui_input){.action=NUI_TEXT_COMMIT,.text=event->text.text,.text_bytes=(uint32_t)strlen(event->text.text)};
        break;
    case SDL_TEXTEDITING:
        input=(nui_input){.action=NUI_TEXT_PREEDIT,.text=event->edit.text,.text_bytes=(uint32_t)strlen(event->edit.text)};
        break;
    case SDL_TEXTEDITING_EXT: {
        const char *value=event->editExt.text;
        int ok=showcase_input(&app->view,&(nui_input){
            .action=NUI_TEXT_PREEDIT,.text=value,.text_bytes=value?(uint32_t)strlen(value):0});
        SDL_free(event->editExt.text);
        return ok;
    }
    default: return 1;
    }
    if (app->close)
        return 1;
    nui_animate(app->view.ui,now);
    if (!showcase_input(&app->view,&input))
        return 0;
    if (app->view.request == SHOW_CLOSE)
        start_close(app);
    if (app->view.request == SHOW_MINIMIZE)
        SDL_MinimizeWindow(app->window);
    app->view.request=0;
    ime(app);
    return 1;
}

static float interpolate(uint64_t age, uint32_t duration)
{
    float t=fminf(1,(float)age/duration);
    return t*t*(3-2*t);
}

static float opacity(const showcase *view)
{
    float value=1;
    nui_get_animated_value(view->ui,view->progress,&value);
    return .35f+.65f*value;
}

static int paint(host *app, uint64_t now)
{
    uint64_t age=now-app->epoch;
    uint32_t duration=app->close ? 150u : 190u;
    float t=interpolate(age,duration);
    if (app->close)
        t=1-t;
    if (app->verify)
        t=1;
    uint64_t begin=SDL_GetPerformanceCounter();
    nui_rect box;
    if (nui_bounds(app->view.ui,app->view.window,&box)!=NUI_OK)
        return 0;
    uint64_t laid_out=SDL_GetPerformanceCounter();
    if (!canvas_draw_modern(&app->canvas,app->view.ui,app->view.width,app->view.height,.975f+.025f*t,
                            opacity(&app->view)*t))
        return 0;
    uint64_t encoded=SDL_GetPerformanceCounter();
    VkResult result=nui_vk_draw_shapes_v1(app->renderer,app->view.width,app->view.height,
                                         app->canvas.shapes,app->canvas.shape_count);
    if (result==VK_NOT_READY)
        return 1;
    if (!app->recovering && (result==VK_ERROR_DEVICE_LOST || result==VK_ERROR_SURFACE_LOST_KHR)) {
        app->recovering=app->expose=1;
        nui_vk_destroy(app->renderer);
        app->renderer=NULL;
        return init_vulkan(app);
    }
    if (result!=VK_SUCCESS) {
        fprintf(stderr,"Vulkan present: %d\n",result);
        return 0;
    }
    app->recovering=0;
    app->revision=nui_revision(app->view.ui);
    app->expose=0;
    ++app->frames;
    if (app->verify && app->phase==2) {
        double unit=1000.0/SDL_GetPerformanceFrequency();
        double layout=(laid_out-begin)*unit, canvas=(encoded-laid_out)*unit;
        double encode=nui_vk_encode_ns(app->renderer)/1000000.0;
        app->layout_ms+=layout;
        app->canvas_ms+=canvas;
        app->encode_ms+=encode;
        app->worst_cpu=fmax(app->worst_cpu,layout+canvas+encode);
        ++app->clean_frames;
    }
    if (age>=duration) {
        if (app->close)
            app->running=0;
        else
            app->opening_done=1;
    }
    return 1;
}

static int verify_phase(host *app, uint64_t now)
{
    if (!app->verify || !app->frames)
        return 1;
    if (!app->deadline) {
        app->deadline=now+350;
        app->phase=1;
        app->begin_idle=app->frames;
    }
    if (now<app->deadline)
        return 1;
    if (app->phase==1) {
        if (app->begin_idle!=app->frames) {
            /* Expose/focus messages can arrive after the first WSI frame. Start
             * the idle sample again only before injecting the test click. */
            app->begin_idle=app->frames;
            app->deadline=now+350;
            return 1;
        }
        printf("IDLE_BEFORE 350ms presents=0\n");
        app->init_present=app->frames;
        if (!showcase_click(&app->view,app->view.dark) || nui_get_theme(app->view.ui)!=NUI_LIGHT)
            return 0;
        app->phase=2;
        app->deadline=now+360;
    } else if (app->phase==2) {
        if (app->revision != nui_revision(app->view.ui)) {
            app->deadline=now+50;
            return 1;
        }
        if (app->frames<app->init_present+2 || app->view.scripts_run!=1 || !app->clean_frames) {
            fprintf(stderr,"animation presented %llu frames, Runtime calls=%u\n",
                    (unsigned long long)(app->frames-app->init_present),app->view.scripts_run);
            return 0;
        }
        printf("ANIMATE presents=%llu frames_with_cpu_metrics=%llu Runtime_invocations=%u\n",
               (unsigned long long)(app->frames-app->init_present),(unsigned long long)app->clean_frames,app->view.scripts_run);
        double count=(double)app->clean_frames;
        int budget=app->worst_cpu<=app->interval;
        printf("CPU layout_avg_ms=%.3f canvas_avg_ms=%.3f Vulkan_encode_avg_ms=%.3f combined_avg_ms=%.3f combined_max_ms=%.3f display_budget_ms=%.3f budget=%s\n",
               app->layout_ms/count,app->canvas_ms/count,app->encode_ms/count,
               (app->layout_ms+app->canvas_ms+app->encode_ms)/count,app->worst_cpu,app->interval,budget?"PASS":"MISS");
        app->begin_idle=app->frames;
        app->deadline=now+450;
        app->phase=3;
    } else {
        if (app->frames!=app->begin_idle)
            return 0;
        printf("IDLE_AFTER 450ms presents=0\nPASS 0 FPS idle/present/re-idle\n");
        app->running=0;
    }
    return 1;
}

static int loop(host *app)
{
    app->running=1;
    app->epoch=SDL_GetTicks64();
    while (app->running) {
        uint64_t now=SDL_GetTicks64();
        if (app->verify && now-app->epoch>10000)
            return 0;
        int core=nui_animate(app->view.ui,now);
        unsigned previous_phase=app->phase;
        if (!verify_phase(app,now))
            return 0;
        if (!app->running)
            break;
        if (previous_phase!=app->phase)
            core |= nui_animate(app->view.ui,now);
        int window_motion=!app->verify && (app->close || !app->opening_done);
        int ready=app->view.width && app->view.height;
        int pending=ready && (window_motion || app->expose || app->revision!=nui_revision(app->view.ui));
        if (pending && (double)now>=app->next_frame) {
            if (!paint(app,now))
                return 0;
            app->next_frame=(double)now+app->interval;
            continue;
        }
        if (ready && core && (double)now>=app->next_frame)
            app->next_frame=(double)now+app->interval;
        int timeout=-1;
        if (ready && (pending || core))
            timeout=(int)fmax(1,ceil(app->next_frame-now));
        if (app->verify && app->deadline>now) {
            int verify_wait=(int)(app->deadline-now);
            timeout=timeout<0 ? verify_wait : (timeout<verify_wait ? timeout : verify_wait);
        }
        SDL_Event event;
        if (timeout<0) {
            if (!SDL_WaitEvent(&event) || !handle(app,&event))
                return 0;
        } else if (SDL_WaitEventTimeout(&event,timeout) && !handle(app,&event)) {
            return 0;
        }
    }
    return 1;
}

static int dump(host *app, const char *directory, const char *name)
{
    const void *pixels=NULL;
    if (!canvas_draw_modern(&app->canvas,app->view.ui,app->view.width,app->view.height,1,1))
        return 0;
    VkResult status=nui_vk_read_shapes_v1(app->renderer,app->view.width,app->view.height,
                                         app->canvas.shapes,app->canvas.shape_count,&pixels);
    if (status!=VK_SUCCESS) {
        fprintf(stderr,"Vulkan capture %d\n",status);
        return 0;
    }
    char path[1024];
    int length=snprintf(path,sizeof(path),"%s/%s.ppm",directory,name);
    if (length<0 || (size_t)length>=sizeof(path))
        return 0;
    FILE *image=fopen(path,"wb");
    if (!image) {
        perror(path);
        return 0;
    }
    fprintf(image,"P6\n%u %u\n255\n",app->view.width,app->view.height);
    const unsigned char *bgra=pixels;
    for (size_t pixel=0;pixel<(size_t)app->view.width*app->view.height;++pixel) {
        unsigned char rgb[]={bgra[4*pixel+2],bgra[4*pixel+1],bgra[4*pixel]};
        if (fwrite(rgb,1,3,image)!=3)
            break;
    }
    int success=!ferror(image);
    return fclose(image)==0 && success;
}

static int verify_controls(host *app)
{
    showcase *view=&app->view;
    float slider,progress;
    char buffer[NUI_TEXT_LIMIT+1u];
    uint32_t length;
    if (!showcase_click(view,view->notice) ||
        nui_get_text(view->ui,view->status,buffer,sizeof(buffer),&length)!=NUI_OK ||
        strcmp(buffer,"Bildirimler kapalı"))
        return 0;
    if (!showcase_click(view,view->slider) ||
        nui_get_value(view->ui,view->slider,&slider)!=NUI_OK ||
        nui_get_value(view->ui,view->progress,&progress)!=NUI_OK || slider<.4f || slider>.6f || slider!=progress)
        return 0;
    if (!showcase_click(view,view->input) ||
        !showcase_input(view,&(nui_input){.action=NUI_TEXT_COMMIT,.text="İğdır — ışık",
                                         .text_bytes=sizeof("İğdır — ışık")-1}) ||
        !showcase_click(view,view->save) ||
        nui_get_text(view->ui,view->rows[0],buffer,sizeof(buffer),&length)!=NUI_OK ||
        strcmp(buffer,"İğdır — ışık"))
        return 0;
    if (!showcase_click(view,view->nav_notes) ||
        nui_get_value(view->ui,view->tabs,&slider)!=NUI_OK || slider!=1 ||
        !showcase_click(view,view->nav_settings))
        return 0;
    if (nui_get_text(view->ui,view->rows[0],buffer,sizeof(buffer),&length)!=NUI_OK ||
        strcmp(buffer,"İğdır — ışık") || view->scripts_run<4)
        return 0;
    puts("PASS showcase Runtime Switch, notifications, Slider/Progress, Tabs and Turkish note editing");
    return 1;
}

static int capture(host *app, const char *directory)
{
    if (nui_vk_create_offscreen(VK_TRUE,&app->renderer)!=VK_SUCCESS ||
        !showcase_size(&app->view,&app->canvas,WIDTH,HEIGHT,1))
        return 0;
    nui_animate(app->view.ui,1000);
    if (!dump(app,directory,"dark") || !showcase_click(&app->view,app->view.dark))
        return 0;
    nui_animate(app->view.ui,1000);
    if (!dump(app,directory,"switch-start"))
        return 0;
    nui_animate(app->view.ui,1090);
    if (!dump(app,directory,"switch-middle"))
        return 0;
    nui_animate(app->view.ui,1230);
    if (!dump(app,directory,"switch-end"))
        return 0;
    if (!showcase_input(&app->view,&(nui_input){.action=NUI_WINDOW_BLUR}))
        return 0;
    nui_animate(app->view.ui,1230);
    nui_animate(app->view.ui,1450);
    if (!dump(app,directory,"light"))
        return 0;
    for (unsigned i=5;i<=6;++i) {
        float dpi=(float)i/4;
        if (!showcase_size(&app->view,&app->canvas,(uint32_t)(WIDTH*dpi),(uint32_t)(HEIGHT*dpi),dpi) ||
            !dump(app,directory,i==5?"dpi-125":"dpi-150"))
            return 0;
    }
    puts("PASS Vulkan capture: dark, light, three Switch phases and 1.25x/1.50x DPI");
    return verify_controls(app);
}

static SDL_HitTestResult SDLCALL hit_test(SDL_Window *window, const SDL_Point *area, void *user)
{
    (void)window;
    const host *app=user;
    float scale=app->view.scale/app->px;
    return area->y>=32*scale && area->y<=78*scale && area->x>=88*scale &&
           area->x<(app->view.width-142*app->view.scale)/app->px ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}

int main(int argc, char **argv)
{
    host app={0};
    if (argc<2 || argc>4 || (argc==3 && strcmp(argv[2],"--verify")) ||
        (argc==4 && strcmp(argv[2],"--capture"))) {
        fprintf(stderr,"Kullanım: %s VARLIKLAR [--verify | --capture DİZİN]\n",argv[0]);
        return EXIT_FAILURE;
    }
    int offscreen=argc==4;
    app.verify=argc==3;
    SDL_SetMainReady();
    if (SDL_Init(offscreen ? SDL_INIT_TIMER : SDL_INIT_VIDEO)!=0) {
        fprintf(stderr,"SDL init: %s\n",SDL_GetError());
        return EXIT_FAILURE;
    }
    int ok=canvas_open(&app.canvas,FONT) && showcase_open(&app.view,argv[1]);
    if (ok && offscreen) {
        ok=capture(&app,argv[3]);
    } else if (ok) {
        app.window=SDL_CreateWindow("Nopenium Ayarlar & Notlar Vitrin",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                                    WIDTH,HEIGHT,SDL_WINDOW_VULKAN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_ALLOW_HIGHDPI|
                                    SDL_WINDOW_BORDERLESS);
        if (!app.window)
            fprintf(stderr,"SDL window: %s\n",SDL_GetError());
        if (app.window) {
            SDL_SetWindowMinimumSize(app.window,750,580);
            SDL_SetWindowHitTest(app.window, hit_test, &app);
            SDL_StopTextInput();
        }
        ok=app.window && init_vulkan(&app) && size_changed(&app) && loop(&app);
    }
    showcase_close(&app.view);
    canvas_close(&app.canvas);
    nui_vk_destroy(app.renderer);
    if (app.window)
        SDL_DestroyWindow(app.window);
    SDL_Quit();
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
