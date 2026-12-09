#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <pulse/simple.h>
#include <pulse/error.h>
#include <pulse/sample.h>
#include <linux/input.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define APP_ID "ru.serotoninja.Klak"
#define RATE 44100
#define BLOCK 441
#define MAX_CLIPS 96
#define KEY_COUNT 4
#define INPUT_GROUP_COMMAND "sudo usermod -aG input \"$USER\""

enum { SOUND_KEY, SOUND_SPACE, SOUND_ENTER, SOUND_BACKSPACE };
static const char *sound_files[KEY_COUNT] = {"key.wav", "space.wav", "enter.wav", "backspace.wav"};

typedef struct { int16_t *pcm; gsize frames; } Sample;
typedef struct { char *name, *path; Sample sounds[KEY_COUNT]; GPtrArray *key_variants; } Theme;
typedef struct { const int16_t *pcm; gsize frames, pos; } Clip;
typedef struct {
    GtkApplication *gtk_app;
    GtkWindow *window;
    GtkLabel *status;
    GtkDropDown *theme_dropdown;
    GtkCheckButton *autostart_check;
    GtkCheckButton *start_minimized_check;
    GtkWidget *toggle_button;
    GtkWidget *input_help_button;
    GtkStringList *theme_names;
    GPtrArray *themes;
    Theme *current_theme;
    GMutex theme_mutex;
    GAsyncQueue *audio_queue;
    GThread *audio_thread, *input_thread;
    gint stopping, enabled, volume, input_devices, input_denied, input_scanned, audio_failed;
    GDBusConnection *bus;
    GDBusNodeInfo *sni_node;
    GDBusNodeInfo *menu_node;
    guint sni_registration;
    guint menu_registration;
    char *sni_bus_name;
    gboolean tray_available;
    gboolean autostart;
    gboolean start_minimized;
    char *selected_theme;
} App;

static App app;

static gboolean set_status_main(gpointer data) {
    const char *message = data;
    if (app.status) gtk_label_set_text(app.status, message);
    g_free(data);
    return G_SOURCE_REMOVE;
}
static void post_status(const char *message) { g_idle_add(set_status_main, g_strdup(message)); }

static uint32_t le32(const guint8 *p) { return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }
static gboolean sample_load(const char *path, Sample *out) {
    gchar *data = NULL; gsize size = 0;
    if (!g_file_get_contents(path, &data, &size, NULL) || size < 44 || memcmp(data, "RIFF", 4) || memcmp(data+8, "WAVE", 4)) { g_free(data); return FALSE; }
    guint16 format = 0, channels = 0, bits = 0; guint32 rate = 0; const guint8 *pcm = NULL; guint32 bytes = 0;
    for (gsize i=12; i+8<=size;) {
        guint32 chunk = le32((guint8*)data+i+4); gsize end = MIN(size, i+8+(gsize)chunk);
        if (!memcmp(data+i, "fmt ", 4) && chunk >= 16) { format=data[i+8]|data[i+9]<<8; channels=data[i+10]|data[i+11]<<8; rate=le32((guint8*)data+i+12); bits=data[i+22]|data[i+23]<<8; }
        if (!memcmp(data+i, "data", 4)) { pcm=(guint8*)data+i+8; bytes=(guint32)(end-(i+8)); }
        i = end + (chunk & 1);
    }
    if (format!=1 || channels!=1 || rate!=RATE || bits!=16 || !pcm || !bytes) { g_free(data); return FALSE; }
    out->frames=bytes/2; out->pcm=g_memdup2(pcm, out->frames*2); g_free(data); return TRUE;
}
static void theme_free(gpointer ptr) {
    Theme *t=ptr; if (!t) return;
    for (int i=0;i<KEY_COUNT;i++) g_free(t->sounds[i].pcm);
    if (t->key_variants) {
        for (guint i=0;i<t->key_variants->len;i++) { Sample *s=g_ptr_array_index(t->key_variants,i); g_free(s->pcm); g_free(s); }
        g_ptr_array_unref(t->key_variants);
    }
    g_free(t->name); g_free(t->path); g_free(t);
}
static Theme *theme_open(const char *directory) {
    char *manifest=g_build_filename(directory,"theme.ini",NULL);
    GKeyFile *kf=g_key_file_new(); GError *err=NULL;
    if (!g_key_file_load_from_file(kf,manifest,G_KEY_FILE_NONE,&err)) { g_clear_error(&err); g_key_file_unref(kf); g_free(manifest); return NULL; }
    Theme *t=g_new0(Theme,1); t->path=g_strdup(directory); t->name=g_key_file_get_string(kf,"Theme","Name",NULL);
    g_free(manifest); g_key_file_unref(kf);
    if (!t->name) { theme_free(t); return NULL; }
    for (int i=0;i<KEY_COUNT;i++) {
        char *path=g_build_filename(directory,sound_files[i],NULL);
        gboolean ok=sample_load(path,&t->sounds[i]); g_free(path);
        if (!ok) { theme_free(t); return NULL; }
    }
    t->key_variants=g_ptr_array_new(); GDir *dir=g_dir_open(directory,0,NULL); const char *entry;
    while (dir && (entry=g_dir_read_name(dir))) {
        if (!g_str_has_prefix(entry,"key-") || !g_str_has_suffix(entry,".wav")) continue;
        char *path=g_build_filename(directory,entry,NULL); Sample *s=g_new0(Sample,1);
        if (sample_load(path,s)) g_ptr_array_add(t->key_variants,s); else g_free(s);
        g_free(path);
    }
    if (dir) g_dir_close(dir);
    return t;
}
static gboolean scan_theme_dir(const char *path) {
    GDir *dir=g_dir_open(path,0,NULL); if (!dir) return FALSE;
    const char *name; gboolean changed=FALSE;
    while ((name=g_dir_read_name(dir))) {
        char *sub=g_build_filename(path,name,NULL); Theme *t=theme_open(sub); g_free(sub);
        if (!t) continue;
        gboolean exists=FALSE;
        for (guint i=0;i<app.themes->len;i++) if (!g_strcmp0(((Theme*)g_ptr_array_index(app.themes,i))->path,t->path)) exists=TRUE;
        if (exists) theme_free(t); else { g_ptr_array_add(app.themes,t); changed=TRUE; }
    }
    g_dir_close(dir); return changed;
}
static void load_themes(void) {
    char *exe=g_file_read_link("/proc/self/exe",NULL); char *base=exe?g_path_get_dirname(exe):g_get_current_dir();
    char *local=g_build_filename(g_get_user_data_dir(),"klak","themes",NULL);
    char *bundled=g_build_filename(base,"themes",NULL);
    char *flatpak=g_build_filename("/app","share","klak","themes",NULL);
    g_mkdir_with_parents(local,0755);
    scan_theme_dir(bundled); scan_theme_dir("/usr/share/klak/themes"); scan_theme_dir(flatpak); scan_theme_dir(local);
    g_free(exe); g_free(base); g_free(local); g_free(bundled); g_free(flatpak);
}

