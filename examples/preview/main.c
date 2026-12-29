#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_vulkan.h>

#include "canvas.h"
#include "nopenui/document.h"
#include "nopenui/script.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_FONT "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"

typedef struct {
    SDL_Window *window;
    nui_context *ui;
    nui_document *document;
    nui_vk *renderer;
    preview_canvas canvas;
    nui_handle header, launcher, buttons, textbox, status, theme_button, notes, settings;
    nui_script *scripts[3];
    float dpi_override, pixel_x, pixel_y;
    uint32_t width, height;
    uint64_t painted, frames;
    int running, exposed, hardware_only, recovering, smoke, failed;
} preview;

static nui_handle add(preview *app, nui_handle parent, nui_kind kind, const char *text,
                      const nui_layout_options layout, float font)
{
    nui_handle node = 0;
    nui_status status = nui_node_create(app->ui, kind, &node);
    if (status == NUI_OK)
        status = nui_set_layout(app->ui, node, &layout);
    if (status == NUI_OK && text)
        status = nui_set_text(app->ui, node, text, (uint32_t)strlen(text));
    if (status == NUI_OK && font > 0)
        status = nui_set_style(app->ui, node, &(nui_style){.mask = NUI_STYLE_FONT_SIZE, .font_size = font});
    if (status == NUI_OK)
        status = parent ? nui_append(app->ui, parent, node) : nui_set_root(app->ui, node);
    if (status != NUI_OK) {
        if (node)
            nui_node_destroy(app->ui, node);
        fprintf(stderr, "NopenUI: kontrol oluşturma hatası (%u)\n", status);
        app->failed = 1;
        return 0;
    }
    return node;
}

static int make_tree(preview *app)
{
    nui_handle root = add(app, 0, NUI_STACK, NULL, (nui_layout_options){.padding = 24, .gap = 18}, 0);
    app->header = add(app, root, NUI_STACK, NULL,
        (nui_layout_options){.height = 64, .padding = 12, .gap = 8, .direction = NUI_HORIZONTAL}, 0);
    add(app, app->header, NUI_TEXT, "Nopenium", (nui_layout_options){.grow = 1}, 23);
    app->theme_button = add(app, app->header, NUI_BUTTON, "Tema değiştir",
        (nui_layout_options){.width = 156}, 15);

    app->launcher = add(app, root, NUI_STACK, NULL, (nui_layout_options){.padding = 18, .gap = 12}, 0);
    add(app, app->launcher, NUI_TEXT, "Uygulama başlatıcı", (nui_layout_options){.height = 34}, 24);
    app->buttons = add(app, app->launcher, NUI_STACK, NULL,
        (nui_layout_options){.height = 52, .direction = NUI_HORIZONTAL, .gap = 10}, 0);
    app->notes = add(app, app->buttons, NUI_BUTTON, "Notlar", (nui_layout_options){.height = 52, .grow = 1}, 17);
    app->settings = add(app, app->buttons, NUI_BUTTON, "Ayarlar", (nui_layout_options){.height = 52, .grow = 1}, 17);
    add(app, app->launcher, NUI_TEXT, "Not başlığı", (nui_layout_options){.height = 24}, 15);
    app->textbox = add(app, app->launcher, NUI_TEXTBOX, "", (nui_layout_options){.height = 48}, 17);
    app->status = add(app, app->launcher, NUI_TEXT, "Hazır", (nui_layout_options){.height = 28}, 15);
    return !app->failed;
}

static int palette(preview *app)
{
    int light = nui_get_theme(app->ui) == NUI_LIGHT;
    const uint32_t mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH | NUI_STYLE_RADIUS;
    nui_style header = {
        .mask = mask, .background = light ? 0xf7faffff : 0x1b2940ff,
        .border = light ? 0xc8d5e7ff : 0x344662ff, .border_width = 1, .radius = 12
    };
    nui_style launcher = header;
    launcher.background = light ? 0xffffffff : 0x172336ff;
    return nui_set_style(app->ui, app->header, &header) == NUI_OK &&
           nui_set_style(app->ui, app->launcher, &launcher) == NUI_OK;
}

