#include "gui.h"
#include "export.h"
#include "release.h"
#include "settings.h"
#include "x11.h"
#include <gtk/gtk.h>
#include <glib-unix.h>
#include "shared.h"
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
static const unsigned char interface[]={
#embed "control.ui"
};
static const unsigned char theme[]={
#embed "control.css"
};

// GTK is loaded only by the optional control window. The player runs before
// any GTK initialization in its own process and can be used without GTK.
#define GTK_API(F) F(gtk_init_check) F(gtk_main) F(gtk_main_quit) F(gtk_builder_new_from_string) \
    F(gtk_builder_get_object) F(gtk_widget_show_all) F(gtk_widget_destroy) F(gtk_widget_set_sensitive) \
    F(gtk_widget_set_tooltip_text) F(gtk_button_set_label) F(gtk_entry_set_text) F(gtk_entry_get_text) \
    F(gtk_combo_box_set_active) F(gtk_combo_box_get_active) F(gtk_combo_box_text_remove) F(gtk_spin_button_set_value) \
    F(gtk_spin_button_get_value_as_int) F(gtk_spin_button_get_value) F(gtk_range_set_value) F(gtk_range_get_value) \
    F(gtk_progress_bar_set_fraction) F(gtk_popover_popdown) F(g_thread_try_new) F(g_thread_join) F(g_timeout_add) \
    F(gtk_show_uri_on_window) F(g_filename_to_uri) F(gtk_widget_set_visible) F(g_timeout_add_seconds) \
    F(gtk_widget_grab_focus) F(gtk_widget_queue_draw) F(gtk_widget_add_events) \
    F(gtk_widget_get_allocated_width) F(gtk_widget_get_allocated_height) F(gtk_widget_get_scale_factor) \
    F(gtk_widget_get_window) F(gtk_widget_get_display) F(gdk_display_get_monitor_at_window) \
    F(gdk_monitor_get_geometry) F(gdk_monitor_get_scale_factor) \
    F(gtk_window_set_transient_for) F(gtk_window_present) F(gtk_popover_popup) \
    F(cairo_image_surface_create_for_data) F(cairo_surface_destroy) F(cairo_save) F(cairo_restore) \
    F(cairo_paint) F(cairo_translate) F(cairo_scale) F(cairo_set_source_rgb) F(cairo_set_source_surface) \
    F(cairo_rectangle) F(cairo_clip) F(cairo_fill) F(cairo_get_source) F(cairo_pattern_set_filter) \
    F(gtk_toggle_button_set_active) F(gtk_toggle_button_get_active) \
    F(gtk_label_new) F(gtk_label_set_text) F(gtk_label_set_xalign) F(gtk_label_set_ellipsize) \
    F(gtk_label_set_max_width_chars) F(gtk_list_box_insert) F(gtk_list_box_get_row_at_index) \
    F(gtk_list_box_select_row) F(gtk_list_box_row_get_index) F(gtk_list_box_set_placeholder) \
    F(gtk_bin_get_child) F(gtk_css_provider_new) F(gtk_css_provider_load_from_data) \
    F(gtk_style_context_add_provider_for_screen) F(gdk_screen_get_default) F(gtk_image_clear) \
    F(gtk_image_set_from_pixbuf) F(gtk_image_set_from_icon_name) F(gdk_pixbuf_new) \
    F(gdk_pixbuf_get_rowstride) F(gdk_pixbuf_get_pixels) F(gtk_file_chooser_dialog_new) \
    F(gtk_file_chooser_set_select_multiple) F(gtk_file_chooser_get_filenames) F(gtk_file_chooser_get_filename) \
    F(gtk_file_chooser_set_current_name) F(gtk_file_chooser_set_do_overwrite_confirmation) \
    F(gtk_file_filter_new) F(gtk_file_filter_set_name) F(gtk_file_filter_add_pattern) \
    F(gtk_file_chooser_add_filter) F(gtk_dialog_run) F(g_object_unref) F(g_free) F(g_slist_free) \
    F(g_signal_connect_data) F(g_child_watch_add) F(g_unix_fd_add) F(g_source_remove) F(g_get_user_runtime_dir)
#define FIELD(name) typeof(&name) name;
static struct { GTK_API(FIELD) } ui;

static bool load(void)
{
    void *lib=wd_shared("libgtk-3.so.0");
    if (!lib) lib=wd_shared("libgtk-3.so");
    if (!lib) return false;
#define LOAD(name) do { \
    void *fn=dlsym(lib,#name); \
    static_assert(sizeof(fn)==sizeof(ui.name)); \
    if (!fn) return false; \
    memcpy(&ui.name,&fn,sizeof(fn)); \
} while (0);
    GTK_API(LOAD)
    return true;
}

typedef struct {
    WdExport work;
    GThread *thread;
    atomic_bool done;
    WdExportResult result;
    char *source;
    guint timer;
} Export;

typedef struct {
    WdRelease job;
    WdReleaseAction action;
    GThread *thread;
    atomic_bool done;
    guint clock,timer;
    unsigned expected;
    bool confirming;
} Releases;

typedef struct {
    GtkBuilder *builder;
    WdOptions *o;
    const char *executable;
    int selected,control;
    pid_t pid;
    guint fd_source;
    bool updating,paused,stopping,quitting,restart,ready;
    char *session;
    Export *render,*proof;
    bool comparing;
    WdUserPrefs prefs;
    guint save_prefs;
    Releases updates;
} Panel;

#define GET(id) ui.gtk_builder_get_object(p->builder,id)
#define WIDGET(id) ((GtkWidget *)GET(id))
#define ENTRY(id) ((GtkEntry *)GET(id))
#define BUTTON(id) ((GtkButton *)GET(id))
#define COMBO(id) ((GtkComboBox *)GET(id))
#define LIST ((GtkListBox *)GET("playlist"))
#define SPIN ((GtkSpinButton *)GET("seconds"))
#define UNLOAD ((GtkSpinButton *)GET("unload_after"))
#define FADE ((GtkSpinButton *)GET("fade"))
#define SYNC ((GtkToggleButton *)GET("sync_hidden"))
#define AUTO_PAUSE ((GtkToggleButton *)GET("auto_pause"))
#define VOLUME ((GtkRange *)GET("volume"))
#define CONNECT(id,event,fn) ui.g_signal_connect_data(GET(id),event,G_CALLBACK(fn),p,nullptr,0)

static const char *base(const char *file)
{
    const char *pos=file ? strrchr(file,'/') : nullptr;
    return pos ? pos+1 : file ? file : "Недоступный файл";
}

static void status(Panel *p,const char *text)
{
    ui.gtk_label_set_text((GtkLabel *)GET("status"),text);
    ui.gtk_widget_set_tooltip_text(WIDGET("status"),text);
}

static gboolean flush_prefs(gpointer data)
{
    Panel *p=data;
    p->save_prefs=0;
    if (!wd_user_write(&p->prefs)) status(p,"Не удалось сохранить настройки");
    return G_SOURCE_REMOVE;
}

static void save_prefs(Panel *p)
{
    if (p->save_prefs) ui.g_source_remove(p->save_prefs);
    p->save_prefs=ui.g_timeout_add(450,flush_prefs,p);
}

static bool selected(Panel *p)
{
    return p->selected>=0 && (unsigned)p->selected<p->o->plan.deck.count;
}

static void render_size(Panel *p,WdExport *work)
{
    work->target=ui.gtk_combo_box_get_active(COMBO("scale_size"));
    if (work->target!=WD_EXPORT_SCREEN) return;
    // Take a snapshot on the GTK thread. No GDK object is passed to the
    // worker and no extra source probe is needed when opening the menu.
    GtkWidget *editor=WIDGET("window");
    GdkWindow *window=ui.gtk_widget_get_window(editor);
    GdkDisplay *display=ui.gtk_widget_get_display(editor);
    GdkMonitor *monitor=window && display ? ui.gdk_display_get_monitor_at_window(display,window) : nullptr;
    if (monitor) {
        GdkRectangle area;
        ui.gdk_monitor_get_geometry(monitor,&area);
        work->screen=wd_export_pixels(area.width,area.height,ui.gdk_monitor_get_scale_factor(monitor));
    }
    work->fit=(WdFit)ui.gtk_combo_box_get_active(COMBO("fit"));
}

