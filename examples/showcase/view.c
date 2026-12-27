#include "view.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define AP(t,r,f) ((nui_appearance){.version=NUI_MODERN_VERSION,.tone=(t),.corner={r,r,r,r},.flags=(f),.shrink=1})

static const char *const note_rows[] = {
    "İzmir — ışık, çığ ve özgürlük", "Toplantı notları", "Öğleden sonra yapılacaklar",
    "Tasarım geri bildirimleri", "Yeni sürüm kontrol listesi", "Türkçe glifler — İ ı Ğ ğ Ş ş Ç ç Ö ö Ü ü",
    "Haftalık plan", "Pencere davranışı", "Dosya düzeni", "Yarın için fikirler",
    "Kısa yollar", "Tema denemeleri", "Çalışma günlüğü", "Görev özetleri"
};

static nui_handle add(showcase *app, nui_handle parent, nui_kind kind, const char *text,
                      nui_layout_options layout, nui_appearance appearance)
{
    if (app->failed)
        return 0;
    nui_handle handle = 0;
    if (nui_node_create(app->ui, kind, &handle) != NUI_OK ||
        nui_set_layout(app->ui, handle, &layout) != NUI_OK ||
        nui_set_appearance(app->ui, handle, &appearance) != NUI_OK ||
        (text && nui_set_text(app->ui, handle, text, (uint32_t)strlen(text)) != NUI_OK) ||
        (text && strlen(text) <= NUI_ACCESS_LABEL_LIMIT &&
         nui_set_access_label(app->ui, handle, text, (uint32_t)strlen(text)) != NUI_OK) ||
        (parent ? nui_append(app->ui, parent, handle) : nui_set_root(app->ui, handle)) != NUI_OK)
        app->failed = 1;
    return handle;
}

static nui_handle label(showcase *app, nui_handle parent, const char *text, uint32_t role, float height, float grow)
{
    nui_appearance style = AP(NUI_TONE_AUTO,0,NUI_ELLIPSIS);
    style.typography = role;
    return add(app,parent,NUI_TEXT,text,(nui_layout_options){.height=height,.grow=grow},style);
}

static nui_handle bar(showcase *app, nui_handle parent, float height, float gap)
{
    return add(app,parent,NUI_FLEX,NULL,(nui_layout_options){.height=height,.gap=gap,.direction=NUI_HORIZONTAL},
               AP(NUI_TONE_AUTO,0,0));
}

static nui_handle badge(showcase *app, nui_handle parent, const char *label_text, float width, uint32_t tone)
{
    nui_appearance style = AP(tone,12,NUI_ELLIPSIS);
    style.typography = NUI_LABEL;
    return add(app,parent,NUI_BADGE,label_text,(nui_layout_options){.width=width,.height=28},style);
}

static nui_handle button(showcase *app, nui_handle parent, const char *text, float width, float height,
                         uint32_t variant, uint32_t flags)
{
    nui_appearance style = AP(NUI_TONE_AUTO,9,NUI_ELLIPSIS | flags);
    style.variant = variant;
    return add(app,parent,NUI_BUTTON,text,(nui_layout_options){.width=width,.height=height},style);
}

static nui_handle switch_row(showcase *app, nui_handle parent, const char *text)
{
    nui_handle row = bar(app,parent,35,12);
    label(app,row,text,NUI_BODY,0,1);
    nui_handle toggle = add(app,row,NUI_SWITCH,NULL,(nui_layout_options){.width=53,.height=29},AP(NUI_TONE_AUTO,14,0));
    if (nui_set_access_label(app->ui,toggle,text,(uint32_t)strlen(text)) != NUI_OK)
        app->failed = 1;
    return toggle;
}

static int bind(showcase *app, unsigned index, const char *assets, const char *name, nui_script_binding_v2 binding)
{
    char path[1024], diagnostic[512] = {0};
    int size = snprintf(path,sizeof(path),"%s/%s.app",assets,name);
    if (size < 0 || (size_t)size >= sizeof(path))
        return 0;
    nui_status status = nui_script_open_v2(app->ui,&binding,path,&app->script[index],diagnostic,sizeof(diagnostic));
    if (status == NUI_OK)
        return 1;
    fprintf(stderr,"NopenScript %s (%u): %s\n",name,status,diagnostic);
    return 0;
}