static gpointer audio_main(gpointer unused) {
    pa_sample_spec spec={.format=PA_SAMPLE_S16LE,.rate=RATE,.channels=1}; int error=0;
    GRand *rng=g_rand_new();
    pa_simple *stream=pa_simple_new(NULL,"Klak",PA_STREAM_PLAYBACK,NULL,"Typewriter sounds",&spec,NULL,NULL,&error);
    if (!stream) { char *msg=g_strdup_printf("Не удалось открыть аудио: %s",pa_strerror(error)); g_atomic_int_set(&app.audio_failed,1); post_status(msg); g_free(msg); g_rand_free(rng); return NULL; }
    Clip clips[MAX_CLIPS]={0};
    while (!g_atomic_int_get(&app.stopping)) {
        if (!g_atomic_int_get(&app.enabled)) {
            while (g_async_queue_try_pop(app.audio_queue)) { }
            memset(clips,0,sizeof(clips)); g_usleep(10000); continue;
        }
        gpointer item;
        while ((item=g_async_queue_try_pop(app.audio_queue))) {
            int kind=GPOINTER_TO_INT(item)-1;
            if (kind<0||kind>=KEY_COUNT) continue;
            g_mutex_lock(&app.theme_mutex); Theme *t=app.current_theme; Sample *s=t?&t->sounds[kind]:NULL;
            if (kind==SOUND_KEY && t && t->key_variants && t->key_variants->len) s=g_ptr_array_index(t->key_variants,g_rand_int_range(rng,0,t->key_variants->len));
            if (s && s->frames) for (int j=0;j<MAX_CLIPS;j++) if (!clips[j].pcm) { clips[j]=(Clip){s->pcm,s->frames,0}; break; }
            g_mutex_unlock(&app.theme_mutex);
        }
        gboolean has=FALSE; for (int j=0;j<MAX_CLIPS;j++) if (clips[j].pcm) { has=TRUE; break; }
        if (!has) { g_usleep(5000); continue; }
        int16_t out[BLOCK]; int vol=g_atomic_int_get(&app.volume);
        for (int i=0;i<BLOCK;i++) {
            int sum=0;
            for (int j=0;j<MAX_CLIPS;j++) if (clips[j].pcm) {
                sum+=clips[j].pcm[clips[j].pos++];
                if (clips[j].pos>=clips[j].frames) clips[j]=(Clip){0};
            }
            out[i]=(int16_t)CLAMP(sum*vol/100,-32768,32767);
        }
        if (pa_simple_write(stream,out,sizeof(out),&error)<0) break;
    }
    pa_simple_drain(stream,&error); pa_simple_free(stream); g_rand_free(rng); return NULL;
}

