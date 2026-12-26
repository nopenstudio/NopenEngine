#include "nopenui/vulkan.h"

#include <stdint.h>
#include <stdio.h>

int main(void)
{
    nui_vk *renderer = NULL;
    VkResult result = nui_vk_create_offscreen(VK_TRUE, &renderer);
    if (result != VK_SUCCESS) {
        fprintf(stderr, "Vulkan offscreen initialization %d\n", result);
        return 1;
    }
    const unsigned points[6][2] = {{0, 0}, {16, 0}, {0, 16}, {16, 0}, {16, 16}, {0, 16}};
    nui_vk_vertex quad[6];
    for (unsigned i = 0; i < 6; ++i)
        quad[i] = (nui_vk_vertex){.position = {points[i][0], points[i][1]},
                                 .color = {1, 0, 0, 1}, .radius = -1};
    const void *pixels = NULL;
    for (uint32_t width = 24; width <= 32; width += 8) {
        result = nui_vk_readback(renderer, width, 24, quad, 6, &pixels);
        if (result != VK_SUCCESS)
            break;
        const uint8_t *bytes = pixels;
        const uint8_t *red = bytes + (4 * width + 4) * 4, *black = bytes + (20 * width + 20) * 4;
        if (red[0] || red[1] || red[2] != 255 || red[3] != 255 ||
            black[0] || black[1] || black[2] || black[3] != 255) {
            result = VK_ERROR_UNKNOWN;
            break;
        }
    }
    nui_vk_destroy(renderer);
    if (result == VK_SUCCESS)
        puts("PASS Vulkan offscreen BGRA8 readback, resize and pixel verification");
    else
        fprintf(stderr, "Vulkan offscreen readback failed (%d)\n", result);
    return result != VK_SUCCESS;
}