static bool matching_request(Panel *p)
{
    Export *e=p->render;
    if (!e || e->thread || !selected(p) || !p->o->plan.paths[p->selected] ||
        strcmp(p->o->plan.paths[p->selected],e->source) ||
        ui.gtk_combo_box_get_active(COMBO("scale_detail"))!=(int)e->work.detail) return false;
    WdExport option={};
    render_size(p,&option);
    if (option.target!=e->work.target) return false;
    return option.target!=WD_EXPORT_SCREEN ||
        (option.fit==e->work.fit && option.screen.w==e->work.screen.w && option.screen.h==e->work.screen.h);
}

static bool matching_copy(Panel *p)
{
    return matching_request(p) && p->render->result==WD_EXPORT_READY;
}

static void render_controls(Panel *p)
{
    Export *e=p->render;
    bool active=e && e->thread,same=matching_request(p),match=same && e->result==WD_EXPORT_READY;
    const char *path=selected(p) && p->o->video[p->selected] ? p->o->plan.paths[p->selected] : nullptr;
    ui.gtk_label_set_text((GtkLabel *)GET("scale_name"),base(active ? e->source : path));
    ui.gtk_widget_set_sensitive(WIDGET("upscale"),active || path);
    ui.gtk_widget_set_sensitive(WIDGET("scale_size"),!active);
    ui.gtk_widget_set_sensitive(WIDGET("scale_detail"),!active);
    ui.gtk_widget_set_sensitive(WIDGET("scale_compare"),path && !active && !p->proof);
    ui.gtk_widget_set_sensitive(WIDGET("scale_use"),match);
    ui.gtk_widget_set_sensitive(WIDGET("scale_run"),!match && (active || path));
    ui.gtk_button_set_label(BUTTON("scale_run"),active ? "Отменить обработку" :
                            match ? "Копия готова" : "Создать копию");
    if (!active) {
        const char *note="FFmpeg создаст копию MP4 на этом компьютере. Оригинал сохранится.";
        char text[256];
        if (match) {
            snprintf(text,sizeof(text),"%s · %d × %d\nОригинал сохранён.",
                     e->work.cached ? "Найдена готовая копия" : "Копия готова",e->work.width,e->work.height);
            note=text;
        } else if (same) note=wd_export_message(e->result);
        ui.gtk_label_set_text((GtkLabel *)GET("scale_note"),note);
        ui.gtk_widget_set_tooltip_text(WIDGET("scale_use"),match ? e->work.path : nullptr);
        ui.gtk_progress_bar_set_fraction((GtkProgressBar *)GET("scale_progress"),match ? 1 : 0);
    }
}

static void controls(Panel *p)
{
    WdPlan *plan=&p->o->plan;
    bool edit=selected(p),playing=p->pid>0 && !p->stopping;
    ui.gtk_widget_set_sensitive(WIDGET("remove"),edit);
    ui.gtk_widget_set_sensitive(WIDGET("up"),edit && p->selected>0);
    ui.gtk_widget_set_sensitive(WIDGET("down"),edit && p->selected+1<(int)plan->deck.count);
    ui.gtk_widget_set_sensitive(WIDGET("fit"),edit);
    ui.gtk_widget_set_sensitive(WIDGET("seconds"),edit && plan->mode!=WD_DAILY && plan->trigger!=WD_ON_THEME);
    ui.gtk_widget_set_sensitive(WIDGET("clock"),edit && plan->trigger!=WD_ON_THEME);
    ui.gtk_widget_set_sensitive(WIDGET("apply"),plan->deck.count && !p->stopping);
    ui.gtk_widget_set_sensitive(WIDGET("save"),plan->deck.count>0);
    ui.gtk_widget_set_sensitive(WIDGET("previous"),playing && p->ready);
    ui.gtk_widget_set_sensitive(WIDGET("pause"),playing && p->ready);
    ui.gtk_widget_set_sensitive(WIDGET("next"),playing && p->ready);
    ui.gtk_widget_set_sensitive(WIDGET("stop"),playing);
    ui.gtk_button_set_label(BUTTON("apply"),p->pid>0 ? "Применить" : "Запустить");
    ui.gtk_button_set_label(BUTTON("pause"),p->paused ? "Продолжить" : "Пауза");
    render_controls(p);
}

static void preview(Panel *p)
{
    GtkImage *panel=(GtkImage *)GET("preview");
    ui.gtk_image_clear(panel);
    if (!selected(p)) return;
    WdPlan *plan=&p->o->plan;
    const char *path=plan->paths[p->selected];
    if (!path) return;
    if (p->o->video[p->selected]) {
        ui.gtk_image_set_from_icon_name(panel,"media-playback-start-symbolic",GTK_ICON_SIZE_DIALOG);
        return;
    }
    enum { W=352,H=165 };
    uint32_t *pixels=calloc(W*H,sizeof(uint32_t));
    if (pixels && wd_photo_pixels(path,plan->deck.steps[p->selected].fit,W,H,pixels)) {
        GdkPixbuf *photo=ui.gdk_pixbuf_new(GDK_COLORSPACE_RGB,FALSE,8,W,H);
        if (photo) {
            unsigned char *data=ui.gdk_pixbuf_get_pixels(photo);
            int stride=ui.gdk_pixbuf_get_rowstride(photo);
            for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
                uint32_t rgb=pixels[y*W+x];
                unsigned char *rgb8=data+y*stride+x*3;
                rgb8[0]=(unsigned char)(rgb>>16);
                rgb8[1]=(unsigned char)(rgb>>8);
                rgb8[2]=(unsigned char)rgb;
            }
            ui.gtk_image_set_from_pixbuf(panel,photo);
            ui.g_object_unref(photo);
        }
    }
    free(pixels);
}

static void show_item(Panel *p,int index)
{
    p->updating=true;
    p->selected=index;
    WdPlan *plan=&p->o->plan;
    bool valid=selected(p);
    WdStep step=valid ? plan->deck.steps[index] : (WdStep){};
    ui.gtk_label_set_text((GtkLabel *)GET("item"),valid ? base(plan->paths[index]) : "Выберите файлы");
    ui.gtk_combo_box_set_active(COMBO("fit"),step.fit);
    ui.gtk_spin_button_set_value(SPIN,step.seconds);
    char time[24];
    snprintf(time,sizeof(time),"%02u:%02u",step.minute/60,step.minute%60);
    ui.gtk_entry_set_text(ENTRY("clock"),time);
    controls(p);
    preview(p);
    p->updating=false;
}

static void selected_item(GtkListBox *box,GtkListBoxRow *row,Panel *p)
{
    (void)box;
    if (!p->updating) show_item(p,row ? ui.gtk_list_box_row_get_index(row) : -1);
}

static void row_text(Panel *p,int index,GtkLabel *label)
{
    WdPlan *plan=&p->o->plan;
    WdStep step=plan->deck.steps[index];
    char detail[64],text[1600];
    if (plan->mode==WD_DAILY) snprintf(detail,sizeof(detail),"%02u:%02u",step.minute/60,step.minute%60);
    else if (plan->trigger==WD_ON_THEME)
        snprintf(detail,sizeof(detail),"%s",index==0 ? "Светлая тема" : index==1 ? "Тёмная тема" : "Вручную");
    else if (step.seconds) snprintf(detail,sizeof(detail),"%u с",step.seconds);
    else snprintf(detail,sizeof(detail),"%s",p->o->video[index] ? "До конца" : "60 с");
    snprintf(text,sizeof(text),"%02d     %s    ·    %s",index+1,detail,base(plan->paths[index]));
    ui.gtk_label_set_text(label,text);
}