static int bind_scripts(preview *app, const char *theme, const char *launch, const char *settings)
{
    nui_script_binding bindings[] = {
        {.event = NUI_CLICK, .source = app->theme_button, .permissions = NUI_SCRIPT_THEME},
        {.event = NUI_CLICK, .source = app->notes, .read_text = app->textbox, .write_text = app->status},
        {.event = NUI_CLICK, .source = app->settings, .write_text = app->status}
    };
    const char *paths[] = {theme, launch, settings};
    for (unsigned i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i) {
        char diagnostic[512] = {0};
        nui_status status = nui_script_open(app->ui, &bindings[i], paths[i], &app->scripts[i],
                                           diagnostic, sizeof(diagnostic));
        if (status != NUI_OK) {
            fprintf(stderr, "Nopen Runtime: %s (%u) %s\n", paths[i], status, diagnostic);
            return 0;
        }
    }
    return 1;
}

static VkResult host_surface(void *user, VkInstance instance, VkSurfaceKHR *surface)
{
    return SDL_Vulkan_CreateSurface(user, instance, surface) ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
}

static int open_renderer(preview *app)
{
    unsigned count = 0;
    if (!SDL_Vulkan_GetInstanceExtensions(app->window, &count, NULL) || !count) {
        fprintf(stderr, "SDL Vulkan: %s\n", SDL_GetError());
        return 0;
    }
    const char **extensions = calloc(count, sizeof(*extensions));
    if (!extensions)
        return 0;
    VkResult status = VK_ERROR_INITIALIZATION_FAILED;
    if (SDL_Vulkan_GetInstanceExtensions(app->window, &count, extensions)) {
        nui_vk_host host = {.user = app->window, .extension_count = count, .extensions = extensions,
                            .surface = host_surface, .allow_software = !app->hardware_only};
        status = nui_vk_create(&host, &app->renderer);
    }
    free(extensions);
    if (status != VK_SUCCESS) {
        fprintf(stderr, "Vulkan başlatma hatası (%d)%s\n", status,
                app->hardware_only ? " [fiziksel GPU zorunlu]" : "");
        return 0;
    }
    const VkPhysicalDeviceProperties *device = nui_vk_device(app->renderer);
    printf("Vulkan device: %s (type %u), SDL host: %s\n",
           device->deviceName, device->deviceType, SDL_GetCurrentVideoDriver());
    return 1;
}

static int refresh_size(preview *app)
{
    int width, height, drawable_width, drawable_height;
    SDL_GetWindowSize(app->window, &width, &height);
    SDL_Vulkan_GetDrawableSize(app->window, &drawable_width, &drawable_height);
    if (SDL_GetWindowFlags(app->window) & SDL_WINDOW_MINIMIZED)
        drawable_width = drawable_height = 0;
    app->width = drawable_width > 0 ? (uint32_t)drawable_width : 0;
    app->height = drawable_height > 0 ? (uint32_t)drawable_height : 0;
    app->pixel_x = width > 0 && drawable_width > 0 ? (float)drawable_width / width : 1;
    app->pixel_y = height > 0 && drawable_height > 0 ? (float)drawable_height / height : 1;
    float scale = app->dpi_override;
    if (!scale) {
        float dpi = 0;
        int display = SDL_GetWindowDisplayIndex(app->window);
        scale = app->pixel_x;
        if (scale <= 1 && display >= 0 && SDL_GetDisplayDPI(display, NULL, &dpi, NULL) == 0 && isfinite(dpi))
            scale = dpi / 96.0f;
        scale = fminf(4, fmaxf(0.5f, scale));
    }
    canvas_scale(&app->canvas, app->ui, scale);
    if (app->document)
        return nui_document_resize(app->document, app->width, app->height, scale) == NUI_OK;
    if (nui_resize(app->ui, app->width, app->height, scale) != NUI_OK)
        return 0;
    if (!app->width || !app->height)
        return 1;
    int narrow = app->width / scale < 520;
    nui_layout_options layout = {.direction = narrow ? NUI_VERTICAL : NUI_HORIZONTAL,
                                 .height = narrow ? 102 : 52, .gap = 10};
    return nui_set_layout(app->ui, app->buttons, &layout) == NUI_OK;
}