typedef struct { int fd; char *path; } Input;
static gboolean is_keyboard(int fd) {
    unsigned long bits[(KEY_MAX+8*sizeof(long))/(8*sizeof(long))]={0};
    if (ioctl(fd,EVIOCGBIT(EV_KEY,sizeof(bits)),bits)<0) return FALSE;
    return (bits[KEY_A/(8*sizeof(long))] & (1ul<<(KEY_A%(8*sizeof(long))))) &&
           (bits[KEY_ENTER/(8*sizeof(long))] & (1ul<<(KEY_ENTER%(8*sizeof(long)))));
}
static gboolean known_input(GPtrArray *inputs,const char *path) {
    for (guint i=0;i<inputs->len;i++) if (!g_strcmp0(((Input*)g_ptr_array_index(inputs,i))->path,path)) return TRUE;
    return FALSE;
}
static gpointer input_main(gpointer unused) {
    GPtrArray *inputs=g_ptr_array_new_with_free_func(g_free); gint64 last_scan=0;
    while (!g_atomic_int_get(&app.stopping)) {
        gint64 now=g_get_monotonic_time();
        if (now-last_scan>G_TIME_SPAN_SECOND*2) {
            gboolean denied=FALSE;
            DIR *d=opendir("/dev/input"); if (d) { struct dirent *e;
                while ((e=readdir(d))) if (g_str_has_prefix(e->d_name,"event")) {
                    char *path=g_build_filename("/dev/input",e->d_name,NULL); if (!known_input(inputs,path)) {
                        int fd=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
                        if (fd>=0 && is_keyboard(fd)) { Input *in=g_new0(Input,1); in->fd=fd; in->path=path; g_ptr_array_add(inputs,in); }
                        else { if (fd<0 && (errno==EACCES||errno==EPERM)) denied=TRUE; if (fd>=0) close(fd); g_free(path); }
                    } else g_free(path);
                } closedir(d);
            }
            last_scan=now; g_atomic_int_set(&app.input_devices,inputs->len); g_atomic_int_set(&app.input_denied,denied); g_atomic_int_set(&app.input_scanned,1);
        }
        struct pollfd *pf=g_new0(struct pollfd,inputs->len);
        for (guint i=0;i<inputs->len;i++) pf[i]=(struct pollfd){.fd=((Input*)g_ptr_array_index(inputs,i))->fd,.events=POLLIN};
        int ready=poll(pf,inputs->len,200);
        if (ready>0) for (guint i=0;i<inputs->len;i++) if (pf[i].revents&POLLIN) {
            struct input_event ev;
            while (read(pf[i].fd,&ev,sizeof(ev))==(ssize_t)sizeof(ev)) if (ev.type==EV_KEY && ev.value==1 && g_atomic_int_get(&app.enabled)) {
                int kind=ev.code==KEY_SPACE?SOUND_SPACE:(ev.code==KEY_ENTER||ev.code==KEY_KPENTER)?SOUND_ENTER:ev.code==KEY_BACKSPACE?SOUND_BACKSPACE:SOUND_KEY;
                g_async_queue_push(app.audio_queue,GINT_TO_POINTER(kind+1));
            }
        }
        g_free(pf);
    }
    for (guint i=0;i<inputs->len;i++) { Input *in=g_ptr_array_index(inputs,i); close(in->fd); g_free(in->path); }
    g_ptr_array_free(inputs,TRUE); return NULL;
}

static void save_config(void) {
    GKeyFile *kf=g_key_file_new(); if (app.selected_theme) g_key_file_set_string(kf,"Settings","Theme",app.selected_theme);
    g_key_file_set_integer(kf,"Settings","Volume",g_atomic_int_get(&app.volume));
    g_key_file_set_boolean(kf,"Settings","Enabled",g_atomic_int_get(&app.enabled));
    g_key_file_set_boolean(kf,"Settings","Autostart",app.autostart);
    g_key_file_set_boolean(kf,"Settings","StartMinimized",app.start_minimized);
    gsize n; char *contents=g_key_file_to_data(kf,&n,NULL); char *dir=g_build_filename(g_get_user_config_dir(),"klak",NULL); g_mkdir_with_parents(dir,0755);
    char *path=g_build_filename(dir,"settings.ini",NULL); g_file_set_contents(path,contents,n,NULL);
    g_free(path); g_free(dir); g_free(contents); g_key_file_unref(kf);
}
static void load_config(void) {
    char *path=g_build_filename(g_get_user_config_dir(),"klak","settings.ini",NULL); GKeyFile *kf=g_key_file_new();
    if (g_key_file_load_from_file(kf,path,G_KEY_FILE_NONE,NULL)) {
        app.selected_theme=g_key_file_get_string(kf,"Settings","Theme",NULL);
        g_atomic_int_set(&app.volume,CLAMP(g_key_file_get_integer(kf,"Settings","Volume",NULL),0,100));
        g_atomic_int_set(&app.enabled,g_key_file_get_boolean(kf,"Settings","Enabled",NULL));
        app.autostart=g_key_file_get_boolean(kf,"Settings","Autostart",NULL);
        app.start_minimized=g_key_file_get_boolean(kf,"Settings","StartMinimized",NULL);
    }
    if (!app.volume) g_atomic_int_set(&app.volume,65);
    g_free(path); g_key_file_unref(kf);
}

static char *desktop_exec_quote(const char *value) {
    GString *quoted=g_string_new("\"");
    for (const char *p=value;*p;p++) {
        if (*p=='\\' || *p=='\"' || *p=='`' || *p=='$') g_string_append_c(quoted,'\\');
        g_string_append_c(quoted,*p);
    }
    g_string_append_c(quoted,'\"');
    return g_string_free(quoted,FALSE);
}

