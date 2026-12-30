#include "nopenui/ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); } } while (0)

static nui_handle add(nui_context *ui, nui_handle parent, nui_kind kind, nui_layout_options layout)
{
    nui_handle node;
    CHECK(nui_node_create(ui, kind, &node) == NUI_OK);
    CHECK(nui_set_layout(ui, node, &layout) == NUI_OK);
    CHECK((parent ? nui_append(ui, parent, node) : nui_set_root(ui, node)) == NUI_OK);
    return node;
}

static void rect(nui_context *ui, nui_handle node, float x, float y, float width, float height)
{
    nui_rect box;
    CHECK(nui_bounds(ui, node, &box) == NUI_OK);
    CHECK(fabsf(box.x - x) < .01f && fabsf(box.y - y) < .01f);
    CHECK(fabsf(box.width - width) < .01f && fabsf(box.height - height) < .01f);
}

static void input(nui_context *ui, nui_input data)
{
    CHECK(nui_dispatch(ui, &data) == NUI_OK);
}

static void expect(nui_context *ui, nui_event_kind kind, nui_handle source)
{
    nui_event event;
    CHECK(nui_poll(ui, &event) == NUI_OK && event.kind == kind && event.source == source);
}

static void empty(nui_context *ui)
{
    nui_event event;
    CHECK(nui_poll(ui, &event) == NUI_EMPTY);
}

static void layout_test(void)
{
    nui_context *ui;
    CHECK(nui_create(NUI_ABI_VERSION, &ui) == NUI_OK);
    nui_handle root = add(ui, 0, NUI_STACK, (nui_layout_options){.padding = 10, .gap = 5});
    nui_handle header = add(ui, root, NUI_PANEL, (nui_layout_options){.height = 20});
    nui_handle grid = add(ui, root, NUI_GRID, (nui_layout_options){.columns = 2, .gap = 4, .grow = 1});
    nui_handle first = add(ui, grid, NUI_TEXT, (nui_layout_options){.width = 36});
    nui_handle second = add(ui, grid, NUI_TEXT, (nui_layout_options){.column = 1});
    CHECK(nui_resize(ui, 320, 200, 2) == NUI_OK);
    rect(ui, root, 0, 0, 160, 100);
    rect(ui, header, 10, 10, 140, 20);
    rect(ui, grid, 10, 35, 140, 55);
    rect(ui, first, 10, 35, 36, 55);
    rect(ui, second, 100, 35, 50, 55);
    CHECK(nui_set_layout(ui, grid, &(nui_layout_options){.columns = 1}) == NUI_INVALID);
    CHECK(nui_resize(ui, 240, 120, 1.5f) == NUI_OK);
    rect(ui, root, 0, 0, 160, 80);
    rect(ui, grid, 10, 35, 140, 35);
    uint64_t revision = nui_revision(ui);
    CHECK(nui_resize(ui, 240, 120, 1.5f) == NUI_OK && nui_revision(ui) == revision);
    CHECK(nui_resize(ui, 240, 120, NAN) == NUI_INVALID);
    CHECK(nui_set_theme(ui, NUI_LIGHT) == NUI_OK && nui_revision(ui) != revision);
    nui_destroy(ui);
    puts("PASS headless measure/arrange, grid, stack, DPI and dirty revision");
}

static void verify_text(nui_context *ui, nui_handle textbox, const char *expected)
{
    char text[NUI_TEXT_LIMIT + 1u];
    uint32_t bytes = 0;
    CHECK(nui_get_text(ui, textbox, text, sizeof(text), &bytes) == NUI_OK);
    CHECK(bytes == strlen(expected) && !strcmp(text, expected));
}

static void paint_check(void *user, const nui_paint_item *item)
{
    int *seen = user;
    if (item->kind == NUI_TEXTBOX) {
        CHECK(item->focused && item->preedit_bytes == strlen("ğ") && !memcmp(item->preedit, "ğ", item->preedit_bytes));
        CHECK(item->text_bytes == strlen("İzmir") && item->caret_byte == strlen("İzmir"));
        ++*seen;
    }
}

