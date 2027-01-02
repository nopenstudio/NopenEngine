#ifndef NOPENUI_ANDROID_H
#define NOPENUI_ANDROID_H

#include <android/native_window.h>
#include "nopenui/document.h"
#include "nopenui/vulkan.h"

#ifdef __cplusplus
extern "C" {
#endif

/* All calls belong to the same UI thread. The renderer borrows the document. */
typedef struct nui_android nui_android;
VkResult nui_android_create(nui_document *, const char *font, nui_android **);
void nui_android_destroy(nui_android *);
/* NULL releases the surface. A non-null window is retained until detach. */
VkResult nui_android_surface(nui_android *, ANativeWindow *, uint32_t width, uint32_t height, float scale);
/* Returns how long to wait for the next frame. UINT32_MAX means wait for input. */
VkResult nui_android_frame(nui_android *, uint64_t monotonic_ms, uint32_t *delay_ms);

enum { NUI_ANDROID_FRAME_ACTIVE = 1u, NUI_ANDROID_FRAME_RETRY = 2u };
typedef struct {
    uint32_t flags;
    uint32_t wake_ms; /* Deadline for document timers. UINT32_MAX means none. */
} nui_android_frame_state;

/* A vsync-paced frame. GPU backpressure is retried on a later vsync. */
VkResult nui_android_frame_v2(nui_android *, uint64_t frame_time_ns, nui_android_frame_state *);

#ifdef __cplusplus
}
#endif
#endif