static gboolean set_autostart_file(gboolean enabled) {
    char *dir=g_build_filename(g_get_user_config_dir(),"autostart",NULL);
    char *path=g_build_filename(dir,"klak.desktop",NULL);
    gboolean ok=TRUE;
    if (enabled) {
        char executable[4096]; ssize_t len=readlink("/proc/self/exe",executable,sizeof(executable)-1);
        if (len<0) ok=FALSE;
        else {
            executable[len]='\0'; char *exec=desktop_exec_quote(executable);
            char *contents=g_strdup_printf("[Desktop Entry]\nType=Application\nName=Клак — звуки печатной машинки\nComment=Механические звуки клавиш в фоне\nExec=%s\nIcon=ru.serotoninja.Klak\nTerminal=false\nX-GNOME-Autostart-enabled=true\n",exec);
            ok=g_mkdir_with_parents(dir,0755)==0 && g_file_set_contents(path,contents,-1,NULL);
            g_free(contents); g_free(exec);
        }
    } else if (g_file_test(path,G_FILE_TEST_EXISTS) && g_unlink(path)!=0) ok=FALSE;
    g_free(path); g_free(dir); return ok;
}

static void autostart_toggled(GtkCheckButton *button,gpointer unused) {
    gboolean enabled=gtk_check_button_get_active(button);
    if (!set_autostart_file(enabled)) {
        gtk_check_button_set_active(button,!enabled);
        post_status("Не удалось изменить настройку автозапуска.");
        return;
    }
    app.autostart=enabled; save_config();
}

static void start_minimized_toggled(GtkCheckButton *button,gpointer unused) {
    app.start_minimized=gtk_check_button_get_active(button);
    save_config();
}

static void select_theme(GtkDropDown *dropdown,GParamSpec *pspec,gpointer unused) {
    guint selected=gtk_drop_down_get_selected(dropdown); if (selected>=app.themes->len) return;
    Theme *t=g_ptr_array_index(app.themes,selected); g_mutex_lock(&app.theme_mutex); app.current_theme=t; g_mutex_unlock(&app.theme_mutex);
    g_free(app.selected_theme); app.selected_theme=g_strdup(t->path); save_config();
}
static void show_window(void) { if (app.window) { gtk_window_present(app.window); } }
static gboolean close_to_tray(GtkWindow *window,gpointer data) {
    if (!app.tray_available) return FALSE;
    gtk_widget_set_visible(GTK_WIDGET(window),FALSE); return TRUE;
}
static gboolean refresh_input_status(gpointer unused) {
    if (!app.status || !g_atomic_int_get(&app.enabled)) return G_SOURCE_CONTINUE;
    if (g_atomic_int_get(&app.audio_failed)) { gtk_label_set_text(app.status,"Аудиовыход недоступен. Проверь PipeWire или PulseAudio."); return G_SOURCE_CONTINUE; }
    if (!g_atomic_int_get(&app.input_scanned)) return G_SOURCE_CONTINUE;
    if (g_atomic_int_get(&app.input_devices)>0) {
        gtk_label_set_text(app.status,"Звуки включены — можно печатать");
        if (app.input_help_button) gtk_widget_set_visible(app.input_help_button,FALSE);
    }
    else {
        gboolean denied=g_atomic_int_get(&app.input_denied);
        gtk_label_set_text(app.status,denied
            ? "Нет доступа к клавиатуре (/dev/input).\nДобавь пользователя в группу input командой ниже, затем выйди из сеанса и войди снова."
            : "Клавиатура не найдена — подключи её и включи звуки снова.");
        if (app.input_help_button) gtk_widget_set_visible(app.input_help_button,denied);
    }
    return G_SOURCE_CONTINUE;
}
static void copy_input_group_command(GtkButton *button,gpointer unused) {
    GdkDisplay *display=gtk_widget_get_display(GTK_WIDGET(button));
    gdk_clipboard_set_text(gdk_display_get_clipboard(display),INPUT_GROUP_COMMAND);
    gtk_button_set_label(button,"Команда скопирована");
}
static void toggle_sound(GtkButton *button,gpointer unused) {
    gboolean on=!g_atomic_int_get(&app.enabled); g_atomic_int_set(&app.enabled,on);
    gtk_button_set_label(button,on?"Выключить звуки":"Включить звуки");
    if (!on && app.input_help_button) {
        gtk_widget_set_visible(app.input_help_button,FALSE);
        gtk_button_set_label(GTK_BUTTON(app.input_help_button),"Скопировать команду");
    }
    if (app.status) gtk_label_set_text(app.status,on?"Звуки включены — можно печатать":"Остановлено");
    save_config();
}
static void volume_changed(GtkRange *range,gpointer unused) { g_atomic_int_set(&app.volume,(gint)gtk_range_get_value(range)); save_config(); }

