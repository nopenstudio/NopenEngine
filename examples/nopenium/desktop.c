#include "canvas.h"
#include "nopenos/nopenium.h"
#include "nopenui/script.h"

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef NUI_ASSETS
#define NUI_ASSETS "/usr/share/nopenium"
#endif
#define FONT NUI_ASSETS "/DejaVuSans.ttf"

typedef struct {
    int socket;
    bool shell, failed;
    nui_context *ui;
    nui_vk *vk;
    preview_canvas canvas;
    nui_script *theme, *save;
    nui_handle header, launcher, theme_button, launch_button, textbox, status;
    uint32_t id, serial, pending, width, height;
    uint64_t painted;
} desktop;

static nui_handle add(desktop *app, nui_handle parent, nui_kind kind, const char *text,
                      nui_layout_options options, float font)
{
    nui_handle node = 0;
    if (nui_node_create(app->ui, kind, &node) != NUI_OK ||
        nui_set_layout(app->ui, node, &options) != NUI_OK ||
        (text && nui_set_text(app->ui, node, text, (uint32_t)strlen(text)) != NUI_OK) ||
        (text && nui_set_access_label(app->ui, node, text, (uint32_t)strlen(text)) != NUI_OK) ||
        (font && nui_set_style(app->ui, node, &(nui_style){.mask = NUI_STYLE_FONT_SIZE, .font_size = font}) != NUI_OK) ||
        (parent ? nui_append(app->ui, parent, node) : nui_set_root(app->ui, node)) != NUI_OK)
        app->failed = true;
    return node;
}

static bool palette(desktop *app)
{
    bool light = nui_get_theme(app->ui) == NUI_LIGHT;
    nui_style card = {.mask = NUI_STYLE_BACKGROUND | NUI_STYLE_BORDER | NUI_STYLE_BORDER_WIDTH | NUI_STYLE_RADIUS,
        .background = light ? 0xf8fbffff : 0x1b2b42ff, .border = light ? 0xbacbe4ff : 0x384e6bff,
        .border_width = 1, .radius = 10};
    return nui_set_style(app->ui, app->header, &card) == NUI_OK &&
           nui_set_style(app->ui, app->launcher, &card) == NUI_OK;
}

static bool bind(desktop *app, nui_script **script, const char *file, nui_script_binding binding)
{
    char diagnostic[512] = {0};
    nui_status result = nui_script_open(app->ui, &binding, file, script, diagnostic, sizeof(diagnostic));
    if (result == NUI_OK)
        return true;
    fprintf(stderr, "nopenium-desktop: Runtime load %s (%u) %s\n", file, result, diagnostic);
    return false;
}

static bool tree(desktop *app)
{
    if (nui_create(NUI_ABI_VERSION, &app->ui) != NUI_OK)
        return false;
    nui_handle root = add(app, 0, NUI_STACK, NULL, (nui_layout_options){.padding = 16, .gap = 12}, 0);
    app->header = add(app, root, NUI_STACK, NULL,
        (nui_layout_options){.height = 54, .padding = 8, .gap = 8, .direction = NUI_HORIZONTAL}, 0);
    add(app, app->header, NUI_TEXT, app->shell ? "Nopenium" : "Notlar", (nui_layout_options){.grow = 1}, 22);
    app->theme_button = add(app, app->header, NUI_BUTTON, "Tema değiştir", (nui_layout_options){.width = 152}, 15);
    app->launcher = add(app, root, NUI_STACK, NULL, (nui_layout_options){.padding = 14, .gap = 10}, 0);
    if (app->shell) {
        add(app, app->launcher, NUI_TEXT, "Uygulama başlatıcı", (nui_layout_options){.height = 28}, 19);
        app->launch_button = add(app, app->launcher, NUI_BUTTON, "Notlar'ı aç",
            (nui_layout_options){.height = 45}, 16);
    } else {
        add(app, app->launcher, NUI_TEXT, "Not başlığı", (nui_layout_options){.height = 23}, 16);
        app->textbox = add(app, app->launcher, NUI_TEXTBOX, NULL, (nui_layout_options){.height = 46}, 17);
        if (nui_set_access_label(app->ui, app->textbox, "Not başlığı", sizeof("Not başlığı") - 1) != NUI_OK)
            app->failed = true;
        app->launch_button = add(app, app->launcher, NUI_BUTTON, "Başlığı göster",
            (nui_layout_options){.height = 42}, 16);
        app->status = add(app, app->launcher, NUI_TEXT, "Hazır", (nui_layout_options){.height = 25}, 16);
        if (!app->failed && !bind(app, &app->save, NUI_ASSETS "/launch.app",
            (nui_script_binding){.event = NUI_CLICK, .source = app->launch_button,
                                 .read_text = app->textbox, .write_text = app->status}))
            return false;
    }
    return !app->failed && palette(app) &&
           bind(app, &app->theme, NUI_ASSETS "/theme.app",
                (nui_script_binding){.event = NUI_CLICK, .source = app->theme_button, .permissions = NUI_SCRIPT_THEME});
}