static nui_handle focused_textbox(preview *app)
{
    nui_handle focused = nui_focused(app->ui);
    nui_kind kind;
    return nui_get_kind(app->ui, focused, &kind) == NUI_OK && kind == NUI_TEXTBOX ? focused : 0;
}

static void set_ime_rect(preview *app)
{
    nui_handle textbox = focused_textbox(app);
    if (!textbox) {
        if (SDL_IsTextInputActive())
            SDL_StopTextInput();
        return;
    }
    if (!SDL_IsTextInputActive())
        SDL_StartTextInput();
    nui_rect box;
    if (nui_bounds(app->ui, textbox, &box) == NUI_OK) {
        float x = app->canvas.scale / app->pixel_x, y = app->canvas.scale / app->pixel_y;
        SDL_Rect rect = {(int)(box.x * x), (int)(box.y * y), (int)(box.width * x), (int)(box.height * y)};
        SDL_SetTextInputRect(&rect);
    }
}

static int pump_ui(preview *app, const nui_input *input)
{
    nui_status status = app->document ? nui_document_input(app->document, input) : nui_dispatch(app->ui, input);
    /* Excess user input is bounded. An oversized insert leaves the previous text intact. */
    if (status == NUI_LIMIT)
        return 1;
    if (status != NUI_OK) {
        fprintf(stderr, "NopenUI: giriş hatası (%u) %s\n", status, nui_document_error(app->document));
        return 0;
    }
    nui_event event;
    while (nui_poll(app->ui, &event) == NUI_OK) {
        nui_theme theme = nui_get_theme(app->ui);
        for (unsigned i = 0; i < sizeof(app->scripts) / sizeof(app->scripts[0]); ++i) {
            status = nui_script_dispatch(app->scripts[i], &event);
            if (status != NUI_EMPTY && status != NUI_OK) {
                fprintf(stderr, "Nopen Runtime: olay işlenemedi (%u) %s\n",
                        status, nui_script_error(app->scripts[i]));
                return 0;
            }
        }
        if (theme != nui_get_theme(app->ui) && !palette(app))
            return 0;
    }
    set_ime_rect(app);
    return 1;
}

static uint32_t map_key(SDL_Keycode key)
{
    switch (key) {
    case SDLK_TAB: return NUI_KEY_TAB;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return NUI_KEY_ENTER;
    case SDLK_SPACE: return NUI_KEY_SPACE;
    case SDLK_BACKSPACE: return NUI_KEY_BACKSPACE;
    case SDLK_DELETE: return NUI_KEY_DELETE;
    case SDLK_LEFT: return NUI_KEY_LEFT;
    case SDLK_RIGHT: return NUI_KEY_RIGHT;
    case SDLK_HOME: return NUI_KEY_HOME;
    case SDLK_END: return NUI_KEY_END;
    default: return 0;
    }
}

