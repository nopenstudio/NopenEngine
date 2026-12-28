#include "nopenui/vulkan.h"

#include <stdint.h>
#include <stdio.h>

static int test_shapes(nui_vk *renderer)
{
    const nui_vk_shape_v1 batch[] = {
        {.box={0,0,90,64},.clip={0,0,90,64},.radii={-1,-1,-1,-1},
         .top={.7f,.7f,.7f,1}},
        {.box={12,12,34,28},.clip={0,0,90,64},.radii={12,0,6,1},
         .top={0,.8f,.1f,1},.bottom={0,.2f,.1f,1},.border={1,1,1,1},
         .effect={1,.05f,3,.4f}},
        {.box={55,8,28,38},.clip={55,8,83,46},.radii={-1,-1,-1,-1},
         .top={1,0,0,1},.round_box1={55,8,28,38},.round_radii1={14,1,1,1},
         .round_box2={59,12,22,29},.round_radii2={2,4,10,2}}
    };
    const void *memory;
    if (nui_vk_read_shapes_v1(renderer,90,64,batch,3,&memory)!=VK_SUCCESS)
        return 0;
    const uint8_t *pixels=memory;
    const uint8_t *background=pixels+(2*90+2)*4, *shadow=pixels+(43*90+30)*4;
    const uint8_t *top=pixels+(17*90+29)*4, *bottom=pixels+(34*90+29)*4;
    const uint8_t *rounded=pixels+(13*90+13)*4, *square=pixels+(15*90+42)*4;
    const uint8_t *clip_corner=pixels+(26*90+57)*4, *clip_center=pixels+(23*90+68)*4;
    return shadow[0]<background[0] && top[1]>bottom[1] && rounded[2]>square[2] &&
           clip_corner[1]==background[1] && clip_center[2]==255 && clip_center[1]==0;
}

static int test_wallpaper(nui_vk *renderer)
{
    const uint8_t srgb[] = {32,0,0,255, 96,0,0,255, 160,0,0,255, 224,0,0,255};
    if (nui_vk_load_wallpaper(renderer, 4, 1, srgb) != VK_SUCCESS)
        return 0;
    const nui_vk_shape_v1 batch[] = {
        {.box={0,0,64,32},.clip={0,0,64,32},.radii={-9},.effect={.25f,0,.5f,1}},
        {.box={24,8,16,16},.clip={0,0,64,32},.radii={-6,4},.effect={64,32,0,0}}
    };
    const void *memory;
    nui_vk_damage_v1 damage;
    if (nui_vk_read_glass_v1(renderer, 64, 32, batch, 2, 1, VK_FALSE, &memory, &damage) != VK_SUCCESS)
        return 0;
    const uint8_t *pixels = memory;
    const uint8_t left = pixels[2], middle = pixels[(16*64+32)*4+2], right = pixels[(64-1)*4+2];
    if (!(left > 55 && left < middle && middle < right && right < 201) ||
        nui_vk_draw_calls(renderer) != 3)
        return 0;
    return nui_vk_read_glass_v1(renderer, 64, 32, batch, 2, 1, VK_FALSE, &memory, &damage) == VK_SUCCESS &&
           !damage.rect.extent.width && !nui_vk_draw_calls(renderer);
}

#ifdef __linux__
#include <dirent.h>
#include <errno.h>

static int fd_count(void)
{
    DIR *dir = opendir("/proc/self/fd");
    if (!dir)
        return -1;
    int count = -1; /* Exclude the directory descriptor. */
    errno = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)))
        if (entry->d_name[0] != '.')
            ++count;
    int error = errno;
    return closedir(dir) || error ? -1 : count;
}
#endif

int main(void)
{
#ifdef __linux__
    int before = fd_count();
#endif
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
    if (result == VK_SUCCESS && (!test_shapes(renderer) || !test_wallpaper(renderer)))
        result = VK_ERROR_UNKNOWN;
    nui_vk_destroy(renderer);
#ifdef __linux__
    int after = fd_count();
    printf("fds_before=%d fds_after=%d\n", before, after);
    if (before < 0 || before != after) {
        fprintf(stderr, "FAIL Vulkan descriptor lifetime\n");
        return 1;
    }
#endif
    if (result == VK_SUCCESS)
        puts("PASS Vulkan offscreen legacy pixels and analytic SDF radii, gradient, GPU shadow, rounded clips and retained wallpaper");
    else
        fprintf(stderr, "Vulkan offscreen readback failed (%d)\n", result);
    return result != VK_SUCCESS;
}