static int text(showcase *app, nui_handle node, const char *value)
{
    return nui_set_text(app->ui,node,value,(uint32_t)strlen(value)) == NUI_OK;
}

static int category(showcase *app)
{
    float value;
    if (nui_get_value(app->ui,app->tabs,&value) != NUI_OK)
        return 0;
    unsigned shown = 0;
    for (unsigned i = 0; i < COUNT(note_rows); ++i) {
        int pinned = i % 4 == 0 && !(i == 0 && app->latest[0]);
        int archived = i >= 11;
        int visible = value == 0 ? !archived : value == 1 ? pinned : archived;
        if (nui_set_visible(app->ui,app->row_controls[i],(uint32_t)visible) != NUI_OK)
            return 0;
        shown += visible;
    }
    char count[24];
    snprintf(count,sizeof(count),"%u not",shown);
    return text(app,app->note_badge,count);
}

int showcase_open(showcase *app, const char *assets)
{
    if (nui_create(NUI_ABI_VERSION,&app->ui) != NUI_OK)
        return 0;
    nui_handle root = add(app,0,NUI_FLEX,NULL,(nui_layout_options){.padding=24},AP(NUI_TONE_CANVAS,0,0));
    nui_appearance frame = AP(NUI_TONE_SURFACE,19,NUI_GRADIENT | NUI_HIGHLIGHT | NUI_ROUND_CLIP);
    frame.elevation = 3;
    frame.corner[2] = frame.corner[3] = 14;
    app->window = add(app,root,NUI_FLEX,NULL,(nui_layout_options){.grow=1,.padding=18,.gap=16},frame);
    app->chrome = bar(app,app->window,37,9);
    badge(app,app->chrome,"N",36,NUI_TONE_ACCENT);
    label(app,app->chrome,"Nopenium",NUI_HEADING,0,1);
    app->minimize = button(app,app->chrome,"–",38,34,NUI_GHOST,0);
    app->close = button(app,app->chrome,"×",38,34,NUI_DANGER,0);
    nui_set_access_label(app->ui,app->minimize,"Simge durumuna küçült",sizeof("Simge durumuna küçült")-1);
    nui_set_access_label(app->ui,app->close,"Pencereyi kapat",sizeof("Pencereyi kapat")-1);

    app->split = add(app,app->window,NUI_SPLIT,NULL,
        (nui_layout_options){.grow=1,.gap=19,.direction=NUI_HORIZONTAL},AP(NUI_TONE_AUTO,0,0));
    app->sidebar = add(app,app->split,NUI_CARD,NULL,
        (nui_layout_options){.width=176,.padding=10,.gap=9},AP(NUI_TONE_CARD,13,NUI_ROUND_CLIP));
    label(app,app->sidebar,"Çalışma alanı",NUI_LABEL,28,0);
    app->nav_settings = button(app,app->sidebar,"Ayarlar",0,39,NUI_SECONDARY,NUI_TEXT_START);
    app->nav_notes = button(app,app->sidebar,"Notlar",0,39,NUI_GHOST,NUI_TEXT_START);
    add(app,app->sidebar,NUI_FLEX,NULL,(nui_layout_options){.grow=1},AP(NUI_TONE_AUTO,0,0));
    badge(app,app->sidebar,"Boşta 0 FPS",0,NUI_TONE_SUCCESS);

    nui_handle main = add(app,app->split,NUI_FLEX,NULL,
        (nui_layout_options){.gap=13},AP(NUI_TONE_AUTO,0,0));
    label(app,main,"Ayarlar & Notlar",NUI_DISPLAY,47,0);
    label(app,main,"Görünümü özelleştirin ve notlarınızı düzenleyin.",NUI_BODY,22,0);
    app->columns = add(app,main,NUI_SPLIT,NULL,
        (nui_layout_options){.gap=15,.direction=NUI_HORIZONTAL,.grow=1},AP(NUI_TONE_AUTO,0,0));

    nui_appearance card = AP(NUI_TONE_CARD,13,NUI_GRADIENT | NUI_HIGHLIGHT | NUI_ROUND_CLIP);
    card.elevation = 1;
    nui_handle controls = add(app,app->columns,NUI_CARD,NULL,
        (nui_layout_options){.width=322,.padding=16,.gap=11},card);
    label(app,controls,"Görünüm",NUI_HEADING,32,0);
    label(app,controls,"Tema, bildirimler ve pencere opaklığı",NUI_LABEL,22,0);
    app->dark = switch_row(app,controls,"Karanlık tema");
    app->notice = switch_row(app,controls,"Bildirimler");
    nui_handle strength = bar(app,controls,31,9);
    label(app,strength,"Pencere opaklığı",NUI_BODY,0,1);
    app->number = badge(app,strength,"%100",63,NUI_TONE_ACCENT);
    app->slider = add(app,controls,NUI_SLIDER,NULL,(nui_layout_options){.height=30},AP(NUI_TONE_AUTO,6,0));
    nui_set_access_label(app->ui,app->slider,"Pencere opaklığı",sizeof("Pencere opaklığı")-1);
    app->progress = add(app,controls,NUI_PROGRESS,NULL,(nui_layout_options){.height=6},AP(NUI_TONE_AUTO,3,0));
    nui_set_access_label(app->ui,app->progress,"Opaklık önizlemesi",sizeof("Opaklık önizlemesi")-1);
    app->reset = button(app,controls,"Opaklığı sıfırla",0,36,NUI_GHOST,NUI_TEXT_START);
    app->status = badge(app,controls,"Bildirimler açık",0,NUI_TONE_SUCCESS);

    app->notes = add(app,app->columns,NUI_CARD,NULL,(nui_layout_options){.padding=16,.gap=10},card);
    nui_handle title = bar(app,app->notes,32,8);
    label(app,title,"Notlar",NUI_HEADING,0,1);
    app->note_badge = badge(app,title,"11 not",83,NUI_TONE_ACCENT);
    app->tabs = add(app,app->notes,NUI_TABS,NULL,(nui_layout_options){.height=39,.gap=2},
                   AP(NUI_TONE_SURFACE,8,NUI_ROUND_CLIP));
    button(app,app->tabs,"Tümü",0,39,NUI_GHOST,0);
    button(app,app->tabs,"Sabitlenen",0,39,NUI_GHOST,0);
    button(app,app->tabs,"Arşiv",0,39,NUI_GHOST,0);
    app->input = add(app,app->notes,NUI_TEXTBOX,NULL,(nui_layout_options){.height=43},AP(NUI_TONE_AUTO,8,0));
    nui_set_access_label(app->ui,app->input,"Yeni not başlığı",sizeof("Yeni not başlığı")-1);
    nui_set_placeholder(app->ui,app->input,"Yeni not başlığı yazın…",sizeof("Yeni not başlığı yazın…")-1);
    nui_handle list = add(app,app->notes,NUI_SCROLLVIEW,NULL,
        (nui_layout_options){.padding=9,.gap=5,.grow=1},AP(NUI_TONE_SURFACE,10,NUI_ROUND_CLIP));
    for (unsigned i=0;i<COUNT(note_rows);++i) {
        nui_handle row = bar(app,list,34,8);
        app->row_controls[i] = row;
        badge(app,row,i == 0 ? "•" : "·",27,i==0 ? NUI_TONE_SUCCESS : NUI_TONE_ACCENT);
        app->rows[i] = label(app,row,note_rows[i],NUI_BODY,0,1);
    }
    app->save = button(app,app->notes,"Not ekle",0,40,NUI_PRIMARY,NUI_HIGHLIGHT);
    if (app->failed)
        return 0;
    if (nui_set_value(app->ui,app->dark,1) != NUI_OK || nui_set_value(app->ui,app->notice,1) != NUI_OK ||
        nui_set_value(app->ui,app->slider,1) != NUI_OK || nui_set_value(app->ui,app->progress,1) != NUI_OK)
        return 0;
    return category(app) && bind(app,0,assets,"show-dark",(nui_script_binding_v2){
        .version=NUI_SCRIPT_BINDING_V2,.base={NUI_VALUE_CHANGED,app->dark,0,0,NUI_SCRIPT_THEME},.read_value=app->dark}) &&
        bind(app,1,assets,"show-opacity",(nui_script_binding_v2){
        .version=NUI_SCRIPT_BINDING_V2,.base={NUI_VALUE_CHANGED,app->slider,0,0,0},
        .read_value=app->slider,.write_value=app->progress}) &&
        bind(app,2,assets,"show-notice",(nui_script_binding_v2){
        .version=NUI_SCRIPT_BINDING_V2,.base={NUI_VALUE_CHANGED,app->notice,0,app->status,NUI_SCRIPT_STATE},.read_value=app->notice}) &&
        bind(app,3,assets,"launch",(nui_script_binding_v2){
        .version=NUI_SCRIPT_BINDING_V2,.base={NUI_CLICK,app->save,app->input,app->rows[0],0}});
}

