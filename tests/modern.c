#include "nopenui/modern.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"%d: %s\n",__LINE__,#c); exit(1); } } while (0)

static nui_handle add(nui_context *ui,nui_handle parent,nui_kind kind,nui_layout_options layout)
{
    nui_handle handle;
    CHECK(nui_node_create(ui,kind,&handle)==NUI_OK);
    CHECK(nui_set_layout(ui,handle,&layout)==NUI_OK);
    CHECK(nui_set_appearance(ui,handle,&(nui_appearance){
        .version=NUI_MODERN_VERSION,.corner={4,8,12,16},.shrink=1,.flags=NUI_ROUND_CLIP})==NUI_OK);
    CHECK((parent?nui_append(ui,parent,handle):nui_set_root(ui,handle))==NUI_OK);
    return handle;
}

static void click(nui_context *ui,float x,float y)
{
    CHECK(nui_dispatch(ui,&(nui_input){.action=NUI_POINTER_DOWN,.x=x,.y=y})==NUI_OK);
    CHECK(nui_dispatch(ui,&(nui_input){.action=NUI_POINTER_UP,.x=x,.y=y})==NUI_OK);
}

static int event(nui_context *ui,nui_handle source,nui_event_kind kind)
{
    nui_event value;
    int found=0;
    while(nui_poll(ui,&value)==NUI_OK)
        found|=value.source==source && value.kind==kind;
    return found;
}

typedef struct {nui_handle view,child;float scroll,bar;int clipped;} probe;
static void inspect(void *user,const nui_paint_item_v3 *entry)
{
    probe *state=user;
    if(entry->handle==state->view) {
        state->scroll=entry->scroll;
        state->bar=entry->scrollbar;
    }
    if(entry->handle==state->child)
        state->clipped=entry->rounded_count>0;
}

static void phase_one_layout(void)
{
    nui_context *ui;
    CHECK(nui_create(NUI_ABI_VERSION, &ui) == NUI_OK);
    nui_handle root = add(ui, 0, NUI_GRID, (nui_layout_options){.rows=2,.columns=4,.gap=8});
    nui_track rows[] = {{NUI_TRACK_PX, 45}, {NUI_TRACK_FR, 1}};
    nui_track cols[] = {{NUI_TRACK_PX, 40}, {NUI_TRACK_AUTO, 0}, {NUI_TRACK_FR, 1}, {NUI_TRACK_FR, 2}};
    CHECK(nui_grid_tracks(ui, root, rows, cols) == NUI_OK);
    CHECK(nui_safe_area(ui, &(nui_insets){10, 12, 14, 16}) == NUI_OK);
    add(ui, root, NUI_PANEL, (nui_layout_options){.column=1,.width=48});
    nui_handle first = add(ui, root, NUI_BUTTON, (nui_layout_options){.row=1,.column=2});
    nui_handle second = add(ui, root, NUI_BUTTON, (nui_layout_options){.row=1,.column=2});
    CHECK(nui_grid_span(ui, first, 1, 2) == NUI_OK);
    CHECK(nui_grid_span(ui, first, 2, 2) == NUI_INVALID);
    CHECK(nui_layer(ui, first, 4, 0) == NUI_OK);
    CHECK(nui_resize(ui, 400, 250, 1) == NUI_OK);
    nui_rect bounds, narrow;
    CHECK(nui_bounds(ui, first, &bounds) == NUI_OK && nui_bounds(ui, second, &narrow) == NUI_OK);
    CHECK(bounds.x == 114 && bounds.y == 65 && bounds.width == 272 && bounds.height == 169);
    CHECK(narrow.width == 88);
    click(ui, 120, 71);
    CHECK(event(ui, first, NUI_CLICK));
    CHECK(nui_layer(ui, first, -2, 0) == NUI_OK);
    click(ui, 120, 71);
    CHECK(event(ui, second, NUI_CLICK));

    CHECK(nui_node_destroy(ui, root) == NUI_OK);
    root = add(ui, 0, NUI_SCROLLVIEW, (nui_layout_options){.gap=4});
    first = add(ui, root, NUI_BUTTON, (nui_layout_options){.height=32});
    CHECK(nui_layer(ui, first, 0, 1) == NUI_OK);
    for (unsigned i = 0; i < 16; ++i)
        add(ui, root, NUI_BUTTON, (nui_layout_options){.height=32});
    nui_animate(ui, 1000);
    CHECK(nui_scroll(ui, 60, 50, 160) == NUI_OK);
    nui_animate(ui, 1225);
    nui_animate(ui, 1475);
    CHECK(nui_bounds(ui, first, &bounds) == NUI_OK && bounds.y == 12);
    click(ui, 30, 25);
    CHECK(event(ui, first, NUI_CLICK));
    nui_destroy(ui);
    puts("PASS Grid PX/AUTO/FR, span, safe insets, Z-index hit order and sticky header");
}

