#define _POSIX_C_SOURCE 200809L
#include "canvas.h"
#include "internal.h"
#include "nopenui/document.h"
#include "nopenui/icon.h"

#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef NUI_TEST_ALLOC
/* glibc measurement process. Sanitizers use their own allocation interceptors. */
extern void *__libc_malloc(size_t);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
static _Thread_local unsigned *tracked;
void *malloc(size_t n) { if (tracked) tracked[0]++; return __libc_malloc(n); }
void *calloc(size_t n, size_t size) { if (tracked) tracked[0]++; return __libc_calloc(n, size); }
void *realloc(void *p, size_t n) { if (tracked) tracked[0]++; return __libc_realloc(p, n); }
void free(void *p) { if (tracked && p) tracked[1]++; __libc_free(p); }
#endif

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #expr); exit(1); } } while (0)

static nui_handle by_label(nui_context *ui, const char *label)
{
    for (uint32_t i = 1; i < NUI_SLOTS; i++) {
        nui_handle handle = ui->nodes[i].id;
        if (!handle) continue;
        char actual[NUI_ACCESS_LABEL_LIMIT + 1];
        uint32_t length;
        if (nui_get_access_label(ui, handle, actual, sizeof(actual), &length) == NUI_OK && !strcmp(actual, label))
            return handle;
    }
    fprintf(stderr, "Missing control %s\n", label);
    exit(1);
}

static void input(nui_document *document, const nui_input *action)
{
    nui_status status = nui_document_input(document, action);
    if (status != NUI_OK) fprintf(stderr, "Document input %u: %s\n", status, nui_document_error(document));
    CHECK(status == NUI_OK);
}

static void click(nui_document *document, nui_handle control)
{
    nui_rect box;
    CHECK(nui_bounds(nui_document_ui(document), control, &box) == NUI_OK && box.width && box.height);
    nui_input action = {.action = NUI_POINTER_DOWN, .x = (box.x + box.width / 2) * 1.25f,
                        .y = (box.y + box.height / 2) * 1.25f};
    input(document, &action);
    action.action = NUI_POINTER_UP;
    input(document, &action);
}

static void text_is(nui_context *ui, nui_handle node, const char *expected)
{
    char text[NUI_TEXT_LIMIT + 1];
    uint32_t bytes;
    CHECK(nui_get_text(ui, node, text, sizeof(text), &bytes) == NUI_OK);
    CHECK(bytes == strlen(expected) && !strcmp(text, expected));
}

static nui_document *open_document(const char *app, const char *library, preview_canvas *canvas)
{
    nui_document *document;
    char diagnostic[512];
    nui_status status = nui_document_open(app, library, &document, diagnostic, sizeof(diagnostic));
    if (status != NUI_OK) fprintf(stderr, "%s\n", diagnostic);
    CHECK(status == NUI_OK);
    canvas_scale(canvas, nui_document_ui(document), 1.25f);
    CHECK(nui_document_resize(document, 800, 500, 1.25f) == NUI_OK);
    return document;
}

static void render(preview_canvas *canvas, nui_vk *renderer, nui_context *ui)
{
    const void *pixels;
    CHECK(canvas_draw_modern(canvas, ui, 800, 500, 1, 1));
    CHECK(nui_vk_read_shapes_v1(renderer, 800, 500, canvas->shapes, canvas->shape_count, &pixels) == VK_SUCCESS);
    CHECK(pixels && nui_vk_draw_calls(renderer) > 0);
}

static const void *snapshot(preview_canvas *canvas, nui_vk *renderer, nui_context *ui, nui_vk_damage_v1 *damage)
{
    const void *pixels;
#ifdef NUI_TEST_ALLOC
    unsigned counts[2] = {0};
    tracked = counts;
#endif
    CHECK(canvas_draw_modern(canvas, ui, 800, 500, 1, 1));
#ifdef NUI_TEST_ALLOC
    tracked = NULL;
    CHECK(!counts[0] && !counts[1]);
#endif
    CHECK(nui_vk_read_shapes_damage_v1(renderer, 800, 500, canvas->shapes, canvas->shape_count,
                                      VK_FALSE, &pixels, damage) == VK_SUCCESS);
    return pixels;
}

