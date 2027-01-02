#ifndef NOPENUI_VULKAN_H
#define NOPENUI_VULKAN_H

#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nui_vk nui_vk;
typedef struct {
    void *user;
    uint32_t extension_count;
    const char *const *extensions;
    /* The returned surface transfers to NopenUI on success. */
    VkResult (*surface)(void *, VkInstance, VkSurfaceKHR *);
    /* Use VK_FALSE for hardware acceptance runs. */
    VkBool32 allow_software;
} nui_vk_host;

typedef struct {
    float position[2], color[4], center_offset[2], half_size[2], radius, border_width;
} nui_vk_vertex;

/* The host is borrowed until create returns. The platform window must outlive
 * the renderer. Renderer calls are serialized on the UI thread. */
VkResult nui_vk_create(const nui_vk_host *host, nui_vk **out);
void nui_vk_destroy(nui_vk *renderer);
const VkPhysicalDeviceProperties *nui_vk_device(const nui_vk *renderer);
void nui_vk_resize(nui_vk *renderer);
/* width and height describe the pixel coordinate space of vertices.
 * VK_NOT_READY means retry with current window metrics. Any negative result
 * ends this renderer's frame loop. Destroy before reopening the surface/device. */
VkResult nui_vk_draw(nui_vk *renderer, uint32_t width, uint32_t height,
                     const nui_vk_vertex *vertices, uint32_t count);

/* Vulkan-only target. Pixels are tightly packed BGRA8 sRGB and borrowed until
 * the next call or destroy. On failure, destroy or recreate the renderer. */
VkResult nui_vk_create_offscreen(VkBool32 allow_software, nui_vk **out);
VkResult nui_vk_readback(nui_vk *, uint32_t width, uint32_t height,
                        const nui_vk_vertex *, uint32_t count, const void **pixels);

/* An icon uses a square box in physical pixels, top as its tint,
 * radii[1] as half the view-box stroke width and effect.xy as the
 * nui_icon_path_v1 first/count range. */
#define NUI_VK_SHAPE_ICON_PATH_V1 (-10.0f)

/* Version 1 analytic primitive batch. box/rounded boxes are x,y,w,h in
 * pixels; clip uses left,top,right,bottom. Negative radii[0] selects a hard
 * coverage quad (e.g. a glyph span). -2 selects a segment (radii[1]
 * is its radius, effect contains box-local endpoints), -3 a filled graph
 * segment (effect.xy are box-local y coordinates), -4 a highlight stripe
 * (effect.x is normalized time). A negative shadow opacity selects a colored
 * glow using the border color and Gaussian sigma. Zero width disables a
 * rounded clip. */
typedef struct {
    float box[4], clip[4], radii[4], top[4], bottom[4], border[4];
    float effect[4]; /* border width, top shine, Gaussian sigma, shadow opacity */
    float round_box1[4], round_radii1[4], round_box2[4], round_radii2[4];
} nui_vk_shape_v1;

/* Latest WSI CPU upload and command-recording time, excluding acquire/present wait. */
uint64_t nui_vk_encode_ns(const nui_vk *);
uint32_t nui_vk_draw_calls(const nui_vk *);
VkResult nui_vk_draw_shapes_v1(nui_vk *, uint32_t width, uint32_t height,
                              const nui_vk_shape_v1 *, uint32_t count);
/* Poll the in-flight fence and acquire a swapchain image without waiting.
 * Successful suboptimal presents can continue until a real resize/out-of-date. */
VkResult nui_vk_try_draw_shapes_v1(nui_vk *, uint32_t width, uint32_t height,
                                  const nui_vk_shape_v1 *, uint32_t count);
VkResult nui_vk_read_shapes_v1(nui_vk *, uint32_t width, uint32_t height,
                              const nui_vk_shape_v1 *, uint32_t count, const void **pixels);

typedef struct {
    VkRect2D rect;
    VkBool32 loaded;
} nui_vk_damage_v1;

/* Retains the previous on-device image. An unchanged batch submits no work.
 * A nonzero force_full invalidates pixel retention for this render. */
VkResult nui_vk_read_shapes_damage_v1(nui_vk *, uint32_t width, uint32_t height,
    const nui_vk_shape_v1 *, uint32_t count, VkBool32 force_full,
    const void **pixels, nui_vk_damage_v1 *damage);

/* Upload a linear RGBA8 MSDF texture once to an offscreen renderer. An
 * instance with radii[0] = -7 uses its effect as a normalized UV rectangle. */
VkResult nui_vk_load_msdf(nui_vk *, uint32_t width, uint32_t height, const uint8_t *rgba);

/* Upload an sRGB wallpaper once. Instances with radii[0] = -9 use effect
 * as a normalized UV rectangle, allowing a centered aspect-fill crop. */
VkResult nui_vk_load_wallpaper(nui_vk *, uint32_t width, uint32_t height, const uint8_t *rgba);

/* Cache a 4:1 downsampled Kawase blur of a scene prefix. Glass instances
 * use radii[0] -6, radius in radii[1], frame width/height in effect.xy,
 * and tint with mix amount in top. The prefix must contain ordinary shapes. */
VkResult nui_vk_read_glass_v1(nui_vk *, uint32_t width, uint32_t height,
    const nui_vk_shape_v1 *, uint32_t count, uint32_t backdrop_count, VkBool32 force_full,
    const void **pixels, nui_vk_damage_v1 *damage);

#ifdef __cplusplus
}
#endif
#endif
