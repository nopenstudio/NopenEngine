#include "nopenui/android.h"
#include "canvas.h"

#include <stdbool.h>
#include <stdlib.h>

struct nui_android {
    nui_document *document;
    ANativeWindow *window;
    nui_vk *renderer;
    preview_canvas canvas;
    uint32_t width, height;
    uint64_t painted;
    float scale;
    bool exposed;
};

static VkResult create_surface(void *window, VkInstance instance, VkSurfaceKHR *surface)
{
    const VkAndroidSurfaceCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
        .window = window
    };
    return vkCreateAndroidSurfaceKHR(instance, &info, NULL, surface);
}

VkResult nui_android_create(nui_document *document, const char *font, nui_android **out)
{
    if (!document || !font || !out) return VK_ERROR_INITIALIZATION_FAILED;
    nui_android *host = calloc(1, sizeof(*host));
    if (!host) return VK_ERROR_OUT_OF_HOST_MEMORY;
    if (!canvas_open(&host->canvas, font)) {
        free(host);
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    host->document = document;
    canvas_scale(&host->canvas, nui_document_ui(document), 1);
    *out = host;
    return VK_SUCCESS;
}

static void detach(nui_android *host)
{
    nui_vk_destroy(host->renderer);
    host->renderer = NULL;
    if (host->window) ANativeWindow_release(host->window);
    host->window = NULL;
}

void nui_android_destroy(nui_android *host)
{
    if (!host) return;
    detach(host);
    nui_set_text_metrics(nui_document_ui(host->document), NULL, NULL);
    canvas_close(&host->canvas);
    free(host);
}

VkResult nui_android_surface(nui_android *host, ANativeWindow *window,
                             uint32_t width, uint32_t height, float scale)
{
    if (!host) return VK_ERROR_INITIALIZATION_FAILED;
    if (!window || !width || !height) {
        detach(host);
        return VK_SUCCESS;
    }
    if (host->window != window) {
        detach(host);
        const char *extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
        const nui_vk_host surface = {window, 2, extensions, create_surface, VK_FALSE};
        ANativeWindow_acquire(window);
        VkResult result = nui_vk_create(&surface, &host->renderer);
        if (result != VK_SUCCESS) {
            ANativeWindow_release(window);
            return result;
        }
        host->window = window;
    }
    if (host->scale != scale) canvas_scale(&host->canvas, nui_document_ui(host->document), scale);
    if (nui_document_resize(host->document, width, height, scale) != NUI_OK) {
        detach(host);
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    host->width = width;
    host->height = height;
    host->scale = scale;
    host->exposed = true;
    nui_vk_resize(host->renderer);
    return VK_SUCCESS;
}

static VkResult draw_frame(nui_android *host, uint64_t monotonic_ms, VkBool32 paced,
                           nui_android_frame_state *state)
{
    if (!host || !state) return VK_ERROR_INITIALIZATION_FAILED;
    *state = (nui_android_frame_state){.wake_ms = UINT32_MAX};
    if (!host->renderer) return VK_SUCCESS;

    nui_context *ui = nui_document_ui(host->document);
    if (nui_document_animate(host->document, monotonic_ms)) state->flags |= NUI_ANDROID_FRAME_ACTIVE;
    state->wake_ms = nui_document_wake_ms(host->document);
    uint64_t revision = nui_revision(ui);
    if (host->exposed || revision != host->painted) {
        if (!canvas_draw_modern(&host->canvas, ui, host->width, host->height, 1, 1))
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        VkResult result = paced ? nui_vk_try_draw_shapes_v1(host->renderer, host->width, host->height,
                                                          host->canvas.shapes, host->canvas.shape_count)
                                : nui_vk_draw_shapes_v1(host->renderer, host->width, host->height,
                                                       host->canvas.shapes, host->canvas.shape_count);
        if (result == VK_NOT_READY) {
            state->flags |= NUI_ANDROID_FRAME_RETRY;
            return VK_SUCCESS;
        }
        if (result != VK_SUCCESS) {
            detach(host);
            return result;
        }
        host->painted = revision;
        host->exposed = false;
    }
    return VK_SUCCESS;
}

VkResult nui_android_frame(nui_android *host, uint64_t monotonic_ms, uint32_t *delay_ms)
{
    if (!delay_ms) return VK_ERROR_INITIALIZATION_FAILED;
    nui_android_frame_state state;
    VkResult result = draw_frame(host, monotonic_ms, VK_FALSE, &state);
    if (result == VK_SUCCESS) {
        if (state.flags & NUI_ANDROID_FRAME_RETRY) *delay_ms = 16;
        else *delay_ms = (state.flags & NUI_ANDROID_FRAME_ACTIVE) && state.wake_ms > 16 ? 16 : state.wake_ms;
    }
    return result;
}

VkResult nui_android_frame_v2(nui_android *host, uint64_t frame_time_ns, nui_android_frame_state *state)
{
    return draw_frame(host, frame_time_ns / UINT64_C(1000000), VK_TRUE, state);
}