static void redraw(Panel *p,int select)
{
    p->updating=true;
    GtkListBoxRow *row;
    while ((row=ui.gtk_list_box_get_row_at_index(LIST,0))) ui.gtk_widget_destroy((GtkWidget *)row);
    WdPlan *plan=&p->o->plan;
    for (unsigned i=0;i<plan->deck.count;i++) {
        GtkWidget *label=ui.gtk_label_new(nullptr);
        ui.gtk_label_set_xalign((GtkLabel *)label,0);
        ui.gtk_label_set_max_width_chars((GtkLabel *)label,41);
        ui.gtk_label_set_ellipsize((GtkLabel *)label,PANGO_ELLIPSIZE_MIDDLE);
        row_text(p,(int)i,(GtkLabel *)label);
        ui.gtk_list_box_insert(LIST,label,-1);
        ui.gtk_widget_set_tooltip_text(label,plan->paths[i]);
    }
    int n=(int)plan->deck.count;
    if (select<0) select=0;
    if (select>=n) select=n-1;
    ui.gtk_combo_box_set_active(COMBO("order"),wd_plan_preset(plan));
    ui.gtk_widget_show_all(WIDGET("playlist"));
    if (n) ui.gtk_list_box_select_row(LIST,ui.gtk_list_box_get_row_at_index(LIST,select));
    show_item(p,select);
}

static bool update(Panel *p)
{
    if (!selected(p)) return true;
    WdStep *step=&p->o->plan.deck.steps[p->selected];
    int minute=wd_plan_time(ui.gtk_entry_get_text(ENTRY("clock")));
    if (minute<0) { status(p,"Введите время в формате ЧЧ:ММ"); return false; }
    step->minute=(unsigned)minute;
    step->seconds=(unsigned)ui.gtk_spin_button_get_value_as_int(SPIN);
    step->fit=(WdFit)ui.gtk_combo_box_get_active(COMBO("fit"));
    return true;
}

static void changed(GtkWidget *widget,Panel *p)
{
    if (p->updating) return;
    if (widget==WIDGET("order")) {
        if (!wd_plan_choose(&p->o->plan,ui.gtk_combo_box_get_active(COMBO("order")))) return;
        redraw(p,p->selected);
    } else if (selected(p) && update(p)) {
        GtkListBoxRow *row=ui.gtk_list_box_get_row_at_index(LIST,p->selected);
        if (row) row_text(p,p->selected,(GtkLabel *)ui.gtk_bin_get_child((GtkBin *)row));
        if (widget==WIDGET("fit")) {
            preview(p);
            render_controls(p);
        }
    }
}

static void move(Panel *p,int delta)
{
    WdPlan *plan=&p->o->plan;
    int i=p->selected,j=i+delta;
    if (!selected(p) || j<0 || j>=(int)plan->deck.count) return;
    if (delta) {
        char *path=plan->paths[i];
        WdStep step=plan->deck.steps[i];
        bool video=p->o->video[i];
        plan->paths[i]=plan->paths[j];
        plan->paths[j]=path;
        plan->deck.steps[i]=plan->deck.steps[j];
        plan->deck.steps[j]=step;
        p->o->video[i]=p->o->video[j];
        p->o->video[j]=video;
    } else {
        free(plan->paths[i]);
        size_t rest=--plan->deck.count-(unsigned)i;
        memmove(plan->paths+i,plan->paths+i+1,rest*sizeof(*plan->paths));
        memmove(plan->deck.steps+i,plan->deck.steps+i+1,rest*sizeof(WdStep));
        memmove(p->o->video+i,p->o->video+i+1,rest*sizeof(bool));
        plan->paths[plan->deck.count]=nullptr;
    }
    for (unsigned k=0;k<plan->deck.count;k++) plan->deck.steps[k].asset=k+1;
    redraw(p,j);
}

static bool valid(Panel *p)
{
    WdPlan *plan=&p->o->plan;
    if (!update(p)) return false;
    if (!wd_steps_valid(plan->deck.steps,plan->deck.count,plan->mode)) {
        status(p,"В расписании каждому шагу нужно своё время");
        return false;
    }
    for (unsigned i=0;i<plan->deck.count;i++) if (!plan->paths[i]) {
        status(p,"Замените недоступный файл в списке");
        return false;
    }
    return true;
}

static void save(Panel *p,const char *path)
{
    size_t size=strlen(path)+15;
    char *temp=malloc(size);
    char *folder=strdup(path);
    bool ok=false;
    if (temp && folder) {
        char *slash=strrchr(folder,'/');
        if (slash) *slash=0;
        snprintf(temp,size,"%s.XXXXXX",path);
        int fd=mkstemp(temp);
        if (fd>=0) {
            ok=wd_plan_write(&p->o->plan,fd,folder) && !rename(temp,path);
            if (!ok) unlink(temp);
        }
    }
    free(temp);
    free(folder);
    status(p,ok ? "Плейлист сохранён" : "Не удалось записать файл");
}

static void add(Panel *p,GSList *files)
{
    WdPlan *plan=&p->o->plan;
    unsigned first=plan->deck.count,skipped=0;
    for (GSList *it=files;it;it=it->next) {
        const char *path=it->data;
        WdOptions single;
        wd_options_init(&single);
        unsigned minute=plan->deck.count ? (plan->deck.steps[plan->deck.count-1].minute+60)%1440 : 360;
        bool used[1440]={};
        for (unsigned i=0;i<plan->deck.count;i++) used[plan->deck.steps[i].minute]=true;
        while (used[minute]) minute=(minute+1)%1440;
        if (wd_plan_add(&single.plan,path,0,0,WD_COVER) && !wd_options_resolve(&single,nullptr) &&
            wd_plan_add(plan,single.plan.paths[0],0,minute,WD_COVER))
            p->o->video[plan->deck.count-1]=single.video[0];
        else skipped++;
        wd_plan_release(&single.plan);
    }
    redraw(p,(int)first);
    status(p,skipped ? "Часть файлов пропущена. Проверьте формат и лимит 512 шагов." : "Файлы добавлены");
}

static void file_dialog(Panel *p,bool media,bool writing)
{
    if (writing && !valid(p)) return;
    GtkWidget *dialog=ui.gtk_file_chooser_dialog_new(
        media ? "Добавить фото и видео" : writing ? "Сохранить плейлист" : "Открыть плейлист",
        (GtkWindow *)GET("window"),writing ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN,
        "Отмена",GTK_RESPONSE_CANCEL,writing ? "Сохранить" : "Открыть",GTK_RESPONSE_ACCEPT,(void *)0);
    GtkFileChooser *chooser=(GtkFileChooser *)dialog;
    if (media) ui.gtk_file_chooser_set_select_multiple(chooser,TRUE);
    else {
        GtkFileFilter *filter=ui.gtk_file_filter_new();
        ui.gtk_file_filter_set_name(filter,"WallpaperDesk (*.wdlist)");
        ui.gtk_file_filter_add_pattern(filter,"*.wdlist");
        ui.gtk_file_chooser_add_filter(chooser,filter);
    }
    if (writing) {
        ui.gtk_file_chooser_set_current_name(chooser,"Плейлист.wdlist");
        ui.gtk_file_chooser_set_do_overwrite_confirmation(chooser,TRUE);
    }
    if (ui.gtk_dialog_run((GtkDialog *)dialog)==GTK_RESPONSE_ACCEPT) {
        if (media) {
            GSList *files=ui.gtk_file_chooser_get_filenames(chooser);
            add(p,files);
            for (GSList *it=files;it;it=it->next) ui.g_free(it->data);
            ui.g_slist_free(files);
        } else {
            char *path=ui.gtk_file_chooser_get_filename(chooser);
            if (!path) status(p,"Выберите локальный файл");
            else if (writing) {
                size_t len=strlen(path);
                if (len>=7 && !strcasecmp(path+len-7,".wdlist")) save(p,path);
                else status(p,"Сохраните файл с расширением .wdlist");
            }
            else {
                WdOptions incoming;
                wd_options_init(&incoming);
                incoming.check=true;
                if (!wd_options_resolve(&incoming,path)) {
                    wd_plan_release(&p->o->plan);
                    p->o->plan=incoming.plan;
                    memcpy(p->o->video,incoming.video,sizeof(p->o->video));
                    redraw(p,0);
                    status(p,"Плейлист открыт");
                } else {
                    wd_plan_release(&incoming.plan);
                    status(p,"Проверьте пути и формат плейлиста");
                }
            }
            ui.g_free(path);
        }
    }
    ui.gtk_widget_destroy(dialog);
}