static void save_frame(const void *pixels, const char *filename)
{
    const char *directory = getenv("NUI_TEST_SCREENSHOTS");
    if (!directory) return;
    char path[4096];
    CHECK(snprintf(path, sizeof(path), "%s/%s.ppm", directory, filename) < (int)sizeof(path));
    FILE *file = fopen(path, "wb");
    CHECK(file);
    fprintf(file, "P6\n800 500\n255\n");
    for (uint32_t i = 0; i < 800 * 500; i++) {
        const uint8_t *bgra = (const uint8_t *)pixels + i * 4;
        const uint8_t rgb[] = {bgra[2], bgra[1], bgra[0]};
        CHECK(fwrite(rgb, 1, sizeof(rgb), file) == sizeof(rgb));
    }
    CHECK(fclose(file) == 0);
}

static uint32_t pump_counted(nui_document *document, uint64_t now)
{
#ifdef NUI_TEST_ALLOC
    unsigned counts[2] = {0};
    tracked = counts;
#endif
    uint32_t active = nui_document_animate(document, now);
#ifdef NUI_TEST_ALLOC
    tracked = NULL;
    CHECK(!counts[0] && !counts[1]);
#endif
    return active;
}

static void settle(nui_document *document, uint64_t base)
{
    bool active = false;
    for (uint32_t t = 0; t <= 1000; t += 50) active = pump_counted(document, base + t) != 0;
    CHECK(!active);
}

static void idle(nui_document *document, uint64_t now)
{
    nui_context *ui = nui_document_ui(document);
    uint64_t revision = nui_revision(ui);
    for (unsigned i = 1; i <= 8; i++)
        CHECK(!pump_counted(document, now + i * 33) && nui_revision(ui) == revision);
}