static void input_test(void)
{
    nui_context *ui;
    CHECK(nui_create(NUI_ABI_VERSION, &ui) == NUI_OK);
    nui_handle root = add(ui, 0, NUI_STACK, (nui_layout_options){.gap = 4});
    nui_handle button = add(ui, root, NUI_BUTTON, (nui_layout_options){.height = 30});
    nui_handle textbox = add(ui, root, NUI_TEXTBOX, (nui_layout_options){.height = 40});
    CHECK(nui_resize(ui, 400, 300, 2) == NUI_OK);
    input(ui, (nui_input){.action = NUI_POINTER_DOWN, .x = 10, .y = 20});
    expect(ui, NUI_FOCUS_IN, button);
    input(ui, (nui_input){.action = NUI_POINTER_UP, .x = 10, .y = 100});
    empty(ui);
    input(ui, (nui_input){.action = NUI_POINTER_DOWN, .x = 10, .y = 20});
    input(ui, (nui_input){.action = NUI_POINTER_UP, .x = 10, .y = 20});
    expect(ui, NUI_CLICK, button);
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_SPACE, .modifiers = NUI_MOD_REPEAT});
    empty(ui);
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_ENTER});
    expect(ui, NUI_CLICK, button);
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_TAB});
    expect(ui, NUI_FOCUS_OUT, button);
    expect(ui, NUI_FOCUS_IN, textbox);
    input(ui, (nui_input){.action = NUI_TEXT_COMMIT, .text = "İzmir", .text_bytes = sizeof("İzmir") - 1});
    expect(ui, NUI_CHANGED, textbox);
    input(ui, (nui_input){.action = NUI_TEXT_PREEDIT, .text = "ğ", .text_bytes = sizeof("ğ") - 1});
    empty(ui);
    int seen = 0;
    CHECK(nui_visit(ui, paint_check, &seen) == NUI_OK && seen == 1);
    input(ui, (nui_input){.action = NUI_TEXT_COMMIT, .text = "ğ", .text_bytes = sizeof("ğ") - 1});
    expect(ui, NUI_CHANGED, textbox);
    verify_text(ui, textbox, "İzmirğ");
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_ENTER});
    expect(ui, NUI_SUBMIT, textbox);
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_BACKSPACE});
    expect(ui, NUI_CHANGED, textbox);
    verify_text(ui, textbox, "İzmir");
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_HOME});
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_DELETE});
    expect(ui, NUI_CHANGED, textbox);
    verify_text(ui, textbox, "zmir");
    static const char invalid[] = {(char)0xed, (char)0xa0, (char)0x80};
    CHECK(nui_dispatch(ui, &(nui_input){.action = NUI_TEXT_COMMIT, .text = invalid,
                                       .text_bytes = sizeof(invalid)}) == NUI_INVALID);
    empty(ui);
    verify_text(ui, textbox, "zmir");
    uint32_t bytes = 0;
    char tiny[2] = {'x', 0};
    CHECK(nui_get_text(ui, textbox, tiny, sizeof(tiny), &bytes) == NUI_SMALL_BUFFER);
    CHECK(bytes == 4 && tiny[0] == 'x');
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_TAB, .modifiers = NUI_MOD_SHIFT});
    expect(ui, NUI_FOCUS_OUT, textbox);
    expect(ui, NUI_FOCUS_IN, button);
    for (unsigned i = 0; i < 128; ++i)
        input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_SPACE});
    CHECK(nui_dispatch(ui, &(nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_SPACE}) == NUI_LIMIT);
    for (unsigned i = 0; i < 128; ++i)
        expect(ui, NUI_CLICK, button);
    input(ui, (nui_input){.action = NUI_WINDOW_BLUR});
    expect(ui, NUI_FOCUS_OUT, button);
    CHECK(nui_focused(ui) == 0);
    empty(ui);
    nui_destroy(ui);
    puts("PASS headless pointer capture, keyboard, focus, backpressure, UTF-8 and IME preedit");
}