static const char *const decoders[]={"auto-safe","vaapi","nvdec","vdpau","vulkan","no"};
enum { GST_INDEX=sizeof(decoders)/sizeof(*decoders) };

static gboolean notice(int fd,GIOCondition condition,gpointer data)
{
    (void)condition;
    Panel *p=data;
    WdEvent ev;
    while (recv(fd,&ev,sizeof(ev),MSG_DONTWAIT)==sizeof(ev)) {
        char text[256];
        switch (ev.code) {
        case WD_READY_STEP:
            p->ready=true;
            p->paused=false;
            snprintf(text,sizeof(text),"Показ идёт  ·  Шаг %u",ev.position);
            status(p,text);
            break;
        case WD_BAD_STEP:
            snprintf(text,sizeof(text),"Шаг %u не открылся",ev.position);
            status(p,text);
            break;
        case WD_PLASMA_WAIT: status(p,"Выберите обои WallpaperDesk в настройках Plasma"); break;
        case WD_HELD: p->paused=true; status(p,"Ручная пауза"); break;
        case WD_HIDDEN: p->paused=false; status(p,"Автопауза · Обои скрыты"); break;
        case WD_RELEASED: p->paused=false; status(p,"Видео скрыто · Декодер выгружен"); break;
        case WD_RESUME: p->paused=false; status(p,"Показ продолжается"); break;
        default: status(p,"Проверьте файлы, рабочий стол и зависимости"); break;
        }
    }
    controls(p);
    return G_SOURCE_CONTINUE;
}

static void stop(Panel *p)
{
    if (p->pid<=0 || p->stopping) return;
    p->stopping=true;
    kill(p->pid,SIGTERM);
    controls(p);
}

static void release_session(Panel *p)
{
    if (p->session) { unlink(p->session); free(p->session); p->session=nullptr; }
    if (p->fd_source) ui.g_source_remove(p->fd_source);
    p->fd_source=0;
    if (p->control>=0) close(p->control);
    p->control=-1;
}

static void start(Panel *p);

static void finished(GPid pid,int result,gpointer data)
{
    Panel *p=data;
    if (p->pid!=pid) return;
    bool stopped=p->stopping;
    p->pid=0;
    p->paused=p->stopping=p->ready=false;
    release_session(p);
    if (p->quitting) {
        if ((!p->render || !p->render->thread) && !p->updates.thread) ui.gtk_main_quit();
        return;
    }
    controls(p);
    if (p->restart) { p->restart=false; start(p); return; }
    if (stopped) status(p,"Показ остановлен");
    else if (WIFEXITED(result) && WEXITSTATUS(result)==WD_EXIT_SHELL)
        status(p,"Включите расширение WallpaperDesk в GNOME и проверьте имя экрана");
    else if (!WIFEXITED(result) || WEXITSTATUS(result))
        status(p,"Проверьте файлы, рабочий стол и зависимости");
    else status(p,"Готово");
}

