#include "nopenui/icon.h"
#include "nopenui/vulkan.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return 0; \
    } \
} while (0)

enum { GRID = 9, MAX_SIZE = 72 };
static uint8_t coverage[MAX_SIZE * MAX_SIZE];
static uint8_t reference[GRID * MAX_SIZE * GRID * MAX_SIZE];

static uint8_t srgb(float linear)
{
    float encoded = linear <= .0031308f ? linear * 12.92f : 1.055f * powf(linear, 1 / 2.4f) - .055f;
    return (uint8_t)lroundf(encoded * 255);
}

static int software_grid(unsigned size, const char *preview)
{
    unsigned grid = GRID * size;
    CHECK(!nui_icon_get_path_v1(NUI_PATH_ICON_COUNT));
    CHECK(nui_icon_raster_v1(NUI_PATH_ICON_HOME, coverage, size, size - 1) == NUI_INVALID);
    for (unsigned i = 0; i < NUI_PATH_ICON_COUNT; ++i) {
        const nui_icon_path_v1 *path = nui_icon_get_path_v1((enum nui_path_icon)i);
        CHECK(path && path->version == 1 && path->count && path->count <= 32 && path->stroke_width == 1.75f);
        CHECK(nui_icon_raster_v1((enum nui_path_icon)i, coverage, size, size) == NUI_OK);
        unsigned x = (i % GRID) * size, y = (i / GRID) * size;
        unsigned visible = 0;
        for (unsigned row = 0; row < size; ++row)
            for (unsigned col = 0; col < size; ++col) {
                uint8_t alpha = coverage[row * size + col];
                reference[(y + row) * grid + x + col] = alpha;
                visible += alpha > 127;
            }
        CHECK(visible > size / 2);
    }
    if (preview) {
        FILE *file = fopen(preview, "wb");
        CHECK(file);
        int ok = fprintf(file, "P5\n%u %u\n255\n", grid, grid) > 0 &&
                 fwrite(reference, 1, (size_t)grid * grid, file) == (size_t)grid * grid;
        CHECK(!fclose(file) && ok);
    }
    return 1;
}

static int compare(nui_vk *vk, unsigned size, unsigned width, unsigned height)
{
    nui_vk_shape_v1 batch[NUI_PATH_ICON_COUNT];
    const unsigned grid = GRID * size;
    CHECK(software_grid(size, NULL));
    for (unsigned i = 0; i < NUI_PATH_ICON_COUNT; ++i) {
        const nui_icon_path_v1 *path = nui_icon_get_path_v1((enum nui_path_icon)i);
        float x = (i % GRID) * size, y = (i / GRID) * size;
        batch[i] = (nui_vk_shape_v1){
            .box = {x, y, size, size}, .clip = {0, 0, width, height},
            .radii = {NUI_VK_SHAPE_ICON_PATH_V1, path->stroke_width * .5f},
            .top = {1, 1, 1, 1}, .effect = {(float)path->first, (float)path->count}
        };
    }
    const void *pixels;
    CHECK(nui_vk_read_shapes_v1(vk, width, height, batch, NUI_PATH_ICON_COUNT, &pixels) == VK_SUCCESS);
    CHECK(nui_vk_draw_calls(vk) == 1);
    unsigned worst = 0;
    for (unsigned y = 0; y < grid; ++y)
        for (unsigned x = 0; x < grid; ++x) {
            unsigned error = (unsigned)abs(((const uint8_t *)pixels)[((size_t)y * width + x) * 4] -
                                           srgb(reference[y * grid + x] / 255.f));
            if (error > worst)
                worst = error;
        }
    printf("Icon SDF %u px, %ux%u: CPU/GPU max channel error=%u/255, draw_calls=1\n",
           size, width, height, worst);
    /* CPU A8 quantizes linear coverage before encoding to sRGB. */
    CHECK(worst <= 8);

    batch[0].top[0] = 0;
    nui_vk_damage_v1 damage;
    CHECK(nui_vk_read_shapes_damage_v1(vk, width, height, batch, NUI_PATH_ICON_COUNT,
                                      VK_FALSE, &pixels, &damage) == VK_SUCCESS);
    CHECK(damage.loaded && damage.rect.extent.width == size && damage.rect.extent.height == size);
    uint8_t partial[MAX_SIZE * MAX_SIZE * 4];
    for (unsigned y = 0; y < size; ++y)
        memcpy(partial + y * size * 4, (const uint8_t *)pixels + (size_t)y * width * 4, size * 4);
    CHECK(nui_vk_read_shapes_v1(vk, width, height, batch, NUI_PATH_ICON_COUNT, &pixels) == VK_SUCCESS);
    for (unsigned y = 0; y < size; ++y)
        CHECK(!memcmp(partial + y * size * 4, (const uint8_t *)pixels + (size_t)y * width * 4, size * 4));
    CHECK(nui_vk_read_shapes_damage_v1(vk, width, height, batch, NUI_PATH_ICON_COUNT,
                                      VK_FALSE, &pixels, &damage) == VK_SUCCESS);
    CHECK(!damage.rect.extent.width && !nui_vk_draw_calls(vk));
    return 1;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--software"))
        return software_grid(MAX_SIZE, argv[2]) ? (printf("PASS %u software A8 icons\n", NUI_PATH_ICON_COUNT), 0) : 1;
    if (argc != 1)
        return 2;

    nui_vk *vk = NULL;
    if (nui_vk_create_offscreen(VK_TRUE, &vk) != VK_SUCCESS)
        return 1;
    const unsigned sizes[] = {24, 30, 36, 48, 72};
    int ok = 1;
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(*sizes) && ok; ++i) {
        unsigned size = sizes[i], grid = GRID * size;
        ok = i == 4 ? compare(vk, size, 3840, 2160) : compare(vk, size, grid, grid);
    }
    nui_vk_destroy(vk);
    if (ok)
        printf("PASS %u analytic SDF icons, 100/125/150/200%%, 4K, LOAD_OP_LOAD pixel_diff=0, idle draw_calls=0\n",
               NUI_PATH_ICON_COUNT);
    return ok ? 0 : 1;
}