static void close_view(desktop *app)
{
    nui_script_close(app->save);
    nui_script_close(app->theme);
    nui_destroy(app->ui);
    app->ui = NULL;
    app->save = app->theme = NULL;
    app->id = app->serial = app->pending = 0;
    app->painted = 0;
}

static bool events(desktop *app, const nui_input *input)
{
    nui_status result = nui_dispatch(app->ui, input);
    if (result == NUI_LIMIT || (result == NUI_INVALID && input->action == NUI_TEXT_COMMIT))
        return true;
    if (result != NUI_OK)
        return false;
    nui_event event;
    while (nui_poll(app->ui, &event) == NUI_OK) {
        if (event.kind != NUI_CLICK)
            continue;
        if (event.source == app->theme_button) {
            result = nui_script_dispatch(app->theme, &event);
            if (result != NUI_OK) {
                fprintf(stderr, "nopenium-desktop: theme Runtime: %s\n", nui_script_error(app->theme));
                continue;
            }
            fprintf(stderr, "nopenium-desktop: %s Runtime theme=%u\n",
                    app->shell ? "shell" : "app", nui_get_theme(app->ui));
            if (!palette(app))
                return false;
        } else if (event.source == app->launch_button && app->shell) {
            if (npi_send(app->socket, &(struct npi_message){.op = NPI_LAUNCH, .id = app->id, .serial = app->serial}, -1) < 0)
                return false;
        } else if (event.source == app->launch_button && !app->shell) {
            result = nui_script_dispatch(app->save, &event);
            if (result != NUI_OK) {
                fprintf(stderr, "nopenium-desktop: text Runtime: %s\n", nui_script_error(app->save));
                continue;
            }
            uint32_t bytes = 0;
            if (nui_get_text(app->ui, app->status, NULL, 0, &bytes) == NUI_SMALL_BUFFER)
                fprintf(stderr, "nopenium-desktop: app Runtime text updated bytes=%u\n", bytes);
        }
    }
    return true;
}

static bool configure(desktop *app, const struct npi_message *packet)
{
    if (!packet->id || !packet->serial || !packet->a || !packet->b || packet->a > NPI_MAX_W ||
        packet->b > NPI_MAX_H || packet->c < 500 || packet->c > 4000 ||
        (app->id && (app->id != packet->id || packet->serial <= app->serial)))
        return false;
    if (!app->ui && !tree(app))
        return false;
    app->id = packet->id;
    app->serial = packet->serial;
    app->width = packet->a;
    app->height = packet->b;
    app->painted = 0;
    float scale = packet->c / 1000.0f;
    canvas_scale(&app->canvas, app->ui, scale);
    nui_view_policy policy = nui_viewport(NUI_VIEW_AUTO, packet->a / scale);
    nui_layout_options layout = {.padding = 14, .gap = 10};
    if (app->shell && policy != NUI_VIEW_PHONE)
        layout.width = 330;
    if (nui_resize(app->ui, app->width, app->height, scale) != NUI_OK ||
        nui_set_layout(app->ui, app->launcher, &layout) != NUI_OK)
        return false;
    fprintf(stderr, "nopenium-desktop: %s surface=%u serial=%u %ux%u scale=%u\n",
            app->shell ? "shell" : "app", app->id, app->serial, app->width, app->height, packet->c);
    return true;
}

static bool receive_event(desktop *app, const struct npi_message *packet)
{
    if (packet->op == NPI_CONFIGURE)
        return configure(app, packet);
    if (packet->op == NPI_ACTIVATE && !app->shell && !app->id)
        return npi_send(app->socket, &(struct npi_message){.op = NPI_CREATE}, -1) > 0;
    if (!app->id || app->id != packet->id || app->serial != packet->serial)
        return true;
    switch (packet->op) {
    case NPI_CLOSED:
        fprintf(stderr, "nopenium-desktop: app surface=%u closed\n", app->id);
        close_view(app);
        return !app->shell;
    case NPI_FRAME_DONE:
        if (packet->a == app->pending)
            app->pending = 0;
        return true;
    case NPI_FOCUS:
        if (!packet->a)
            return events(app, &(nui_input){.action = NUI_WINDOW_BLUR});
        fprintf(stderr, "nopenium-desktop: surface=%u focused\n", app->id);
        return true;
    case NPI_POINTER: {
        static const uint32_t actions[] = {0, NUI_POINTER_MOVE, NUI_POINTER_DOWN, NUI_POINTER_UP};
        if (packet->c == 0 || packet->c > NPI_UP)
            return false;
        return events(app, &(nui_input){.action = actions[packet->c],
            .x = (int32_t)packet->a, .y = (int32_t)packet->b});
    }
    case NPI_KEY: {
        static const uint32_t keys[] = {0, NUI_KEY_TAB, NUI_KEY_ENTER, NUI_KEY_SPACE,
            NUI_KEY_BACKSPACE, NUI_KEY_DELETE, NUI_KEY_LEFT, NUI_KEY_RIGHT, NUI_KEY_HOME,
            NUI_KEY_END, NUI_KEY_SELECT_ALL};
        if (packet->a == 0 || packet->a > NPI_SELECT_ALL)
            return false;
        return events(app, &(nui_input){.action = NUI_KEY_DOWN, .key = keys[packet->a],
            .modifiers = ((packet->b & NPI_SHIFT) ? NUI_MOD_SHIFT : 0) |
                         ((packet->b & NPI_REPEAT) ? NUI_MOD_REPEAT : 0)});
    }
    case NPI_TEXT: {
        const char *end = memchr(packet->text, 0, sizeof(packet->text));
        return end && events(app, &(nui_input){.action = NUI_TEXT_COMMIT, .text = packet->text,
                                               .text_bytes = (uint32_t)(end - packet->text)});
    }
    default:
        return false;
    }
}