void showcase_close(showcase *app)
{
    for (unsigned i=0;i<COUNT(app->script);++i)
        nui_script_close(app->script[i]);
    nui_destroy(app->ui);
}

int showcase_size(showcase *app, preview_canvas *canvas, uint32_t width, uint32_t height, float scale)
{
    app->width = width;
    app->height = height;
    app->scale = scale;
    canvas_scale(canvas,app->ui,scale);
    return nui_resize(app->ui,width,height,scale) == NUI_OK &&
           nui_set_layout(app->ui,app->sidebar,&(nui_layout_options){
               .width=width/scale < 1020 ? 131 : 176,.padding=10,.gap=9}) == NUI_OK;
}

int showcase_input(showcase *app, const nui_input *input)
{
    nui_status result = nui_dispatch(app->ui,input);
    if (result == NUI_LIMIT || (result == NUI_INVALID && input->action == NUI_TEXT_COMMIT))
        return 1;
    if (result != NUI_OK)
        return 0;
    nui_event event;
    while (nui_poll(app->ui,&event) == NUI_OK) {
        if (event.kind == NUI_VALUE_CHANGED && event.source == app->tabs && !category(app))
            return 0;
        if (event.kind == NUI_CLICK) {
            if (event.source == app->save) {
                uint32_t length;
                if (nui_get_text(app->ui,app->input,NULL,0,&length) != NUI_SMALL_BUFFER)
                    return 0;
                if (!length)
                    continue;
            }
            if (event.source == app->close)
                app->request = SHOW_CLOSE;
            if (event.source == app->minimize)
                app->request = SHOW_MINIMIZE;
            if (event.source == app->nav_notes || event.source == app->nav_settings) {
                if (nui_set_value(app->ui,app->tabs,event.source == app->nav_notes ? 1 : 0) != NUI_OK || !category(app))
                    return 0;
            }
            if (event.source == app->reset) {
                if (nui_set_value(app->ui,app->slider,1) != NUI_OK || nui_set_value(app->ui,app->progress,1) != NUI_OK ||
                    !text(app,app->number,"%100"))
                    return 0;
            }
        }
        for (unsigned i=0;i<COUNT(app->script);++i) {
            result = nui_script_dispatch(app->script[i],&event);
            if (result == NUI_EMPTY)
                continue;
            if (result != NUI_OK) {
                fprintf(stderr,"NopenScript olay %u: %s\n",i,nui_script_error(app->script[i]));
                return 0;
            }
            ++app->scripts_run;
        }
        if (event.kind == NUI_CLICK && event.source == app->save) {
            uint32_t bytes;
            if (nui_get_text(app->ui,app->rows[0],app->latest,sizeof(app->latest),&bytes) != NUI_OK ||
                nui_set_value(app->ui,app->tabs,0) != NUI_OK || !category(app) ||
                !text(app,app->input,""))
                return 0;
        }
        if (event.kind == NUI_VALUE_CHANGED && event.source == app->slider) {
            float value = 0;
            char number[16];
            if (nui_get_value(app->ui,app->slider,&value) != NUI_OK)
                return 0;
            snprintf(number,sizeof(number),"%%%u",(unsigned)lroundf(value * 100));
            if (!text(app,app->number,number))
                return 0;
        }
    }
    return 1;
}

int showcase_click(showcase *app, nui_handle node)
{
    nui_rect bounds;
    if (nui_bounds(app->ui,node,&bounds) != NUI_OK || bounds.width < 1 || bounds.height < 1)
        return 0;
    nui_input click = {.action=NUI_POINTER_DOWN,.x=(bounds.x+bounds.width*.5f)*app->scale,
                       .y=(bounds.y+bounds.height*.5f)*app->scale};
    if (!showcase_input(app,&click))
        return 0;
    click.action = NUI_POINTER_UP;
    return showcase_input(app,&click);
}