static void test_templates(char **argv, preview_canvas *canvas, nui_vk *renderer)
{
    nui_document *settings = open_document(argv[4], argv[1], canvas);
    nui_context *ui = nui_document_ui(settings);
    nui_handle toggle = by_label(ui, "Gece Kipi"), slider = by_label(ui, "Parlaklık"),
               select = by_label(ui, "Ölçek"), open = by_label(ui, "Önizleme"),
               modal = by_label(ui, "Tema Örneği"), fade = by_label(ui, "Açıklama");
    float value;
    CHECK(nui_get_value(ui, toggle, &value) == NUI_OK && value == 1);
    CHECK(nui_get_value(ui, slider, &value) == NUI_OK && value > .64f && value < .66f);
    CHECK(nui_read_icon_v1(ui, by_label(ui, "Ayar Simgesi")) == nui_icon_find_v1("settings"));
    click(settings, toggle);
    CHECK(nui_get_value(ui, toggle, &value) == NUI_OK && value == 0);
    click(settings, slider);
    CHECK(nui_get_value(ui, slider, &value) == NUI_OK && value == .5f);
    text_is(ui, select, "%125");
    click(settings, select);
    nui_handle option = nui_focused(ui);
    CHECK(option && option != select);
    text_is(ui, option, "%100");
    click(settings, option);
    text_is(ui, select, "%100");
    settle(settings, 10000);
    nui_vk_damage_v1 damage;
    const void *pixels = snapshot(canvas, renderer, ui, &damage);
    save_frame(pixels, "ayarlar");
    uint8_t *before = malloc(800 * 500 * 4);
    CHECK(before);
    click(settings, open);
    CHECK(pump_counted(settings, 12000));
    CHECK(nui_opacity(ui, modal) == 0 && nui_opacity(ui, fade) == 0);
    pixels = snapshot(canvas, renderer, ui, &damage);
    memcpy(before, pixels, 800 * 500 * 4);
    CHECK(pump_counted(settings, 12072));
    CHECK(nui_opacity(ui, modal) > 0 && nui_opacity(ui, modal) < 1);
    CHECK(nui_opacity(ui, fade) > 0 && nui_opacity(ui, fade) < nui_opacity(ui, modal));
    pixels = snapshot(canvas, renderer, ui, &damage);
    CHECK(memcmp(before, pixels, 800 * 500 * 4) && damage.loaded);
    memcpy(before, pixels, 800 * 500 * 4);
    save_frame(pixels, "ayarlar-hareket");
    CHECK(nui_vk_read_shapes_v1(renderer, 800, 500, canvas->shapes, canvas->shape_count, &pixels) == VK_SUCCESS);
    CHECK(!memcmp(before, pixels, 800 * 500 * 4));
    settle(settings, 12100);
    CHECK(nui_opacity(ui, modal) == 1 && nui_opacity(ui, fade) == 1);
    pixels = snapshot(canvas, renderer, ui, &damage);
    CHECK(memcmp(before, pixels, 800 * 500 * 4));
    save_frame(pixels, "ayarlar-modal");
    click(settings, by_label(ui, "Kapatma Düğmesi"));
    CHECK(nui_focused(ui) == open);
    settle(settings, 13200);
    snapshot(canvas, renderer, ui, &damage);
    idle(settings, 14200);
    snapshot(canvas, renderer, ui, &damage);
    CHECK(!damage.rect.extent.width && !nui_vk_draw_calls(renderer));
    free(before);
    nui_handle confirmation = by_label(ui, "Ayar Onayı");
    uint32_t confirmation_slot = nui_slot(ui, confirmation), modal_slot = nui_slot(ui, modal);
    click(settings, by_label(ui, "Değişiklikler"));
    CHECK(!(ui->nodes[confirmation_slot].modern.flags & NUI_HIDDEN));
    settle(settings, 14500);
    click(settings, by_label(ui, "İptal"));
    CHECK((ui->nodes[confirmation_slot].modern.flags & NUI_HIDDEN) &&
          (ui->nodes[modal_slot].modern.flags & NUI_HIDDEN));
    click(settings, by_label(ui, "Değişiklikler"));
    input(settings, &(nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_ESCAPE});
    CHECK(ui->nodes[confirmation_slot].modern.flags & NUI_HIDDEN);
    click(settings, by_label(ui, "Değişiklikler"));
    settle(settings, 15600);
    click(settings, by_label(ui, "Onayla"));
    CHECK((ui->nodes[confirmation_slot].modern.flags & NUI_HIDDEN) &&
          !(ui->nodes[modal_slot].modern.flags & NUI_HIDDEN));
    nui_document_close(settings);
    puts("PASS Onay Kutusu Diyaloğu: Onayla and İptal hooks");
    puts("PASS Ayarlar: Anahtar, Kaydırıcı, Seçim Kutusu, İkon, Modal Pencere, focus restored");
    puts("PASS Kayma & Belirme: different pixels, LOAD_OP_LOAD pixel_diff=0, idle frames=0");
#ifdef NUI_TEST_ALLOC
    puts("PASS hot document frames alloc_count=0 free_count=0");
#endif

    nui_document *files = open_document(argv[5], argv[1], canvas);
    ui = nui_document_ui(files);
    nui_handle search = by_label(ui, "Arama"), list = by_label(ui, "Son Dosyalar"),
               progress = by_label(ui, "Alan Kullanımı"), toast = by_label(ui, "Yenileme Bildirimi");
    CHECK(nui_get_value(ui, progress, &value) == NUI_OK && value > .63f && value < .65f);
    CHECK(!strcmp(ui->nodes[nui_slot(ui, search)].placeholder, "Dosya ara"));
    click(files, search);
    const char query[] = "Çizim";
    input(files, &(nui_input){.action = NUI_TEXT_COMMIT, .text = query, .text_bytes = sizeof(query)-1});
    text_is(ui, search, query);
    nui_handle filename = by_label(ui, "Dosya Adı");
    click(files, filename);
    input(files, &(nui_input){.action = NUI_TEXT_COMMIT, .text = query, .text_bytes = sizeof(query)-1});
    text_is(ui, filename, query);
    CHECK(!strcmp(ui->nodes[nui_slot(ui, filename)].placeholder, "Dosya adı düzenlendi"));
    nui_rect bounds;
    CHECK(nui_bounds(ui, list, &bounds) == NUI_OK);
    uint32_t slot = nui_slot(ui, list);
    CHECK(ui->nodes[slot].scroll_limit > 0);
    CHECK(nui_scroll(ui, (bounds.x + 10) * 1.25f, (bounds.y + 10) * 1.25f, 42) == NUI_OK);
    settle(files, 15000);
    CHECK(ui->nodes[slot].scroll.current > 0);
    click(files, by_label(ui, "Yenileme"));
    settle(files, 16100);
    CHECK(!(ui->nodes[nui_slot(ui, toast)].modern.flags & NUI_HIDDEN));
    CHECK(nui_document_wake_ms(files) == 1800);
    pixels = snapshot(canvas, renderer, ui, &damage);
    save_frame(pixels, "dosyalar-bildirim");
    idle(files, 17100);
    settle(files, 18900);
    CHECK(ui->nodes[nui_slot(ui, toast)].modern.flags & NUI_HIDDEN);
    CHECK(nui_document_wake_ms(files) == UINT32_MAX);
    idle(files, 19900);
    nui_document_close(files);
    puts("PASS Dosyalar: input, list scroll, progress, toast expiry and idle frames=0");
}