static void copy_directory(GFile *src,GFile *dst,GError **error) {
    g_file_make_directory_with_parents(dst,NULL,NULL);
    GFileEnumerator *it=g_file_enumerate_children(src,"standard::name,standard::type",G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,NULL,error); if (!it) return;
    GFileInfo *info;
    while ((info=g_file_enumerator_next_file(it,NULL,error))) {
        const char *name=g_file_info_get_name(info); GFile *a=g_file_get_child(src,name),*b=g_file_get_child(dst,name);
        if (g_file_info_get_file_type(info)==G_FILE_TYPE_DIRECTORY) copy_directory(a,b,error);
        else g_file_copy(a,b,G_FILE_COPY_OVERWRITE,NULL,NULL,NULL,error);
        g_object_unref(a); g_object_unref(b); g_object_unref(info); if (*error) break;
    }
    g_object_unref(it);
}
static void chooser_done(GObject *source,GAsyncResult *result,gpointer unused) {
    GError *pick_error=NULL;
    GFile *src=gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source),result,&pick_error);
    if (pick_error && !g_error_matches(pick_error,G_IO_ERROR,G_IO_ERROR_CANCELLED)) gtk_label_set_text(app.status,pick_error->message);
    g_clear_error(&pick_error);
    if (src) {
        char *base=g_file_get_basename(src);
        char *root=g_build_filename(g_get_user_data_dir(),"klak","themes",NULL); g_mkdir_with_parents(root,0755);
        GFile *parent=g_file_new_for_path(root); GFile *dst=g_file_get_child(parent,base); GError *err=NULL; copy_directory(src,dst,&err);
        if (err) { gtk_label_set_text(app.status,err->message); g_clear_error(&err); }
        else {
            guint old=app.themes->len; scan_theme_dir(root);
            if (app.themes->len>old) {
                Theme *last=g_ptr_array_index(app.themes,app.themes->len-1);
                gtk_string_list_append(app.theme_names,last->name);
                gtk_drop_down_set_selected(app.theme_dropdown,app.themes->len-1);
                gtk_label_set_text(app.status,"Тема добавлена");
            } else gtk_label_set_text(app.status,"Не удалось загрузить тему: проверь theme.ini и WAV-файлы");
        }
        g_object_unref(dst); g_object_unref(parent); g_object_unref(src); g_free(root); g_free(base);
    }
    g_object_unref(source);
}
static void install_theme(GtkButton *button,gpointer unused) {
    GtkFileDialog *dialog=gtk_file_dialog_new(); gtk_file_dialog_set_title(dialog,"Выбери папку темы");
    gtk_file_dialog_select_folder(dialog,app.window,NULL,chooser_done,NULL);
    g_object_unref(dialog);
}