int main(void)
{
    phase_one_layout();
    nui_context *ui;
    CHECK(nui_create(NUI_ABI_VERSION,&ui)==NUI_OK);
    nui_handle root=add(ui,0,NUI_FLEX,(nui_layout_options){.padding=10,.gap=8});
    nui_handle toggle=add(ui,root,NUI_SWITCH,(nui_layout_options){.height=28,.width=54});
    nui_handle slider=add(ui,root,NUI_SLIDER,(nui_layout_options){.height=30,.width=180});
    nui_handle bar=add(ui,root,NUI_PROGRESS,(nui_layout_options){.height=8});
    nui_handle tabs=add(ui,root,NUI_TABS,(nui_layout_options){.height=36});
    add(ui,tabs,NUI_BUTTON,(nui_layout_options){0});
    add(ui,tabs,NUI_BUTTON,(nui_layout_options){0});
    nui_handle scroll=add(ui,root,NUI_SCROLLVIEW,(nui_layout_options){.grow=1,.padding=4,.gap=2});
    nui_handle row=0;
    for(unsigned i=0;i<18;++i) {
        nui_handle item=add(ui,scroll,NUI_BADGE,(nui_layout_options){.height=28});
        if(!i) row=item;
    }
    CHECK(nui_resize(ui,550,440,1)==NUI_OK);
    CHECK(!nui_animate(ui,1000));
    uint64_t revision=nui_revision(ui);
    CHECK(!nui_animate(ui,1500) && revision==nui_revision(ui));
    click(ui,25,24);
    float value;
    CHECK(event(ui,toggle,NUI_VALUE_CHANGED) && nui_get_value(ui,toggle,&value)==NUI_OK && value==1);
    CHECK(nui_animate(ui,1500) && nui_animate(ui,1590));
    CHECK(nui_get_animated_value(ui,toggle,&value)==NUI_OK && value>0 && value<1);
    CHECK(!nui_animate(ui,1750));
    CHECK(nui_get_animated_value(ui,toggle,&value)==NUI_OK && value==1);
    revision=nui_revision(ui);
    CHECK(!nui_animate(ui,2000) && revision==nui_revision(ui));

    click(ui,160,58);
    CHECK(event(ui,slider,NUI_VALUE_CHANGED));
    CHECK(nui_get_value(ui,slider,&value)==NUI_OK && value>.7f);
    CHECK(nui_set_value(ui,bar,value)==NUI_OK);
    CHECK(nui_set_value(ui,bar,NAN)==NUI_INVALID);
    CHECK(nui_set_value(ui,toggle,.6f)==NUI_INVALID);
    CHECK(nui_set_value(ui,tabs,2)==NUI_INVALID);
    click(ui,430,118);
    CHECK(event(ui,tabs,NUI_VALUE_CHANGED));
    CHECK(nui_get_value(ui,tabs,&value)==NUI_OK && value==1);

    probe state={.view=scroll,.child=row};
    CHECK(nui_visit_v3(ui,inspect,&state)==NUI_OK && state.clipped);
    CHECK(nui_scroll(ui,25,235,135)==NUI_OK && nui_animate(ui,2000));
    CHECK(nui_animate(ui,2080));
    CHECK(nui_visit_v3(ui,inspect,&state)==NUI_OK && state.scroll>0 && state.bar>0);
    CHECK(!nui_animate(ui,2800));
    CHECK(nui_visit_v3(ui,inspect,&state)==NUI_OK && state.bar==0);

    nui_appearance disabled={.version=NUI_MODERN_VERSION,.flags=NUI_DISABLED,.shrink=1};
    CHECK(nui_set_appearance(ui,toggle,&disabled)==NUI_OK);
    click(ui,25,24);
    CHECK(!event(ui,toggle,NUI_VALUE_CHANGED));
    CHECK(nui_set_visible(ui,row,0)==NUI_OK);
    CHECK(nui_node_destroy(ui,bar)==NUI_OK);
    CHECK(nui_get_value(ui,bar,&value)==NUI_INVALID_HANDLE);
    CHECK(nui_set_visible(ui,UINT64_MAX,1)==NUI_INVALID_HANDLE);
    for(unsigned i=0;i<400;++i) {
        float dpi=1+.25f*(i%3);
        CHECK(nui_resize(ui,550,440,dpi)==NUI_OK && nui_set_theme(ui,i%2)==NUI_OK);
        nui_animate(ui,3000+16*i);
        CHECK(nui_visit_v3(ui,inspect,&state)==NUI_OK);
    }
    CHECK(!nui_animate(ui,10000));
    nui_destroy(ui);
    puts("PASS modern Switch/Slider/Progress/Tabs, rounded ScrollView, inertia, disabled/stale handles and 400 theme/DPI changes");
    return 0;
}
