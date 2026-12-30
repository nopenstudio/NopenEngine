#define _POSIX_C_SOURCE 200809L
#include "canvas.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Linux/glibc diagnostic executable only. Include dynamically linked font work. */
extern void *__libc_malloc(size_t);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
typedef struct { unsigned alloc, release; } counts;
static _Thread_local counts *active;
void *malloc(size_t n) {
    if (active) active->alloc++;
    return __libc_malloc(n);
}
void *calloc(size_t n, size_t size) {
    if (active) active->alloc++;
    return __libc_calloc(n, size);
}
void *realloc(void *p, size_t size) {
    if (active) active->alloc++;
    return __libc_realloc(p, size);
}
void free(void *p) {
    if (active && p) active->release++;
    __libc_free(p);
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s\n", #x); exit(1); } } while (0)
static double now_ms(void)
{
    struct timespec t;
    CHECK(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

int main(void)
{
    preview_canvas canvas = {0};
    nui_context *ui;
    nui_handle root, node;
    CHECK(nui_create(NUI_ABI_VERSION, &ui) == NUI_OK);
    CHECK(canvas_open(&canvas, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"));
    CHECK(canvas_bold_font(&canvas, "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"));
    CHECK(nui_node_create(ui, NUI_STACK, &root) == NUI_OK);
    CHECK(nui_set_root(ui, root) == NUI_OK);
    for (unsigned i = 0; i < 999; ++i) {
        CHECK(nui_node_create(ui, i < 10 ? NUI_TEXT : NUI_PANEL, &node) == NUI_OK);
        if (i < 10) {
            const char label[] = "Görev Listesi · Yapıldı";
            CHECK(nui_set_text(ui, node, label, sizeof(label)-1) == NUI_OK);
            if (i % 2)
                CHECK(nui_set_appearance(ui, node, &(nui_appearance){
                    .version = NUI_MODERN_VERSION, .flags = NUI_TEXT_BOLD
                }) == NUI_OK);
        }
        CHECK(nui_set_layout(ui, node, &(nui_layout_options){.height=i < 10 ? 32 : 1}) == NUI_OK);
        CHECK(nui_append(ui, root, node) == NUI_OK);
    }
    nui_vk *vk;
    CHECK(nui_vk_create_offscreen(VK_TRUE, &vk) == VK_SUCCESS);
    const float scales[] = {1.f, 1.f, 1.f, 1.25f, 1.5f, 1.f, 1.25f, 1.5f, 1.25f, 1.f};
    const unsigned total = (unsigned)(sizeof(scales) / sizeof(*scales));
    for (unsigned i = 0; i < total; ++i) {
        if (i == 5) {
            CHECK(canvas_msdf(&canvas, vk) == VK_SUCCESS);
            CHECK(nui_graph_push(ui, node, .51f) == NUI_OK);
            CHECK(nui_graph_push(ui, node, .72f) == NUI_OK);
            CHECK(nui_burst(ui, node, 350, 71) == NUI_OK);
            CHECK(nui_shimmer(ui, node, 320) == NUI_OK);
        }
        float scale = scales[i];
        counts c = {0};
        if (i >= 2) active = &c;
        nui_animate(ui, 16u * i);
        double start = now_ms();
        canvas_scale(&canvas, ui, scale);
        CHECK(nui_resize(ui, 1920+i, 1800, scale) == NUI_OK);
        nui_rect bounds;
        CHECK(nui_bounds(ui, node, &bounds) == NUI_OK);
        double elapsed = now_ms() - start;
        CHECK(canvas_draw_modern(&canvas, ui, 1920+i, 1800, 1, 1));
        active = NULL;
        if (i >= 2) {
            printf("nodes=1000 font=%s scale=%.2f layout_ms=%.6f instances=%u alloc_count=%u free_count=%u\n",
                   i < 5 ? "raster" : "msdf", scale, elapsed, canvas.shape_count, c.alloc, c.release);
            fflush(stdout);
            CHECK(c.alloc == 0 && c.release == 0);
            CHECK(elapsed < 1.0);
        }
    }
    nui_vk_destroy(vk);
    canvas_close(&canvas);
    nui_destroy(ui);
}