static void start(Panel *p)
{
    if (!valid(p)) return;
    WdBackend backend=(WdBackend)ui.gtk_combo_box_get_active(COMBO("backend"));
    const char *screen=ui.gtk_entry_get_text(ENTRY("screen"));
    bool wayland=backend==WD_WAYLAND || backend==WD_PLASMA || backend==WD_SHELL || (backend==WD_DESKTOP && getenv("WAYLAND_DISPLAY"));
    bool x=backend==WD_X11 || (backend==WD_DESKTOP && !wayland);
    int decoder=ui.gtk_combo_box_get_active(COMBO("decoder"));
    if (decoder<0 || decoder>GST_INDEX || (decoder==GST_INDEX && !x)) {
        status(p,"Для GStreamer выберите X11. В других режимах укажите «Авто».");
        return;
    }
    if (x && *screen && wd_decimal(screen,64)<1) {
        status(p,"Укажите номер экрана X11 или оставьте поле пустым");
        return;
    }
    if (wd_photo_backend(backend))
        for (unsigned i=0;i<p->o->plan.deck.count;i++) if (p->o->video[i]) {
            status(p,backend==WD_MATE ? "Для видео выберите X11. Слой может закрыть значки MATE." :
                     "Для видео выберите «GNOME Shell» или «Plasma 6» с дополнением.");
            return;
        }
    if (p->pid>0) { p->restart=true; stop(p); return; }
    const char *dir=ui.g_get_user_runtime_dir();
    if (!dir || dir[0]!='/') { status(p,"Недоступна папка сеанса"); return; }
    char *session=malloc(strlen(dir)+40);
    if (!session) return;
    sprintf(session,"%s/wallpaperdesk-XXXXXX",dir);
    int fd=mkstemp(session);
    if (fd<0) { free(session); status(p,"Не удалось создать файл сеанса"); return; }
    p->session=session;
    if (!wd_plan_write(&p->o->plan,fd,nullptr)) goto error;
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_DGRAM,0,pair)) goto error;
    p->control=pair[0];
    fcntl(pair[0],F_SETFD,FD_CLOEXEC);
    fcntl(pair[1],F_SETFD,FD_CLOEXEC);
    char volume[12],delay[12],fade[12];
    snprintf(volume,sizeof(volume),"%d",(int)ui.gtk_range_get_value(VOLUME));
    const char *args[30];
    int n=0;
    args[n++]=p->executable;
    args[n++]="--panel-child";
    args[n++]="--backend";
    args[n++]=wd_backend_name(backend);
    args[n++]="--volume";
    args[n++]=volume;
    snprintf(fade,sizeof(fade),"%d",p->o->fade_ms);
    args[n++]="--fade-ms";
    args[n++]=fade;
    args[n++]="--sync-hidden";
    args[n++]=p->o->sync_hidden ? "on" : "off";
    if (decoder==GST_INDEX) {
        args[n++]="--player";
        args[n++]="gstreamer";
    } else {
        args[n++]="--hwdec";
        args[n++]=decoders[decoder];
        if (x && p->o->player==WD_PLAYER_MPV) {
            args[n++]="--player";
            args[n++]="mpv";
        }
    }
    if (p->o->software) args[n++]="--software";
    if (p->o->unload_seconds!=30) {
        snprintf(delay,sizeof(delay),"%d",p->o->unload_seconds);
        args[n++]="--unload-after";
        args[n++]=p->o->unload_seconds ? delay : "never";
    }
    if (p->o->verbose) args[n++]="--verbose";
    if (!p->o->auto_pause) args[n++]="--no-auto-pause";
    if ((x || wayland) && *screen) {
        args[n++]=wayland ? "--output" : "--screen";
        args[n++]=screen;
    }
    args[n++]="--playlist";
    args[n++]=session;
    args[n]=nullptr;
    posix_spawn_file_actions_t actions;
    int e=posix_spawn_file_actions_init(&actions);
    if (!e) {
        e=posix_spawn_file_actions_adddup2(&actions,pair[1],3);
        if (!e) e=posix_spawnp(&p->pid,p->executable,&actions,nullptr,(char *const *)args,environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(pair[1]);
    if (e) { p->pid=0; goto error; }
    p->fd_source=ui.g_unix_fd_add(p->control,G_IO_IN,notice,p);
    ui.g_child_watch_add(p->pid,finished,p);
    controls(p);
    status(p,"Запуск показа…");
    return;
error:
    release_session(p);
    status(p,"Не удалось запустить проигрыватель");
}

static void volume(GtkRange *range,Panel *p)
{
    unsigned char n=(unsigned char)ui.gtk_range_get_value(range);
    p->o->volume=p->prefs.volume=n;
    save_prefs(p);
    if (p->control>=0) {
        ssize_t ignored=send(p->control,&n,1,MSG_DONTWAIT);
        (void)ignored;
    }
}

static void pause_settings(GtkWidget *widget,Panel *p)
{
    if (p->updating) return;
    p->o->auto_pause=ui.gtk_toggle_button_get_active(AUTO_PAUSE)!=0;
    p->o->unload_seconds=ui.gtk_spin_button_get_value_as_int(UNLOAD);
    p->o->sync_hidden=ui.gtk_toggle_button_get_active(SYNC)!=0;
    p->o->fade_ms=(int)(ui.gtk_spin_button_get_value(FADE)*1000+.5);
    if (widget==WIDGET("auto_pause")) p->prefs.auto_pause=p->o->auto_pause;
    if (widget==WIDGET("unload_after")) p->prefs.unload_seconds=p->o->unload_seconds;
    if (widget==WIDGET("sync_hidden")) p->prefs.sync_hidden=p->o->sync_hidden;
    if (widget==WIDGET("fade")) p->prefs.fade_ms=p->o->fade_ms;
    save_prefs(p);
    if (p->control>=0) {
        WdPauseSettings update={(uint16_t)p->o->auto_pause,(uint16_t)p->o->unload_seconds,
                                (uint16_t)p->o->sync_hidden,(uint16_t)p->o->fade_ms};
        if (send(p->control,&update,sizeof(update),MSG_DONTWAIT)!=sizeof(update))
            status(p,"Нажмите «Применить», чтобы обновить параметры паузы");
    }
}

static void pause_available(GtkWidget *widget,Panel *p)
{
    (void)widget;
    WdBackend mode=(WdBackend)ui.gtk_combo_box_get_active(COMBO("backend"));
    ui.gtk_widget_set_sensitive(WIDGET("preferences"),!wd_photo_backend(mode));
    ui.gtk_widget_set_sensitive(WIDGET("auto_pause"),mode!=WD_PREVIEW);
    ui.gtk_widget_set_sensitive(WIDGET("unload_after"),mode!=WD_PREVIEW);
    ui.gtk_widget_set_sensitive(WIDGET("sync_hidden"),mode!=WD_PREVIEW);
}

static void release_export(Export *e)
{
    if (!e) return;
    if (e->timer) ui.g_source_remove(e->timer);
    if (e->thread) {
        atomic_store(&e->work.cancel,true);
        ui.g_thread_join(e->thread);
    }
    free(e->source);
    free(e->work.path);
    free(e->work.comparison);
    free(e);
}

static gpointer render_thread(gpointer data)
{
    Export *e=data;
    e->result=wd_export(&e->work);
    atomic_store(&e->done,true);
    return nullptr;
}

// Compare in RAM on a separate worker. The completed MP4, if any, stays
// selected in the editor even when a preview is cancelled or fails.
static WdComparison *proof_pixels(Panel *p)
{
    Export *e=p->proof;
    return p->comparing && e && !e->thread && e->result==WD_EXPORT_READY ? e->work.comparison : nullptr;
}

typedef struct { double x,y,width,height,scale; } ProofBox;

static ProofBox proof_box(Panel *p,GtkWidget *widget,const WdComparison *pair)
{
    int w=ui.gtk_widget_get_allocated_width(widget),h=ui.gtk_widget_get_allocated_height(widget);
    double scale=(double)w/pair->width;
    if (scale*pair->height>h) scale=(double)h/pair->height;
    if (ui.gtk_toggle_button_get_active((GtkToggleButton *)GET("proof_zoom")))
        scale=1./ui.gtk_widget_get_scale_factor(widget);
    double x=(w-pair->width*scale)/2,y=(h-pair->height*scale)/2;
    return (ProofBox){x,y,x>0 ? w-2*x : w,y>0 ? h-2*y : h,scale};
}

static gboolean proof_draw(GtkWidget *widget,cairo_t *cr,Panel *p)
{
    ui.cairo_set_source_rgb(cr,0.06,0.09,0.14);
    ui.cairo_paint(cr);
    WdComparison *pair=proof_pixels(p);
    if (!pair) return TRUE;
    ProofBox b=proof_box(p,widget,pair);
    if (b.width<1 || b.height<1) return TRUE;
    double left=b.x>0 ? b.x : 0,top=b.y>0 ? b.y : 0;
    double split=left+b.width*ui.gtk_range_get_value((GtkRange *)GET("proof_split"))/100;
    for (int i=0;i<2;i++) {
        double x=i ? split : left,width=i ? left+b.width-split : split-left;
        if (width<=0) continue;
        cairo_surface_t *image=ui.cairo_image_surface_create_for_data((unsigned char *)pair->pixels[i],
            CAIRO_FORMAT_ARGB32,pair->width,pair->height,pair->width*4);
        ui.cairo_save(cr);
        ui.cairo_rectangle(cr,x,top,width,b.height);
        ui.cairo_clip(cr);
        ui.cairo_translate(cr,b.x,b.y);
        ui.cairo_scale(cr,b.scale,b.scale);
        ui.cairo_set_source_surface(cr,image,0,0);
        if (ui.gtk_toggle_button_get_active((GtkToggleButton *)GET("proof_zoom")))
            ui.cairo_pattern_set_filter(ui.cairo_get_source(cr),CAIRO_FILTER_NEAREST);
        ui.cairo_paint(cr);
        ui.cairo_restore(cr);
        ui.cairo_surface_destroy(image);
    }
    if (split>left && split<left+b.width) {
        ui.cairo_set_source_rgb(cr,0.12,0.32,0.79);
        ui.cairo_rectangle(cr,(int)split-1,top,3,b.height);
        ui.cairo_fill(cr);
        ui.cairo_set_source_rgb(cr,1,1,1);
        ui.cairo_rectangle(cr,(int)split,top,1,b.height);
        ui.cairo_fill(cr);
    }
    return TRUE;
}

static gboolean proof_drag(GtkWidget *widget,GdkEvent *event,Panel *p)
{
    WdComparison *pair=proof_pixels(p);
    if (!pair || (event->type==GDK_MOTION_NOTIFY ? !(event->motion.state&GDK_BUTTON1_MASK) :
                  event->button.button!=1)) return FALSE;
    ProofBox b=proof_box(p,widget,pair);
    if (b.width<1) return FALSE;
    double x=event->type==GDK_MOTION_NOTIFY ? event->motion.x : event->button.x;
    ui.gtk_widget_grab_focus(WIDGET("proof_split"));
    ui.gtk_range_set_value((GtkRange *)GET("proof_split"),100*(x-(b.x>0 ? b.x : 0))/b.width);
    return TRUE;
}

static void proof_redraw(GtkWidget *widget,Panel *p)
{
    (void)widget;
    ui.gtk_widget_queue_draw(WIDGET("proof_image"));
}

static void proof_note(Panel *p,const char *note)
{
    bool idle=!p->proof || !p->proof->thread;
    ui.gtk_label_set_text((GtkLabel *)GET("proof_note"),note);
    ui.gtk_widget_set_sensitive(WIDGET("proof_sample"),idle);
    ui.gtk_widget_set_sensitive(WIDGET("proof_detail"),idle);
    ui.gtk_widget_set_sensitive(WIDGET("proof_split"),proof_pixels(p)!=nullptr);
    ui.gtk_widget_set_sensitive(WIDGET("proof_zoom"),proof_pixels(p)!=nullptr);
    ui.gtk_button_set_label(BUTTON("proof_ok"),!idle ? "Отменить" : proof_pixels(p) ? "Готово" : "Закрыть");
    proof_redraw(nullptr,p);
}

static gboolean proof_ready(gpointer data)
{
    Panel *p=data;
    Export *e=p->proof;
    if (!atomic_load(&e->done)) return G_SOURCE_CONTINUE;
    ui.g_thread_join(e->thread);
    e->thread=nullptr;
    e->timer=0;
    if (!p->comparing) {
        release_export(e);
        p->proof=nullptr;
        render_controls(p);
    } else if (e->result==WD_EXPORT_READY) {
        char text[256];
        snprintf(text,sizeof(text),"%d × %d   ·   Фрагмент до сжатия H.264. Перемещайте границу мышью или стрелками.",
                 e->work.width,e->work.height);
        proof_note(p,text);
        ui.gtk_widget_grab_focus(WIDGET("proof_split"));
    } else proof_note(p,wd_export_message(e->result));
    return G_SOURCE_REMOVE;
}

static void proof_change(GtkWidget *widget,Panel *p)
{
    (void)widget;
    if (!p->comparing || (p->proof && p->proof->thread) || !selected(p)) return;
    release_export(p->proof);
    Export *e=p->proof=calloc(1,sizeof(*e));
    if (e && (e->source=strdup(p->o->plan.paths[p->selected])) &&
            (e->work.comparison=malloc(sizeof(*e->work.comparison)))) {
        e->work.input=e->source;
        render_size(p,&e->work);
        e->work.detail=(WdDetail)ui.gtk_combo_box_get_active(COMBO("proof_detail"));
        e->work.sample=(unsigned)ui.gtk_combo_box_get_active(COMBO("proof_sample"));
        e->thread=ui.g_thread_try_new("WD-Preview",render_thread,e,nullptr);
        if (e->thread) e->timer=ui.g_timeout_add(40,proof_ready,p);
    }
    if (!e || !e->timer) {
        release_export(e);
        p->proof=nullptr;
        proof_note(p,"Не удалось подготовить сравнение");
    } else proof_note(p,"Получаем кадр…");
}

static void proof_open(GtkWidget *widget,Panel *p)
{
    (void)widget;
    if (p->quitting || p->proof || (p->render && p->render->thread) || !selected(p) ||
        !p->o->video[p->selected] || !p->o->plan.paths[p->selected]) return;
    ui.gtk_popover_popdown((GtkPopover *)GET("scale_popup"));
    ui.gtk_range_set_value((GtkRange *)GET("proof_split"),50);
    ui.gtk_combo_box_set_active(COMBO("proof_sample"),1);
    ui.gtk_combo_box_set_active(COMBO("proof_detail"),ui.gtk_combo_box_get_active(COMBO("scale_detail")));
    p->comparing=true;
    proof_change(nullptr,p);
    ui.gtk_widget_show_all(WIDGET("comparison"));
    ui.gtk_window_present((GtkWindow *)GET("comparison"));
}

static void proof_close(GtkWidget *accept,Panel *p)
{
    if (!p->comparing) return;
    bool use=accept && proof_pixels(p);
    p->comparing=false;
    ui.gtk_widget_set_visible(WIDGET("comparison"),FALSE);
    if (p->proof && p->proof->thread) atomic_store(&p->proof->work.cancel,true);
    else {
        release_export(p->proof);
        p->proof=nullptr;
    }
    if (use) ui.gtk_combo_box_set_active(COMBO("scale_detail"),ui.gtk_combo_box_get_active(COMBO("proof_detail")));
    render_controls(p);
    if (!p->quitting) ui.gtk_popover_popup((GtkPopover *)GET("scale_popup"));
}

static gboolean proof_delete(GtkWidget *widget,GdkEvent *event,Panel *p)
{
    (void)widget; (void)event;
    proof_close(nullptr,p);
    return TRUE;
}

static gboolean proof_key(GtkWidget *widget,GdkEventKey *key,Panel *p)
{
    (void)widget;
    if (key->keyval==GDK_KEY_Escape) proof_close(nullptr,p);
    else if (key->keyval>=GDK_KEY_1 && key->keyval<=GDK_KEY_3 && (!p->proof || !p->proof->thread))
        ui.gtk_combo_box_set_active(COMBO("proof_sample"),key->keyval-GDK_KEY_1);
    else return FALSE;
    return TRUE;
}

static gboolean render_progress(gpointer data)
{
    Panel *p=data;
    Export *e=p->render;
    int amount=atomic_load(&e->work.permille);
    if (!atomic_load(&e->done)) {
        char text[64];
        snprintf(text,sizeof(text),"Апскейл · %d %%",amount/10);
        ui.gtk_button_set_label(BUTTON("upscale"),text);
        ui.gtk_progress_bar_set_fraction((GtkProgressBar *)GET("scale_progress"),amount/1000.);
        return G_SOURCE_CONTINUE;
    }
    ui.g_thread_join(e->thread);
    e->thread=nullptr;
    e->timer=0;
    ui.gtk_button_set_label(BUTTON("upscale"),"Апскейл");
    status(p,wd_export_message(e->result));
    render_controls(p);
    if (p->quitting && !p->pid && !p->updates.thread) ui.gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static void render_change(GtkWidget *widget,Panel *p)
{
    if (p->quitting) return;
    Export *e=p->render;
    if (e && e->thread) {
        if (widget==WIDGET("scale_run")) {
            atomic_store(&e->work.cancel,true);
            ui.gtk_widget_set_sensitive(widget,FALSE);
        }
        return;
    }
    if (widget==WIDGET("scale_use") && matching_copy(p)) {
        if (!update(p)) return;
        char *copy=strdup(e->work.path);
        if (!copy) return;
        free(p->o->plan.paths[p->selected]);
        p->o->plan.paths[p->selected]=copy;
        ui.gtk_popover_popdown((GtkPopover *)GET("scale_popup"));
        redraw(p,p->selected);
        status(p,"Копия выбрана. Оригинал сохранён.");
        return;
    }
    if (widget!=WIDGET("scale_run") || !selected(p) || !p->o->video[p->selected] ||
        !p->o->plan.paths[p->selected]) { render_controls(p); return; }
    release_export(e);
    e=p->render=calloc(1,sizeof(*e));
    if (e && (e->source=strdup(p->o->plan.paths[p->selected]))) {
        e->work.input=e->source;
        render_size(p,&e->work);
        e->work.detail=(WdDetail)ui.gtk_combo_box_get_active(COMBO("scale_detail"));
        e->thread=ui.g_thread_try_new("WD-Export",render_thread,e,nullptr);
        if (e->thread) e->timer=ui.g_timeout_add(120,render_progress,p);
    }
    if (!e || !e->timer) {
        release_export(e);
        p->render=nullptr;
        status(p,"Не удалось запустить обработку");
    } else {
        ui.gtk_label_set_text((GtkLabel *)GET("scale_note"),"Идёт обработка. Это меню можно закрыть.");
    }
    render_controls(p);
}

static void release_start(Panel *p,WdReleaseAction action);
static void release_schedule(Panel *p);

static void release_note(Panel *p,const char *text)
{
    ui.gtk_label_set_text((GtkLabel *)GET("release_result"),text);
}

static bool deb_package(const WdPackage *package)
{
    return strstr(package->name,".deb")!=nullptr;
}

static void release_controls(Panel *p)
{
    Releases *r=&p->updates;
    WdRelease *job=&r->job;
    bool busy=r->thread!=nullptr;
    bool offer=!busy && job->state==WD_RELEASE_OFFER;
    bool ready=!busy && job->state==WD_RELEASE_READY;
    if (!offer && !ready) r->confirming=false;
    ui.gtk_widget_set_sensitive(WIDGET("update_mode"),!busy && !r->confirming);
    ui.gtk_widget_set_sensitive(WIDGET("release_action"),!r->confirming);
    ui.gtk_widget_set_sensitive(WIDGET("release_later"),!r->confirming);
    ui.gtk_widget_set_visible(WIDGET("release_decision"),r->confirming);
    ui.gtk_widget_set_visible(WIDGET("release_later"),offer || ready);
    ui.gtk_widget_set_visible(WIDGET("release_progress"),busy && r->action==WD_RELEASE_GET);
    ui.gtk_button_set_label(BUTTON("updates"),offer || ready ? "Есть обновление" : "Обновления");
    ui.gtk_button_set_label(BUTTON("release_action"),busy ? "Отменить" : offer ? "Скачать…" :
        ready ? deb_package(&job->package) ? "Установить…" : "Открыть архив…" : "Проверить сейчас");
    if (busy) {
        release_note(p,r->action==WD_RELEASE_CHECK ? "Проверяем подписанный каталог…" :
            r->action==WD_RELEASE_VERIFY ? "Проверяем файл перед открытием…" : "Загружаем обновление…");
        ui.gtk_progress_bar_set_fraction((GtkProgressBar *)GET("release_progress"),0);
    } else if (offer || ready) {
        char text[768];
        const char *description=wd_release_message(job->state);
        if (r->confirming) {
            bool deb=deb_package(&job->package);
            description=offer ?
                "Скачать этот файл с GitHub? После проверки файла потребуется отдельное подтверждение." :
                deb ? "Открыть файл в менеджере пакетов Linux для установки обновления?" :
                "Открыть проверенный архив? Для обновления закройте WallpaperDesk и замените файлы программы.";
            ui.gtk_button_set_label(BUTTON("release_yes"),offer ? "Да, скачать" :
                deb ? "К установке" : "Да, открыть");
            ui.gtk_widget_grab_focus(WIDGET("release_no"));
        }
        snprintf(text,sizeof(text),"WallpaperDesk %s   ·   %.2f МБ\n%s\n%s",
                job->package.version,job->package.size/1000000.,job->package.name,description);
        release_note(p,text);
    } else release_note(p,wd_release_message(job->state));
}

static void release_closed(GtkWidget *widget,Panel *p)
{
    (void)widget;
    if (p->updates.confirming && !p->quitting) {
        p->updates.confirming=false;
        release_controls(p);
    }
}

static gpointer release_worker(gpointer user)
{
    Releases *r=user;
    wd_release_run(&r->job,r->action);
    atomic_store(&r->done,true);
    return nullptr;
}

static gboolean release_progress(gpointer user)
{
    Panel *p=user;
    Releases *r=&p->updates;
    if (!atomic_load(&r->done)) {
        if (r->action==WD_RELEASE_GET && r->expected) {
            double ratio=(double)atomic_load(&r->job.received)/r->expected;
            ui.gtk_progress_bar_set_fraction((GtkProgressBar *)GET("release_progress"),ratio);
        }
        return G_SOURCE_CONTINUE;
    }
    ui.g_thread_join(r->thread);
    r->thread=nullptr;
    r->timer=0;
    if (p->quitting) {
        if (!p->pid && (!p->render || !p->render->thread)) ui.gtk_main_quit();
        return G_SOURCE_REMOVE;
    }
    if (r->action==WD_RELEASE_CHECK) {
        p->prefs.checked=time(nullptr);
        save_prefs(p);
        if (p->prefs.mode==WD_UPDATE_AUTO && r->job.state==WD_RELEASE_OFFER) {
            release_start(p,WD_RELEASE_GET);
            return G_SOURCE_REMOVE;
        }
    }
    release_controls(p);
    if (r->job.state==WD_RELEASE_VERIFIED) {
        char *uri=ui.g_filename_to_uri(r->job.path,nullptr,nullptr);
        bool opened=uri && ui.gtk_show_uri_on_window((GtkWindow *)WIDGET("window"),uri,GDK_CURRENT_TIME,nullptr);
        ui.g_free(uri);
        if (!opened) {
            r->job.state=WD_RELEASE_READY;
            release_controls(p);
            release_note(p,"Откройте проверенный пакет вручную. Путь указан во всплывающей подсказке.");
            ui.gtk_widget_set_tooltip_text(WIDGET("release_result"),r->job.path);
            status(p,r->job.path);
        } else {
            const char *text=deb_package(&r->job.package) ?
                "Завершите установку в менеджере пакетов Linux." : "Обновите файлы программы из открытого архива.";
            release_note(p,text);
            status(p,text);
        }
    }
    release_schedule(p);
    return G_SOURCE_REMOVE;
}

static void release_start(Panel *p,WdReleaseAction action)
{
    Releases *r=&p->updates;
    if (p->quitting || r->thread) return;
    if (r->clock) { ui.g_source_remove(r->clock); r->clock=0; }
    r->action=action;
    r->expected=r->job.package.size;
    atomic_store(&r->job.cancel,false);
    atomic_store(&r->done,false);
    ui.gtk_widget_set_tooltip_text(WIDGET("release_result"),nullptr);
    r->thread=ui.g_thread_try_new("updates",release_worker,r,nullptr);
    if (r->thread) r->timer=ui.g_timeout_add(120,release_progress,p);
    else r->job.state=WD_RELEASE_UNAVAILABLE;
    release_controls(p);
}

static gboolean scheduled_check(gpointer user)
{
    Panel *p=user;
    p->updates.clock=0;
    if (wd_release_due(p->prefs.mode,p->prefs.checked,time(nullptr))) release_start(p,WD_RELEASE_CHECK);
    else release_schedule(p);
    return G_SOURCE_REMOVE;
}

static void release_schedule(Panel *p)
{
    Releases *r=&p->updates;
    if (r->clock) { ui.g_source_remove(r->clock); r->clock=0; }
    if (p->quitting || p->prefs.mode==WD_UPDATE_MANUAL || r->thread ||
        r->job.state==WD_RELEASE_READY || r->job.state==WD_RELEASE_OFFER) return;
    int64_t now=time(nullptr);
    if (now<=0) return;
    guint delay=wd_release_due(p->prefs.mode,p->prefs.checked,now) ? 20 :
        (guint)(WD_CHECK_INTERVAL-(now-p->prefs.checked));
    r->clock=ui.g_timeout_add_seconds(delay,scheduled_check,p);
}

static void release_mode(GtkWidget *widget,Panel *p)
{
    if (widget) {
        int selected=ui.gtk_combo_box_get_active(COMBO("update_mode"));
        if (selected<0 || selected>=WD_UPDATE_COUNT) return;
        p->prefs.mode=(WdUpdateMode)selected;
        save_prefs(p);
    }
    const char *text=p->prefs.mode==WD_UPDATE_MANUAL ?
        "Запрос к GitHub выполняется только по кнопке «Проверить сейчас»." :
        p->prefs.mode==WD_UPDATE_AUTO ?
        "Проверка раз в 6 часов. Новая версия с GitHub загрузится автоматически. Установку подтвердите отдельно." :
        "Проверка раз в 6 часов, пока открыт редактор. Скачивание с GitHub и установка потребуют двух подтверждений.";
    ui.gtk_label_set_text((GtkLabel *)GET("mode_note"),text);
    release_controls(p);
    release_schedule(p);
}

static void release_clicked(GtkWidget *widget,Panel *p)
{
    Releases *r=&p->updates;
    if (widget==WIDGET("about_updates")) {
        ui.gtk_popover_popdown((GtkPopover *)GET("about_popup"));
        ui.gtk_toggle_button_set_active((GtkToggleButton *)GET("updates"),TRUE);
    } else if (r->thread) {
        atomic_store(&r->job.cancel,true);
        release_note(p,"Отменяем операцию…");
    } else if (r->confirming) {
        if (widget==WIDGET("release_yes")) {
            r->confirming=false;
            release_start(p,r->job.state==WD_RELEASE_OFFER ? WD_RELEASE_GET : WD_RELEASE_VERIFY);
        } else release_closed(widget,p);
    } else if (widget==WIDGET("release_later")) {
        wd_release_clear(&r->job,false);
        release_controls(p);
        release_schedule(p);
        ui.gtk_popover_popdown((GtkPopover *)GET("release_popup"));
    } else if (r->job.state==WD_RELEASE_OFFER || r->job.state==WD_RELEASE_READY) {
        r->confirming=true;
        release_controls(p);
    } else release_start(p,WD_RELEASE_CHECK);
}

static void clicked(GtkWidget *widget,Panel *p)
{
    if (widget==WIDGET("add")) file_dialog(p,true,false);
    else if (widget==WIDGET("save")) file_dialog(p,false,true);
    else if (widget==WIDGET("open")) file_dialog(p,false,false);
    else if (widget==WIDGET("up")) move(p,-1);
    else if (widget==WIDGET("down")) move(p,1);
    else if (widget==WIDGET("remove")) move(p,0);
    else if (widget==WIDGET("apply")) start(p);
    else if (p->pid>0) {
        if (widget==WIDGET("stop")) stop(p);
        if (widget==WIDGET("next")) kill(p->pid,SIGUSR1);
        if (widget==WIDGET("previous")) kill(p->pid,SIGUSR2);
        if (widget==WIDGET("pause")) kill(p->pid,SIGHUP);
    }
}

static gboolean closing(GtkWidget *widget,GdkEvent *event,Panel *p)
{
    (void)widget; (void)event;
    p->quitting=true;
    bool busy=p->render && p->render->thread;
    if (busy) atomic_store(&p->render->work.cancel,true);
    if (p->updates.thread) { atomic_store(&p->updates.job.cancel,true); busy=true; }
    if (p->pid>0) stop(p);
    else if (!busy) ui.gtk_main_quit();
    return TRUE;
}

int wd_gui(int argc,char **argv,WdOptions *initial)
{
    if (!load() || !ui.gtk_init_check(nullptr,nullptr)) {
        fputs("The editor needs GTK 3.24 and a graphical session. For CLI options use --help.\n",stderr);
        return 1;
    }
    setlocale(LC_NUMERIC,"C");
    Panel panel={.o=initial,.executable=argv[0],.control=-1,.selected=-1,.prefs=wd_user_read()},*p=&panel;
    wd_user_apply(&p->prefs,initial,argc,argv);
    p->builder=ui.gtk_builder_new_from_string((const char *)interface,sizeof(interface));
    if (!p->builder) return 1;
    GtkCssProvider *css=ui.gtk_css_provider_new();
    ui.gtk_css_provider_load_from_data(css,(const char *)theme,sizeof(theme),nullptr);
    ui.gtk_style_context_add_provider_for_screen(ui.gdk_screen_get_default(),(GtkStyleProvider *)css,
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    ui.g_object_unref(css);
    GtkWidget *empty=ui.gtk_label_new("Добавьте фото и видео или откройте плейлист");
    ui.gtk_list_box_set_placeholder(LIST,empty);
    ui.gtk_widget_show_all(empty);
    const char *desktop=getenv("XDG_CURRENT_DESKTOP");
    bool mate=initial->backend==WD_DESKTOP && !initial->screen && desktop && !strcmp(desktop,"MATE");
    ui.gtk_combo_box_set_active(COMBO("backend"),mate ? WD_MATE : initial->backend);
    for (size_t i=0;i<sizeof(decoders)/sizeof(*decoders);i++)
        if (!strcmp(decoders[i],initial->hwdec)) ui.gtk_combo_box_set_active(COMBO("decoder"),(int)i);
#ifdef WD_GSTREAMER
    if (initial->player==WD_PLAYER_GST) ui.gtk_combo_box_set_active(COMBO("decoder"),GST_INDEX);
#else
    ui.gtk_combo_box_text_remove((GtkComboBoxText *)COMBO("decoder"),GST_INDEX);
#endif
    ui.gtk_range_set_value(VOLUME,initial->volume);
    ui.gtk_toggle_button_set_active(AUTO_PAUSE,initial->auto_pause);
    ui.gtk_spin_button_set_value(UNLOAD,initial->unload_seconds);
    ui.gtk_toggle_button_set_active(SYNC,initial->sync_hidden);
    ui.gtk_spin_button_set_value(FADE,initial->fade_ms/1000.);
    ui.gtk_widget_show_all(WIDGET("scale_body"));
    ui.gtk_widget_show_all(WIDGET("pause_body"));
    ui.gtk_widget_show_all(WIDGET("about_body"));
    ui.gtk_widget_show_all(WIDGET("release_body"));
    ui.gtk_label_set_text((GtkLabel *)GET("about_version"),"Версия " WD_VERSION "   ·   Linux   ·   C23");
    ui.gtk_label_set_text((GtkLabel *)GET("installed"),"Установлена версия " WD_VERSION);
    ui.gtk_combo_box_set_active(COMBO("update_mode"),p->prefs.mode);
    CONNECT("update_mode","changed",release_mode);
    CONNECT("release_action","clicked",release_clicked);
    CONNECT("release_later","clicked",release_clicked);
    CONNECT("release_yes","clicked",release_clicked);
    CONNECT("release_no","clicked",release_clicked);
    CONNECT("release_popup","closed",release_closed);
    CONNECT("about_updates","clicked",release_clicked);
    pause_available(nullptr,p);
    if (initial->screen) {
        char number[16];
        snprintf(number,sizeof(number),"%d",initial->screen);
        ui.gtk_entry_set_text(ENTRY("screen"),number);
    } else if (strcmp(initial->output,"*")) ui.gtk_entry_set_text(ENTRY("screen"),initial->output);
    const char *buttons[]={"add","save","open","up","down","remove","apply","previous","pause","next","stop"};
    for (size_t i=0;i<sizeof(buttons)/sizeof(*buttons);i++) CONNECT(buttons[i],"clicked",clicked);
    CONNECT("window","delete-event",closing);
    CONNECT("playlist","row-selected",selected_item);
    CONNECT("order","changed",changed);
    CONNECT("fit","changed",changed);
    CONNECT("seconds","value-changed",changed);
    CONNECT("clock","changed",changed);
    CONNECT("volume","value-changed",volume);
    CONNECT("backend","changed",pause_available);
    CONNECT("auto_pause","toggled",pause_settings);
    CONNECT("unload_after","value-changed",pause_settings);
    CONNECT("sync_hidden","toggled",pause_settings);
    CONNECT("fade","value-changed",pause_settings);
    CONNECT("scale_size","changed",render_change);
    CONNECT("scale_detail","changed",render_change);
    CONNECT("scale_run","clicked",render_change);
    CONNECT("scale_use","clicked",render_change);
    ui.gtk_window_set_transient_for((GtkWindow *)GET("comparison"),(GtkWindow *)GET("window"));
    ui.gtk_widget_add_events(WIDGET("proof_image"),GDK_BUTTON_PRESS_MASK|GDK_BUTTON1_MOTION_MASK);
    CONNECT("scale_compare","clicked",proof_open);
    CONNECT("proof_image","draw",proof_draw);
    CONNECT("proof_image","button-press-event",proof_drag);
    CONNECT("proof_image","motion-notify-event",proof_drag);
    CONNECT("proof_sample","changed",proof_change);
    CONNECT("proof_detail","changed",proof_change);
    CONNECT("proof_split","value-changed",proof_redraw);
    CONNECT("proof_zoom","toggled",proof_redraw);
    CONNECT("proof_ok","clicked",proof_close);
    CONNECT("comparison","delete-event",proof_delete);
    CONNECT("comparison","key-press-event",proof_key);
    redraw(p,0);
    if (mate) status(p,"MATE сохранит последнее фото на рабочем столе после выхода.");
    ui.gtk_widget_show_all(WIDGET("window"));
    release_mode(nullptr,p);
    ui.gtk_main();
    p->updating=true;
    if (p->save_prefs) {
        ui.g_source_remove(p->save_prefs);
        flush_prefs(p);
    }
    if (p->updates.clock) ui.g_source_remove(p->updates.clock);
    if (p->updates.timer) ui.g_source_remove(p->updates.timer);
    if (p->updates.thread) {
        atomic_store(&p->updates.job.cancel,true);
        ui.g_thread_join(p->updates.thread);
    }
    wd_release_clear(&p->updates.job,false);
    release_export(p->render);
    p->render=nullptr;
    release_export(p->proof);
    p->proof=nullptr;
    ui.gtk_widget_destroy(WIDGET("comparison"));
    ui.gtk_widget_destroy(WIDGET("window"));
    ui.g_object_unref(p->builder);
    return 0;
}