static const char sni_xml[]=
"<node><interface name='org.kde.StatusNotifierItem'>"
"<method name='Activate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
"<method name='SecondaryActivate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
"<method name='ContextMenu'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
"<method name='Scroll'><arg type='i' direction='in'/><arg type='s' direction='in'/></method>"
"<property name='Category' type='s' access='read'/><property name='Id' type='s' access='read'/><property name='Title' type='s' access='read'/><property name='Status' type='s' access='read'/><property name='WindowId' type='i' access='read'/><property name='IconName' type='s' access='read'/><property name='IconPixmap' type='a(iiay)' access='read'/><property name='OverlayIconName' type='s' access='read'/><property name='OverlayIconPixmap' type='a(iiay)' access='read'/><property name='AttentionIconName' type='s' access='read'/><property name='AttentionIconPixmap' type='a(iiay)' access='read'/><property name='AttentionMovieName' type='s' access='read'/><property name='ToolTip' type='(sa(iiay)ss)' access='read'/><property name='ItemIsMenu' type='b' access='read'/><property name='Menu' type='o' access='read'/></interface></node>";
static const char menu_xml[]=
"<node><interface name='com.canonical.dbusmenu'>"
"<method name='GetLayout'><arg type='i' direction='in'/><arg type='i' direction='in'/><arg type='as' direction='in'/><arg type='u' direction='out'/><arg type='(ia{sv}av)' direction='out'/></method>"
"<method name='GetGroupProperties'><arg type='ai' direction='in'/><arg type='as' direction='in'/><arg type='a(ia{sv})' direction='out'/></method>"
"<method name='Event'><arg type='i' direction='in'/><arg type='s' direction='in'/><arg type='v' direction='in'/><arg type='u' direction='in'/></method>"
"<method name='EventGroup'><arg type='a(isvu)' direction='in'/><arg type='a(is)' direction='out'/></method>"
"<method name='AboutToShow'><arg type='i' direction='in'/><arg type='b' direction='out'/></method>"
"<method name='AboutToShowGroup'><arg type='ai' direction='in'/><arg type='ai' direction='out'/><arg type='ai' direction='out'/></method>"
"<property name='Version' type='u' access='read'/><property name='TextDirection' type='s' access='read'/><property name='Status' type='s' access='read'/><property name='IconThemePath' type='as' access='read'/></interface></node>";
static GVariant *empty_pixmap(void) { return g_variant_new_array(G_VARIANT_TYPE("(iiay)"),NULL,0); }
static GVariant *sni_property(const char *name) {
    if (!strcmp(name,"Category")) return g_variant_new_string("ApplicationStatus");
    if (!strcmp(name,"Id")) return g_variant_new_string("klak");
    if (!strcmp(name,"Title")) return g_variant_new_string("Клак");
    if (!strcmp(name,"Status")) return g_variant_new_string("Active");
    if (!strcmp(name,"WindowId")) return g_variant_new_int32(0);
    if (!strcmp(name,"IconName")) return g_variant_new_string("input-keyboard");
    if (!strcmp(name,"IconPixmap")||!strcmp(name,"OverlayIconPixmap")||!strcmp(name,"AttentionIconPixmap")) return empty_pixmap();
    if (!strcmp(name,"OverlayIconName")||!strcmp(name,"AttentionIconName")||!strcmp(name,"AttentionMovieName")) return g_variant_new_string("");
    if (!strcmp(name,"ToolTip")) return g_variant_new("(s@a(iiay)ss)","input-keyboard",empty_pixmap(),"Клак","Звуки печатной машинки");
    if (!strcmp(name,"ItemIsMenu")) return g_variant_new_boolean(FALSE);
    if (!strcmp(name,"Menu")) return g_variant_new_object_path("/");
    return NULL;
}
static void sni_method(GDBusConnection *c,const gchar *sender,const gchar *path,const gchar *iface,const gchar *method,GVariant *params,GDBusMethodInvocation *inv,gpointer data) {
    if (!strcmp(method,"Activate")||!strcmp(method,"SecondaryActivate")||!strcmp(method,"ContextMenu")) show_window();
    g_dbus_method_invocation_return_value(inv,NULL);
}
static GVariant *sni_get(GDBusConnection *c,const gchar *sender,const gchar *path,const gchar *iface,const gchar *property,GError **error,gpointer data) { return sni_property(property); }
static const GDBusInterfaceVTable sni_vtable={sni_method,sni_get,NULL,{0}};
static GVariant *menu_layout_item(int id,const char *label) {
    GVariantBuilder props,children; g_variant_builder_init(&props,G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&props,"{sv}","label",g_variant_new_string(label));
    g_variant_builder_add(&props,"{sv}","enabled",g_variant_new_boolean(TRUE));
    g_variant_builder_add(&props,"{sv}","visible",g_variant_new_boolean(TRUE));
    g_variant_builder_init(&children,G_VARIANT_TYPE("av"));
    return g_variant_new("(i@a{sv}@av)",id,g_variant_builder_end(&props),g_variant_builder_end(&children));
}
static void menu_method(GDBusConnection *c,const gchar *sender,const gchar *path,const gchar *iface,const gchar *method,GVariant *params,GDBusMethodInvocation *inv,gpointer data) {
    if (!strcmp(method,"GetLayout")) {
        GVariantBuilder props,children; g_variant_builder_init(&props,G_VARIANT_TYPE("a{sv}")); g_variant_builder_init(&children,G_VARIANT_TYPE("av"));
        g_variant_builder_add(&children,"v",menu_layout_item(1,"Открыть Клак"));
        g_variant_builder_add(&children,"v",menu_layout_item(2,g_atomic_int_get(&app.enabled)?"Выключить звуки":"Включить звуки"));
        g_variant_builder_add(&children,"v",menu_layout_item(3,"Выход"));
        GVariant *root=g_variant_new("(i@a{sv}@av)",0,g_variant_builder_end(&props),g_variant_builder_end(&children));
        g_dbus_method_invocation_return_value(inv,g_variant_new("(u@(ia{sv}av))",1u,root));
    } else if (!strcmp(method,"GetGroupProperties")) {
        GVariantBuilder empty; g_variant_builder_init(&empty,G_VARIANT_TYPE("a(ia{sv})"));
        g_dbus_method_invocation_return_value(inv,g_variant_new("(@a(ia{sv}))",g_variant_builder_end(&empty)));
    } else if (!strcmp(method,"AboutToShow")) {
        g_dbus_method_invocation_return_value(inv,g_variant_new("(b)",FALSE));
    } else if (!strcmp(method,"AboutToShowGroup")) {
        GVariantBuilder a,b; g_variant_builder_init(&a,G_VARIANT_TYPE("ai")); g_variant_builder_init(&b,G_VARIANT_TYPE("ai"));
        g_dbus_method_invocation_return_value(inv,g_variant_new("(@ai@ai)",g_variant_builder_end(&a),g_variant_builder_end(&b)));
    } else if (!strcmp(method,"Event")) {
        gint id; const char *event; GVariant *value; guint timestamp;
        g_variant_get(params,"(isvu)",&id,&event,&value,&timestamp);
        if (!strcmp(event,"clicked")) {
            if (id==1) show_window();
            else if (id==2 && app.toggle_button) toggle_sound(GTK_BUTTON(app.toggle_button),NULL);
            else if (id==3) g_application_quit(G_APPLICATION(app.gtk_app));
        }
        g_variant_unref(value); g_dbus_method_invocation_return_value(inv,NULL);
    } else if (!strcmp(method,"EventGroup")) {
        GVariantBuilder empty; g_variant_builder_init(&empty,G_VARIANT_TYPE("a(is)"));
        g_dbus_method_invocation_return_value(inv,g_variant_new("(@a(is))",g_variant_builder_end(&empty)));
    } else g_dbus_method_invocation_return_error(inv,G_DBUS_ERROR,G_DBUS_ERROR_UNKNOWN_METHOD,"Unknown menu method");
}
static GVariant *menu_get(GDBusConnection *c,const gchar *sender,const gchar *path,const gchar *iface,const gchar *property,GError **error,gpointer data) {
    if (!strcmp(property,"Version")) return g_variant_new_uint32(3);
    if (!strcmp(property,"TextDirection")) return g_variant_new_string("ltr");
    if (!strcmp(property,"Status")) return g_variant_new_string("normal");
    if (!strcmp(property,"IconThemePath")) return g_variant_new_strv(NULL,0);
    return NULL;
}
static const GDBusInterfaceVTable menu_vtable={menu_method,menu_get,NULL,{0}};
static void register_tray(void) {
    app.bus=g_bus_get_sync(G_BUS_TYPE_SESSION,NULL,NULL); if (!app.bus) return;
    app.sni_node=g_dbus_node_info_new_for_xml(sni_xml,NULL); app.menu_node=g_dbus_node_info_new_for_xml(menu_xml,NULL); if (!app.sni_node||!app.menu_node) return;
    app.sni_registration=g_dbus_connection_register_object(app.bus,"/StatusNotifierItem",app.sni_node->interfaces[0],&sni_vtable,NULL,NULL,NULL);
    if (!app.sni_registration) return;
    app.menu_registration=g_dbus_connection_register_object(app.bus,"/",app.menu_node->interfaces[0],&menu_vtable,NULL,NULL,NULL);
    app.sni_bus_name=g_strdup(APP_ID);
    GVariant *owned=g_dbus_connection_call_sync(app.bus,"org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","RequestName",g_variant_new("(su)",app.sni_bus_name,4u),G_VARIANT_TYPE("(u)"),G_DBUS_CALL_FLAGS_NONE,500,NULL,NULL);
    guint32 result=0; if (owned) { g_variant_get(owned,"(u)",&result); g_variant_unref(owned); }
    if (result!=1 && result!=4) return;
    GVariant *reply=g_dbus_connection_call_sync(app.bus,"org.kde.StatusNotifierWatcher","/StatusNotifierWatcher","org.kde.StatusNotifierWatcher","RegisterStatusNotifierItem",g_variant_new("(s)",app.sni_bus_name),NULL,G_DBUS_CALL_FLAGS_NO_AUTO_START,500,NULL,NULL);
    if (reply) { g_variant_unref(reply); app.tray_available=TRUE; }
}