static int handle_event(preview *app, const SDL_Event *event)
{
    nui_input input = {0};
    switch (event->type) {
    case SDL_QUIT:
        app->running = 0;
        return 1;
    case SDL_WINDOWEVENT:
        switch (event->window.event) {
        case SDL_WINDOWEVENT_CLOSE:
            app->running = 0;
            return 1;
        case SDL_WINDOWEVENT_SIZE_CHANGED:
        case SDL_WINDOWEVENT_DISPLAY_CHANGED:
        case SDL_WINDOWEVENT_MINIMIZED:
        case SDL_WINDOWEVENT_RESTORED:
            app->exposed = 1;
            nui_vk_resize(app->renderer);
            if (!refresh_size(app))
                return 0;
            set_ime_rect(app);
            return 1;
        case SDL_WINDOWEVENT_EXPOSED:
            app->exposed = 1;
            return 1;
        case SDL_WINDOWEVENT_FOCUS_LOST:
            input.action = NUI_WINDOW_BLUR;
            break;
        default:
            return 1;
        }
        break;
    case SDL_MOUSEMOTION:
        input.action = NUI_POINTER_MOVE;
        input.x = event->motion.x * app->pixel_x;
        input.y = event->motion.y * app->pixel_y;
        break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        if (event->button.button != SDL_BUTTON_LEFT)
            return 1;
        input.action = event->type == SDL_MOUSEBUTTONDOWN ? NUI_POINTER_DOWN : NUI_POINTER_UP;
        input.x = event->button.x * app->pixel_x;
        input.y = event->button.y * app->pixel_y;
        break;
    case SDL_MOUSEWHEEL:
        if (app->document) {
            int x, y;
            SDL_GetMouseState(&x, &y);
            float delta = event->wheel.preciseY * -42.f;
            if (event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) delta = -delta;
            return nui_scroll(app->ui, x * app->pixel_x, y * app->pixel_y, delta) == NUI_OK;
        }
        return 1;
    case SDL_KEYDOWN:
        if (event->key.keysym.sym == SDLK_ESCAPE) {
            if (app->document)
                return pump_ui(app, &(nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_ESCAPE});
            app->running = 0;
            return 1;
        }
        if (event->key.keysym.mod & KMOD_CTRL) {
            SDL_Keycode key = event->key.keysym.sym;
            if (key == SDLK_a && focused_textbox(app))
                return pump_ui(app, &(nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_SELECT_ALL});
            if (key == SDLK_EQUALS || key == SDLK_MINUS || key == SDLK_0) {
                float delta = key == SDLK_EQUALS ? 0.25f : -0.25f;
                app->dpi_override = key == SDLK_0 ? 0 : fmaxf(0.5f, fminf(4, app->canvas.scale + delta));
                if (!refresh_size(app))
                    return 0;
                set_ime_rect(app);
                return 1;
            }
        }
        input.key = map_key(event->key.keysym.sym);
        if (!input.key)
            return 1;
        input.action = NUI_KEY_DOWN;
        input.modifiers = (event->key.repeat ? NUI_MOD_REPEAT : 0) |
                          ((event->key.keysym.mod & KMOD_SHIFT) ? NUI_MOD_SHIFT : 0);
        break;
    case SDL_TEXTINPUT:
        input.action = NUI_TEXT_COMMIT;
        input.text = event->text.text;
        input.text_bytes = (uint32_t)strlen(event->text.text);
        break;
    case SDL_TEXTEDITING:
        input.action = NUI_TEXT_PREEDIT;
        input.text = event->edit.text;
        input.text_bytes = (uint32_t)strlen(event->edit.text);
        break;
    case SDL_TEXTEDITING_EXT: {
        const char *text = event->editExt.text;
        input = (nui_input){.action = NUI_TEXT_PREEDIT, .text = text,
                            .text_bytes = text ? (uint32_t)strlen(text) : 0};
        int success = pump_ui(app, &input);
        SDL_free(event->editExt.text);
        return success;
    }
    default:
        return 1;
    }
    return pump_ui(app, &input);
}

static int restore_renderer(preview *app, VkResult reason)
{
    if (!app->recovering && (reason == VK_ERROR_SURFACE_LOST_KHR || reason == VK_ERROR_DEVICE_LOST)) {
        if (!app->smoke)
            fprintf(stderr, "Vulkan kaynak kaybı (%d), yeniden açılıyor\n", reason);
        nui_vk_destroy(app->renderer);
        app->renderer = NULL;
        app->recovering = app->exposed = 1;
        return open_renderer(app);
    }
    fprintf(stderr, "Vulkan çizim hatası (%d)\n", reason);
    return 0;
}