static bool redraw(desktop *app)
{
    uint64_t revision = nui_revision(app->ui);
    if (!app->ui || app->pending || app->painted == revision)
        return true;
    const void *pixels = NULL;
    if (!canvas_draw(&app->canvas, app->ui))
        return false;
    VkResult status = nui_vk_readback(app->vk, app->width, app->height, app->canvas.vertices, app->canvas.count, &pixels);
    if (status == VK_ERROR_DEVICE_LOST) {
        nui_vk_destroy(app->vk);
        app->vk = NULL;
        status = nui_vk_create_offscreen(VK_TRUE, &app->vk);
        if (status == VK_SUCCESS)
            status = nui_vk_readback(app->vk, app->width, app->height, app->canvas.vertices, app->canvas.count, &pixels);
    }
    if (status != VK_SUCCESS) {
        fprintf(stderr, "nopenium-desktop: Vulkan readback %d\n", status);
        return false;
    }
    int frame = npi_frame_file(pixels, app->width, app->height);
    if (frame < 0) {
        perror("nopenium-desktop: immutable frame");
        return false;
    }
    int sent = npi_send(app->socket, &(struct npi_message){.op = NPI_FRAME, .id = app->id, .serial = app->serial}, frame);
    close(frame);
    if (sent < 0)
        return false;
    app->pending = app->serial;
    app->painted = revision;
    return true;
}

int main(int argc, char **argv)
{
    if (argc != 3 || (strcmp(argv[2], "app") && strcmp(argv[2], "shell")))
        return 2;
    /* Opt-in packages enable the modern SDL-free app. The standard image
       continues to run the ABI 1 desktop acceptance application. */
    if (!strcmp(argv[2], "app") && access(NUI_ASSETS "/show-dark.app", R_OK) == 0 &&
        access("/bin/nopenium-showcase-npi", X_OK) == 0) {
        execl("/bin/nopenium-showcase-npi", "nopenium-showcase-npi", argv[1], argv[2], (char *)NULL);
        perror("nopenium-desktop: exec modern app");
        return 1;
    }
    char *end;
    errno = 0;
    long fd = strtol(argv[1], &end, 10);
    if (errno || *end || end == argv[1] || fd < 3 || fd > INT_MAX)
        return 2;
    desktop app = {.socket = (int)fd, .shell = !strcmp(argv[2], "shell")};
    bool alive = canvas_open(&app.canvas, FONT);
    VkResult status = alive ? nui_vk_create_offscreen(VK_TRUE, &app.vk) : VK_ERROR_INITIALIZATION_FAILED;
    if (status == VK_SUCCESS) {
        const VkPhysicalDeviceProperties *device = nui_vk_device(app.vk);
        fprintf(stderr, "nopenium-desktop: %s uid=%u Vulkan=%s type=%u\n",
                argv[2], (unsigned)geteuid(), device->deviceName, device->deviceType);
        alive = !app.shell || npi_send(app.socket, &(struct npi_message){.op = NPI_CREATE}, -1) > 0;
    } else {
        fprintf(stderr, "nopenium-desktop: initialize font/Vulkan (%d)\n", status);
        alive = false;
    }
    while (alive) {
        struct npi_message packet;
        int descriptor = -1;
        int result = npi_receive(app.socket, &packet, &descriptor);
        if (descriptor >= 0) {
            close(descriptor);
            alive = false;
            break;
        }
        if (result <= 0) {
            alive = result == 0;
            break;
        }
        alive = receive_event(&app, &packet) && redraw(&app);
    }
    close_view(&app);
    canvas_close(&app.canvas);
    nui_vk_destroy(app.vk);
    close(app.socket);
    return alive ? 0 : 1;
}