static void build_ui(GtkApplication *gtk_app) {
    app.window=GTK_WINDOW(gtk_application_window_new(gtk_app)); gtk_window_set_title(app.window,"Клак — звуки печатной машинки"); gtk_window_set_default_size(app.window,440,600);
    GtkWidget *box=gtk_box_new(GTK_ORIENTATION_VERTICAL,14); gtk_widget_set_margin_top(box,24); gtk_widget_set_margin_bottom(box,24); gtk_widget_set_margin_start(box,24); gtk_widget_set_margin_end(box,24); gtk_window_set_child(app.window,box);
    GtkWidget *title=gtk_label_new("Клак"); gtk_widget_add_css_class(title,"title-1"); gtk_widget_set_halign(title,GTK_ALIGN_START); gtk_box_append(GTK_BOX(box),title);
    GtkWidget *sub=gtk_label_new("Печатная машинка для твоей клавиатуры"); gtk_widget_add_css_class(sub,"dim-label"); gtk_widget_set_halign(sub,GTK_ALIGN_START); gtk_box_append(GTK_BOX(box),sub);
    app.status=GTK_LABEL(gtk_label_new(g_atomic_int_get(&app.enabled)?"Звуки включены — можно печатать":"Остановлено")); gtk_widget_add_css_class(GTK_WIDGET(app.status),"heading"); gtk_label_set_wrap(app.status,TRUE); gtk_label_set_selectable(app.status,TRUE); gtk_widget_set_halign(GTK_WIDGET(app.status),GTK_ALIGN_START); gtk_box_append(GTK_BOX(box),GTK_WIDGET(app.status));
    app.input_help_button=gtk_button_new_with_label("Скопировать команду"); gtk_widget_set_visible(app.input_help_button,FALSE); g_signal_connect(app.input_help_button,"clicked",G_CALLBACK(copy_input_group_command),NULL); gtk_box_append(GTK_BOX(box),app.input_help_button);
    app.toggle_button=gtk_button_new_with_label(g_atomic_int_get(&app.enabled)?"Выключить звуки":"Включить звуки"); gtk_widget_add_css_class(app.toggle_button,"suggested-action"); g_signal_connect(app.toggle_button,"clicked",G_CALLBACK(toggle_sound),NULL); gtk_box_append(GTK_BOX(box),app.toggle_button);
    GtkWidget *row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10); gtk_box_append(GTK_BOX(box),row); gtk_box_append(GTK_BOX(row),gtk_label_new("Громкость"));
    GtkWidget *scale=gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL,0,100,1); gtk_widget_set_hexpand(scale,TRUE); gtk_range_set_value(GTK_RANGE(scale),g_atomic_int_get(&app.volume)); g_signal_connect(scale,"value-changed",G_CALLBACK(volume_changed),NULL); gtk_box_append(GTK_BOX(row),scale);
    gtk_box_append(GTK_BOX(box),gtk_label_new("Звуковая тема"));
    app.theme_names=gtk_string_list_new(NULL);
    for (guint i=0;i<app.themes->len;i++) gtk_string_list_append(app.theme_names,((Theme*)g_ptr_array_index(app.themes,i))->name);
    app.theme_dropdown=GTK_DROP_DOWN(gtk_drop_down_new(G_LIST_MODEL(app.theme_names),NULL)); gtk_box_append(GTK_BOX(box),GTK_WIDGET(app.theme_dropdown));
    GtkWidget *add=gtk_button_new_with_label("Установить тему из папки…"); g_signal_connect(add,"clicked",G_CALLBACK(install_theme),NULL); gtk_box_append(GTK_BOX(box),add);
    app.autostart_check=GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Запускать при входе в систему")); gtk_check_button_set_active(app.autostart_check,app.autostart); g_signal_connect(app.autostart_check,"toggled",G_CALLBACK(autostart_toggled),NULL); gtk_box_append(GTK_BOX(box),GTK_WIDGET(app.autostart_check));
    app.start_minimized_check=GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Запускать свёрнутым в трей")); gtk_check_button_set_active(app.start_minimized_check,app.start_minimized); gtk_widget_set_tooltip_text(GTK_WIDGET(app.start_minimized_check),"Скрывает окно при запуске, если системный трей доступен."); g_signal_connect(app.start_minimized_check,"toggled",G_CALLBACK(start_minimized_toggled),NULL); gtk_box_append(GTK_BOX(box),GTK_WIDGET(app.start_minimized_check));
    GtkWidget *info=gtk_label_new("Закрой окно, чтобы свернуть Клак в трей. Для работы в Wayland приложению нужен доступ к /dev/input."); gtk_label_set_wrap(GTK_LABEL(info),TRUE); gtk_widget_set_halign(info,GTK_ALIGN_START); gtk_widget_add_css_class(info,"dim-label"); gtk_box_append(GTK_BOX(box),info);
    GtkWidget *layout_info=gtk_label_new("Автопереключение раскладки: после установки RPM добавь источник «Клак — автопереключатель» в Параметры → Клавиатура → Источники ввода. В Flatpak IBus-источник не устанавливается."); gtk_label_set_wrap(GTK_LABEL(layout_info),TRUE); gtk_widget_set_halign(layout_info,GTK_ALIGN_START); gtk_widget_add_css_class(layout_info,"dim-label"); gtk_box_append(GTK_BOX(box),layout_info);
    g_signal_connect(app.theme_dropdown,"notify::selected",G_CALLBACK(select_theme),NULL);
    guint select=0; gboolean matched=FALSE;
    for (guint i=0;i<app.themes->len;i++) {
        Theme *t=g_ptr_array_index(app.themes,i);
        if ((app.selected_theme && !g_strcmp0(app.selected_theme,t->path)) || (!app.selected_theme && t==app.current_theme)) { select=i; matched=TRUE; break; }
    }
    if (!matched) for (guint i=0;i<app.themes->len;i++) if (g_ptr_array_index(app.themes,i)==app.current_theme) { select=i; break; }
    if (app.themes->len) gtk_drop_down_set_selected(app.theme_dropdown,select);
    g_signal_connect(app.window,"close-request",G_CALLBACK(close_to_tray),NULL);
    g_timeout_add_seconds(1,refresh_input_status,NULL);
    register_tray();
    if (!app.start_minimized || !app.tray_available) gtk_window_present(app.window);
}
static void activate(GtkApplication *gtk_app,gpointer unused) { if (!app.window) build_ui(gtk_app); else show_window(); }
static void shutdown(GtkApplication *gtk_app,gpointer unused) {
    save_config();
    g_atomic_int_set(&app.stopping,1); g_atomic_int_set(&app.enabled,0);
    if (app.input_thread) g_thread_join(app.input_thread);
    if (app.audio_thread) g_thread_join(app.audio_thread);
}
int main(int argc,char **argv) {
    app.themes=g_ptr_array_new_with_free_func(theme_free); app.audio_queue=g_async_queue_new(); g_mutex_init(&app.theme_mutex);
    g_atomic_int_set(&app.volume,65); load_config(); load_themes();
    if (!app.themes->len) { g_printerr("Клак: не найдено звуковых тем.\n"); return 1; }
    app.current_theme=g_ptr_array_index(app.themes,0);
    for (guint i=0;i<app.themes->len;i++) { Theme *t=g_ptr_array_index(app.themes,i); if (g_str_has_suffix(t->path,"/typewriter-cc0")) { app.current_theme=t; break; } }
    if (app.selected_theme) for (guint i=0;i<app.themes->len;i++) { Theme *t=g_ptr_array_index(app.themes,i); if (!g_strcmp0(t->path,app.selected_theme)) app.current_theme=t; }
    app.audio_thread=g_thread_new("klak-audio",audio_main,NULL); app.input_thread=g_thread_new("klak-input",input_main,NULL);
    GtkApplication *gtk_app=gtk_application_new(APP_ID,G_APPLICATION_DEFAULT_FLAGS); g_signal_connect(gtk_app,"activate",G_CALLBACK(activate),NULL); g_signal_connect(gtk_app,"shutdown",G_CALLBACK(shutdown),NULL);
    int status=g_application_run(G_APPLICATION(gtk_app),argc,argv);
    if (app.sni_registration && app.bus) g_dbus_connection_unregister_object(app.bus,app.sni_registration);
    if (app.menu_registration && app.bus) g_dbus_connection_unregister_object(app.bus,app.menu_registration);
    if (app.sni_bus_name && app.bus) { GVariant *reply=g_dbus_connection_call_sync(app.bus,"org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","ReleaseName",g_variant_new("(s)",app.sni_bus_name),G_VARIANT_TYPE("(u)"),G_DBUS_CALL_FLAGS_NONE,500,NULL,NULL); if (reply) g_variant_unref(reply); }
    if (app.sni_node) g_dbus_node_info_unref(app.sni_node);
    if (app.menu_node) g_dbus_node_info_unref(app.menu_node);
    if (app.bus) g_object_unref(app.bus);
    g_free(app.sni_bus_name); g_object_unref(gtk_app); g_ptr_array_unref(app.themes); g_async_queue_unref(app.audio_queue); g_mutex_clear(&app.theme_mutex); g_free(app.selected_theme);
    return status;
}