static int frame_pending(const preview *app)
{
    return app->width && app->height && (app->exposed || nui_revision(app->ui) != app->painted);
}

static int redraw(preview *app)
{
    uint64_t revision = nui_revision(app->ui);
    if (!frame_pending(app))
        return 1;
    bool geometry = app->document ? canvas_draw_modern(&app->canvas, app->ui, app->width, app->height, 1, 1)
                                  : canvas_draw(&app->canvas, app->ui);
    if (!geometry) {
        fprintf(stderr, "NopenUI: çizim geometrisi üretilemedi\n");
        return 0;
    }
    VkResult status = app->document
        ? nui_vk_draw_shapes_v1(app->renderer, app->width, app->height, app->canvas.shapes, app->canvas.shape_count)
        : nui_vk_draw(app->renderer, app->width, app->height, app->canvas.vertices, app->canvas.count);
    if (status == VK_SUCCESS) {
        app->painted = revision;
        app->exposed = app->recovering = 0;
        ++app->frames;
        return 1;
    }
    if (status == VK_NOT_READY)
        return 1;
    return restore_renderer(app, status);
}

static int smoke_click(preview *app, nui_handle control)
{
    nui_rect bounds;
    if (nui_bounds(app->ui, control, &bounds) != NUI_OK || bounds.width < 1 || bounds.height < 1)
        return 0;
    SDL_Event event = {0};
    event.button.type = SDL_MOUSEBUTTONDOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = (int)((bounds.x + bounds.width / 2) * app->canvas.scale / app->pixel_x);
    event.button.y = (int)((bounds.y + bounds.height / 2) * app->canvas.scale / app->pixel_y);
    if (!handle_event(app, &event))
        return 0;
    event.button.type = SDL_MOUSEBUTTONUP;
    return handle_event(app, &event);
}

static int smoke_frame(preview *app)
{
    uint64_t before = app->frames;
    for (unsigned attempt = 0; attempt < 100 && app->frames == before; ++attempt) {
        if (!redraw(app))
            return 0;
        if (app->frames == before)
            SDL_Delay(10);
    }
    return app->frames > before;
}

static int run_smoke(preview *app)
{
    if (!smoke_frame(app) || !redraw(app) || app->frames != 1)
        return 0;
    if (!smoke_click(app, app->textbox))
        return 0;
    SDL_Event text = {0};
    text.text.type = SDL_TEXTINPUT;
    SDL_strlcpy(text.text.text, "İzmir, çığ, şüphe", sizeof(text.text.text));
    if (!handle_event(app, &text) || !smoke_click(app, app->notes) || !smoke_click(app, app->theme_button))
        return 0;
    char value[NUI_TEXT_LIMIT + 1u];
    uint32_t bytes;
    if (nui_get_text(app->ui, app->status, value, sizeof(value), &bytes) != NUI_OK ||
        strcmp(value, text.text.text) || nui_get_theme(app->ui) != NUI_LIGHT || !smoke_frame(app))
        return 0;
    SDL_SetWindowSize(app->window, 720, 550);
    SDL_PumpEvents();
    app->dpi_override = 1.5f;
    nui_vk_resize(app->renderer);
    uint32_t width_before = app->width;
    if (!refresh_size(app) || app->width == width_before || !smoke_frame(app))
        return 0;
    if (!restore_renderer(app, VK_ERROR_SURFACE_LOST_KHR) || !smoke_frame(app) ||
        !restore_renderer(app, VK_ERROR_DEVICE_LOST) || !smoke_frame(app) ||
        nui_get_text(app->ui, app->status, value, sizeof(value), &bytes) != NUI_OK ||
        strcmp(value, text.text.text) || nui_get_theme(app->ui) != NUI_LIGHT)
        return 0;
    printf("Vulkan smoke PASS: %llu presents, %ux%u, DPI %.2f, NopenScript status '%s', light theme, injected loss recovery\n",
           (unsigned long long)app->frames, app->width, app->height, app->canvas.scale, value);
    return 1;
}