static void selection_test(void)
{
    nui_context *ui;
    CHECK(nui_create(NUI_ABI_VERSION, &ui) == NUI_OK);
    nui_handle entry = add(ui, 0, NUI_TEXTBOX, (nui_layout_options){0});
    CHECK(nui_resize(ui, 320, 150, 1.25f) == NUI_OK);
    CHECK(nui_set_text(ui, entry, "İğdır", sizeof("İğdır") - 1) == NUI_OK);
    CHECK(nui_set_access_label(ui, entry, "Not başlığı", sizeof("Not başlığı") - 1) == NUI_OK);
    char label[NUI_ACCESS_LABEL_LIMIT + 1];
    uint32_t length;
    CHECK(nui_get_access_label(ui, entry, label, sizeof(label), &length) == NUI_OK);
    CHECK(length == strlen("Not başlığı") && !strcmp(label, "Not başlığı"));
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_TAB});
    expect(ui, NUI_FOCUS_IN, entry);
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_HOME});
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_RIGHT, .modifiers = NUI_MOD_SHIFT});
    uint32_t start, end;
    CHECK(nui_get_selection(ui, entry, &start, &end) == NUI_OK && start == 0 && end == 2);
    input(ui, (nui_input){.action = NUI_TEXT_PREEDIT, .text = "ş", .text_bytes = sizeof("ş") - 1});
    verify_text(ui, entry, "İğdır");
    input(ui, (nui_input){.action = NUI_TEXT_COMMIT, .text = "ş", .text_bytes = sizeof("ş") - 1});
    expect(ui, NUI_CHANGED, entry);
    verify_text(ui, entry, "şğdır");
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_SELECT_ALL});
    input(ui, (nui_input){.action = NUI_KEY_DOWN, .key = NUI_KEY_BACKSPACE});
    expect(ui, NUI_CHANGED, entry);
    verify_text(ui, entry, "");
    CHECK(nui_get_selection(ui, entry, &start, &end) == NUI_OK && start == 0 && end == 0);
    CHECK(nui_viewport(NUI_VIEW_AUTO, 400) == NUI_VIEW_PHONE);
    CHECK(nui_viewport(NUI_VIEW_AUTO, 820) == NUI_VIEW_TABLET);
    CHECK(nui_viewport(NUI_VIEW_AUTO, 1024) == NUI_VIEW_PC);
    CHECK(nui_viewport(NUI_VIEW_PC, 320) == NUI_VIEW_PC);
    nui_destroy(ui);
    puts("PASS UTF-8 selection, IME replacement, accessible label and viewport policy");
}

static void handle_test(void)
{
    nui_context *ui = NULL, *other;
    CHECK(nui_create(77, &ui) == NUI_INVALID && !ui);
    CHECK(nui_create(NUI_ABI_VERSION, &ui) == NUI_OK && nui_create(NUI_ABI_VERSION, &other) == NUI_OK);
    nui_handle root = add(ui, 0, NUI_PANEL, (nui_layout_options){0});
    nui_handle a, b;
    CHECK(nui_node_create(ui, NUI_PANEL, &a) == NUI_OK);
    CHECK(nui_node_create(ui, NUI_PANEL, &b) == NUI_OK);
    CHECK(nui_append(ui, a, b) == NUI_OK && nui_append(ui, b, a) == NUI_INVALID);
    CHECK(nui_append(ui, root, a) == NUI_OK && nui_append(ui, root, b) == NUI_INVALID);
    nui_handle foreign = add(other, 0, NUI_PANEL, (nui_layout_options){0});
    CHECK(nui_append(ui, root, foreign) == NUI_INVALID_HANDLE);
    CHECK(nui_node_destroy(ui, root) == NUI_OK && nui_node_destroy(ui, root) == NUI_INVALID_HANDLE);
    CHECK(nui_node_destroy(ui, 0) == NUI_INVALID_HANDLE && nui_node_destroy(ui, UINT64_MAX) == NUI_INVALID_HANDLE);
    CHECK(nui_node_destroy(ui, b) == NUI_INVALID_HANDLE);
    root = add(ui, 0, NUI_PANEL, (nui_layout_options){0});
    CHECK(nui_append(ui, root, a) == NUI_INVALID_HANDLE);
    for (unsigned i = 0; i < 2500; ++i) {
        nui_handle text = add(ui, root, NUI_TEXTBOX, (nui_layout_options){0});
        CHECK(nui_set_text(ui, text, "İğdır", sizeof("İğdır") - 1) == NUI_OK);
        CHECK(nui_node_destroy(ui, text) == NUI_OK);
        CHECK(nui_set_text(ui, text, "eski", 4) == NUI_INVALID_HANDLE);
    }
    nui_handle last = root;
    for (unsigned depth = 1; depth < 32; ++depth)
        last = add(ui, last, NUI_PANEL, (nui_layout_options){0});
    CHECK(nui_node_create(ui, NUI_PANEL, &a) == NUI_OK && nui_append(ui, last, a) == NUI_LIMIT);
    nui_destroy(other);
    nui_destroy(ui);
    puts("PASS context isolation, invalid/stale handles, tree limits and 2500 create/destroy cycles");
}

int main(void)
{
    CHECK(nui_abi_version() == NUI_ABI_VERSION);
    layout_test();
    input_test();
    selection_test();
    handle_test();
    return 0;
}