int main(int argc, char **argv)
{
    CHECK(argc == 4 || argc == 6);
    preview_canvas canvas = {0};
    CHECK(canvas_open(&canvas, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"));
    nui_vk *renderer;
    CHECK(nui_vk_create_offscreen(VK_TRUE, &renderer) == VK_SUCCESS);
    nui_document *recipe = open_document(argv[2], argv[1], &canvas);
    nui_context *ui = nui_document_ui(recipe);
    nui_handle window = by_label(ui, "Ana Ekran"), table = by_label(ui, "Reçete"), save = by_label(ui, "Kaydet");
    uint32_t table_slot = nui_slot(ui, table);
    CHECK(ui->nodes[table_slot].parent == nui_slot(ui, window));
    CHECK(ui->nodes[nui_slot(ui, save)].parent == nui_slot(ui, window));
    CHECK(ui->nodes[table_slot].child_count == 1);
    text_is(ui, ui->nodes[ui->nodes[table_slot].first].id, "");
    nui_rect bounds;
    CHECK(nui_bounds(ui, table, &bounds) == NUI_OK && bounds.width == 60 && bounds.height == 120);
    CHECK(bounds.x == 568 && bounds.y == 268);
    render(&canvas, renderer, ui);
    click(recipe, save);
    text_is(ui, save, "Kaydedildi");
    render(&canvas, renderer, ui);
    printf("PASS Reçete: automatic parent links, 60×120 DIP bottom-right table, [[]], and Kaydet event\n");
    nui_document_close(recipe);

    nui_document *chat = open_document(argv[3], argv[1], &canvas);
    ui = nui_document_ui(chat);
    nui_handle message = by_label(ui, "Mesaj"), stream = by_label(ui, "Akış"), send = by_label(ui, "Gönder");
    uint32_t stream_slot = nui_slot(ui, stream);
    render(&canvas, renderer, ui);
    click(chat, send);
    CHECK(ui->nodes[stream_slot].child_count == 0);
    const char *messages[] = {"İlk mesaj", "İkinci mesaj"};
    for (uint32_t i = 0; i < 2; i++) {
        click(chat, message);
        input(chat, &(nui_input){.action = NUI_TEXT_COMMIT, .text = messages[i], .text_bytes = (uint32_t)strlen(messages[i])});
        CHECK(!strcmp(ui->nodes[nui_slot(ui, message)].placeholder, "Yeni mesaj"));
        text_is(ui, send, i == 0 ? "Gönder" : "Gönderildi");
        click(chat, send);
        text_is(ui, message, "");
        text_is(ui, send, "Gönderildi");
        text_is(ui, ui->nodes[ui->nodes[stream_slot].last].id, messages[i]);
        CHECK(ui->nodes[stream_slot].child_count == i + 1);
    }
    text_is(ui, ui->nodes[ui->nodes[stream_slot].first].id, messages[0]);
    nui_animate(ui, 1000);
    uint64_t time = 2000;
    while (nui_animate(ui, time) && time < 2500) time += 25;
    render(&canvas, renderer, ui);
    uint64_t painted = nui_revision(ui);
    unsigned idle_frames = 0;
    for (unsigned i = 1; i <= 8; i++) {
        struct timespec interval = {.tv_nsec = 32000000};
        nanosleep(&interval, NULL);
        if (nui_animate(ui, time + 32 * i) || nui_revision(ui) != painted) idle_frames++;
    }
    CHECK(idle_frames == 0);
    printf("PASS Sohbet: two UTF-8 messages, change event, retained UI state and history, idle frames=%u\n", idle_frames);
    nui_document_close(chat);
    if (argc == 6) {
        CHECK(canvas_bold_font(&canvas, "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"));
        CHECK(canvas_msdf(&canvas, renderer) == VK_SUCCESS);
        test_templates(argv, &canvas, renderer);
    }
    nui_vk_destroy(renderer);
    canvas_close(&canvas);
    return 0;
}