int main(int argc, char **argv)
{
    preview app = {.running = 1, .exposed = 1};
    const char *font = DEFAULT_FONT;
    int first = 1, document_mode = 0;
    while (first < argc && argv[first][0] == '-') {
        const char *option = argv[first++];
        if (!strcmp(option, "--hardware"))
            app.hardware_only = 1;
        else if (!strcmp(option, "--smoke"))
            app.smoke = 1;
        else if (!strcmp(option, "--document"))
            document_mode = 1;
        else if (!strcmp(option, "--font") && first < argc)
            font = argv[first++];
        else {
            fprintf(stderr, "Geçersiz seçenek: %s\n", option);
            return EXIT_FAILURE;
        }
    }
    if (argc - first != (document_mode ? 2 : 3) || (document_mode && app.smoke)) {
        fprintf(stderr, "Kullanım: %s [--hardware] [--smoke] [--font DOSYA] theme.app launch.app settings.app\n"
                        "          %s --document uygulama.app arayüz.nbl\n", argv[0], argv[0]);
        return EXIT_FAILURE;
    }
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return EXIT_FAILURE;
    }
    app.window = SDL_CreateWindow("Nopenium UI Preview", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  1920, 1080, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!app.window) {
        fprintf(stderr, "SDL pencere: %s\n", SDL_GetError());
        SDL_Quit();
        return EXIT_FAILURE;
    }
    SDL_SetWindowMinimumSize(app.window, 360, 260);
    SDL_StopTextInput();
    int success = canvas_open(&app.canvas, font);
    if (!success)
        fprintf(stderr, "FreeType font yükleyemedi: %s\n", font);
    if (success && document_mode) {
        char diagnostic[512] = "";
        success = nui_document_open(argv[first], argv[first + 1], &app.document, diagnostic, sizeof(diagnostic)) == NUI_OK;
        if (!success) fprintf(stderr, "%s\n", diagnostic);
        app.ui = nui_document_ui(app.document);
        success = success && refresh_size(&app) && open_renderer(&app);
    } else {
        success = success && nui_create(NUI_ABI_VERSION, &app.ui) == NUI_OK &&
                  make_tree(&app) && palette(&app) && refresh_size(&app) &&
                  bind_scripts(&app, argv[first], argv[first + 1], argv[first + 2]) && open_renderer(&app);
    }
    if (success && app.smoke) {
        success = run_smoke(&app);
        if (!success)
            fprintf(stderr, "Vulkan smoke FAIL after %llu presents\n", (unsigned long long)app.frames);
    }
    if (!app.smoke) {
        while (success && app.running) {
            SDL_Event event;
            int animated = app.document && nui_document_animate(app.document, SDL_GetTicks64());
            int pending = animated || frame_pending(&app);
            uint32_t wake = nui_document_wake_ms(app.document);
            if (pending && wake > 16) wake = 16;
            int received = wake != UINT32_MAX ? SDL_WaitEventTimeout(&event, (int)wake) : SDL_WaitEvent(&event);
            if (!received && wake == UINT32_MAX) {
                fprintf(stderr, "SDL olay döngüsü: %s\n", SDL_GetError());
                success = 0;
            }
            if (received) {
                do {
                    success = handle_event(&app, &event);
                } while (success && app.running && SDL_PollEvent(&event));
            }
            if (success && app.running) {
                if (app.document) nui_document_animate(app.document, SDL_GetTicks64());
                success = redraw(&app);
            }
        }
    }
    for (unsigned i = 0; i < sizeof(app.scripts) / sizeof(app.scripts[0]); ++i)
        nui_script_close(app.scripts[i]);
    nui_vk_destroy(app.renderer);
    if (app.document) nui_document_close(app.document);
    else nui_destroy(app.ui);
    canvas_close(&app.canvas);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
