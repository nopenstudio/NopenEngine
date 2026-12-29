#define _POSIX_C_SOURCE 200809L
#include "canvas.h"
#include "internal.h"
#include "nopenui/document.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

int main(int argc, char **argv)
{
    CHECK(argc == 4);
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
    nui_vk_destroy(renderer);
    canvas_close(&canvas);
    return 0;
}
