// Storage 2: keep files within limits, and lose nothing while the disk is away.
//
// An app that only ever adds to a file fills the disk one day. This one:
//
//   - keeps new rows in memory, and writes them together once in a while;
//   - starts a new file when the current one is big enough;
//   - deletes its own oldest files when all of them together get too big;
//   - doesn't write while the disk is missing, read-only, full or almost full.
//     The rows wait in memory, up to a limit, and are written later.
//
// The disk is set up and released as in lesson 1.
//
// Settings:
//   Disk                SD_DISK or NetworkShare; read when the app starts
//   SampleEverySeconds  how often to make a row
//   WriteEverySeconds   how often to write the waiting rows
//   MaxFileKB           start a new file at this size, at most half of MaxTotalKB
//   MaxTotalKB          all files together; the oldest are deleted
//   MinFreeMB           don't write when the disk has less free space than this
//   KeepFiles           no = delete the files when the app stops

#include <axsdk/axparameter.h>
#include <axsdk/axstorage.h>
#include <errno.h>
#include <glib-unix.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <syslog.h>
#include <unistd.h>

#define APP_NAME "sto_tidy"
#define FILE_PREFIX "load-"
#define FILE_SUFFIX ".csv"
#define MAX_WAITING_ROWS 1000  // about 30 kB of memory
#define RELEASE_TIMEOUT_SECONDS 5
#define RETRY_SECONDS 30

typedef struct {
    AXParameter* params;
    GHashTable* settings;  // the settings: name -> newest value
    GMainLoop* loop;
    gchar* disk;
    guint subscription;
    gboolean known;
    gboolean available;
    gboolean writable;
    gboolean full;
    gboolean exiting;
    gboolean setting_up;
    gboolean releasing;
    guint retry_timer;
    AXStorage* storage;
    gchar* folder;
    gboolean stopping;

    GQueue* rows;           // rows that wait to be written, oldest first
    guint lost;             // rows dropped because too many waited
    gchar* file;            // the name of the file we add to; NULL = start a new one
    const char* waiting;    // why we can't write now; NULL = we can
    int sample_every;
    int write_every;
    gint64 max_file;        // bytes
    gint64 max_total;       // bytes
    gint64 min_free;        // bytes
    guint sample_timer;
    guint write_timer;
    gint apply_pending;
} App;

// Asks the camera for a setting. Only at the start and the stop: in between, the
// camera may just be sending a change, and then both wait for each other.
static gchar* get_param(App* app, const char* name) {
    gchar* value = NULL;
    if (!ax_parameter_get(app->params, name, &value, NULL)) {
        return g_strdup("");
    }
    return value;
}

// The newest value of a setting, as the camera sent it.
static const gchar* get_setting(App* app, const char* name) {
    const gchar* value = g_hash_table_lookup(app->settings, name);
    return value ? value : "";
}

static int get_int(App* app, const char* name) {
    return atoi(get_setting(app, name));
}

// --- Our files on the disk ---------------------------------------------------------

typedef struct {
    gchar* name;
    gint64 size;
} OurFile;

static void free_our_file(gpointer data) {
    OurFile* file = data;
    g_free(file->name);
    g_free(file);
}

// The names hold the time they were made, so sorting by name sorts by age.
static gint by_name(gconstpointer a, gconstpointer b) {
    const OurFile* const* first  = a;
    const OurFile* const* second = b;
    return g_strcmp0((*first)->name, (*second)->name);
}

// Is this a name we give our files? A # stands for one digit. Someone may have
// put other files here, such as load-notes.csv, and those are not ours.
static gboolean is_our_name(const char* name) {
    const char* pattern = FILE_PREFIX "########-######" FILE_SUFFIX;
    if (strlen(name) != strlen(pattern)) {
        return FALSE;
    }
    for (size_t i = 0; pattern[i]; i++) {
        if (pattern[i] == '#' ? !g_ascii_isdigit(name[i]) : name[i] != pattern[i]) {
            return FALSE;
        }
    }
    return TRUE;
}

// Lists the files this app made, oldest first. Anything else is left alone.
static GPtrArray* list_our_files(App* app) {
    GPtrArray* files = g_ptr_array_new_with_free_func(free_our_file);
    GError* error    = NULL;
    GDir* dir        = g_dir_open(app->folder, 0, &error);
    if (!dir) {
        syslog(LOG_WARNING, "Could not list our files: %s", error->message);
        g_error_free(error);
        return files;
    }
    const gchar* name;
    while ((name = g_dir_read_name(dir))) {
        g_autofree gchar* path = g_build_filename(app->folder, name, NULL);
        GStatBuf info;
        if (is_our_name(name) && g_lstat(path, &info) == 0 && S_ISREG(info.st_mode)) {
            OurFile* file = g_new0(OurFile, 1);
            file->name    = g_strdup(name);
            file->size    = info.st_size;
            g_ptr_array_add(files, file);
        }
    }
    g_dir_close(dir);
    g_ptr_array_sort(files, by_name);
    return files;
}

static gboolean delete_file(App* app, const char* name) {
    g_autofree gchar* path = g_build_filename(app->folder, name, NULL);
    if (g_remove(path) != 0) {
        syslog(LOG_WARNING, "Could not delete %s: %s", name, g_strerror(errno));
        return FALSE;
    }
    syslog(LOG_INFO, "Deleted %s", name);
    return TRUE;
}

// Deletes the oldest files until all of them together fit in MaxTotalKB. The
// one we add to always stays, also when its name isn't the newest: that happens
// when the camera's clock was set back.
static void delete_oldest(App* app) {
    g_autoptr(GPtrArray) files = list_our_files(app);
    gint64 total               = 0;
    for (guint i = 0; i < files->len; i++) {
        total += ((OurFile*)files->pdata[i])->size;
    }
    for (guint i = 0; i < files->len && total > app->max_total; i++) {
        OurFile* oldest = files->pdata[i];
        if (g_strcmp0(oldest->name, app->file) != 0 && delete_file(app, oldest->name)) {
            total -= oldest->size;
        }
    }
}

// --- Writing -------------------------------------------------------------------------

// Why can't we write right now? NULL when we can.
static const char* why_wait(App* app) {
    if (!app->available || app->exiting) {
        return "the disk is not there";
    }
    if (!app->writable) {
        return "the disk is read-only";
    }
    if (app->full) {
        return "the disk is full";
    }
    if (!app->storage) {
        return "the disk is not set up yet";
    }
    struct statvfs info;
    if (statvfs(app->folder, &info) != 0) {
        return "the free space is unknown";
    }
    if ((gint64)info.f_bavail * (gint64)info.f_frsize < app->min_free) {
        return "less than MinFreeMB is free";
    }
    return NULL;
}

// Adds the text to the file, all of it or nothing: when a write fails halfway,
// the file is cut back to its old size. Returns the new size, or -1.
static gint64 append(const char* path, const GString* text) {
    FILE* file = g_fopen(path, "a");
    if (!file) {
        syslog(LOG_ERR, "Could not open %s: %s", path, g_strerror(errno));
        return -1;
    }
    GStatBuf before;
    if (fstat(fileno(file), &before) != 0) {
        syslog(LOG_ERR, "Could not get the size of %s: %s", path, g_strerror(errno));
        fclose(file);
        return -1;
    }
    gboolean ok = fwrite(text->str, 1, text->len, file) == text->len && fflush(file) == 0 &&
                  fsync(fileno(file)) == 0;
    int why     = errno;
    // Close it before we cut: fclose() may still write what is in the buffer.
    if (fclose(file) != 0 && ok) {
        ok  = FALSE;
        why = errno;
    }
    if (!ok) {
        syslog(LOG_ERR, "Could not write to %s: %s", path, g_strerror(why));
        if (truncate(path, before.st_size) != 0) {
            syslog(LOG_WARNING, "Could not cut %s back: %s", path, g_strerror(errno));
        }
        return -1;
    }
    return (gint64)before.st_size + (gint64)text->len;
}

// Writes the rows that wait in memory, if the disk allows it.
static void write_rows(App* app) {
    const char* waiting = why_wait(app);
    if (g_strcmp0(waiting, app->waiting) != 0) {
        if (waiting) {
            syslog(LOG_WARNING, "Keeping rows in memory: %s", waiting);
        }
        app->waiting = waiting;
    }
    if (waiting || g_queue_is_empty(app->rows)) {
        return;
    }
    if (!app->file) {
        g_autoptr(GDateTime) now = g_date_time_new_now_utc();
        app->file = g_date_time_format(now, FILE_PREFIX "%Y%m%d-%H%M%S" FILE_SUFFIX);
        syslog(LOG_INFO, "New file %s", app->file);
    }
    g_autofree gchar* path = g_build_filename(app->folder, app->file, NULL);
    GString* text          = g_string_new(NULL);
    for (GList* row = app->rows->head; row; row = row->next) {
        g_string_append(text, row->data);
    }
    gint64 size = append(path, text);
    g_string_free(text, TRUE);
    if (size < 0) {
        return;  // the rows stay in memory for the next try
    }
    syslog(LOG_INFO, "Wrote %u rows to %s, now %" G_GINT64_FORMAT " bytes", app->rows->length,
           app->file, size);
    g_queue_clear_full(app->rows, g_free);
    if (app->lost) {
        syslog(LOG_WARNING, "%u older rows were lost: too many waited", app->lost);
        app->lost = 0;
    }
    delete_oldest(app);
    if (size >= app->max_file) {
        g_clear_pointer(&app->file, g_free);  // the next write starts a new one
    }
}

static gboolean on_write_timer(gpointer user_data) {
    write_rows(user_data);
    return G_SOURCE_CONTINUE;
}

// Makes a row, the time and the processor load, and lets it wait in memory.
static gboolean on_sample_timer(gpointer user_data) {
    App* app    = user_data;
    double load = 0;
    if (getloadavg(&load, 1) != 1) {
        syslog(LOG_WARNING, "Could not read the processor load");
        return G_SOURCE_CONTINUE;
    }
    g_autoptr(GDateTime) now = g_date_time_new_now_utc();
    g_autofree gchar* time   = g_date_time_format(now, "%Y-%m-%dT%H:%M:%SZ");
    g_queue_push_tail(app->rows, g_strdup_printf("%s,%.2f\n", time, load));
    if (app->rows->length > MAX_WAITING_ROWS) {
        g_free(g_queue_pop_head(app->rows));
        app->lost++;
    }
    return G_SOURCE_CONTINUE;
}

// --- The disk: set it up, release it ---------------------------------------------

// When the app stops, main() waits until the camera has answered everything.
static void quit_when_done(App* app) {
    if (app->stopping && !app->setting_up && !app->releasing) {
        g_main_loop_quit(app->loop);
    }
}

static void on_released(gpointer user_data, GError* error) {
    App* app       = user_data;
    app->releasing = FALSE;
    if (error) {
        syslog(LOG_WARNING, "Could not release %s: %s", app->disk, error->message);
        g_error_free(error);
    } else {
        syslog(LOG_INFO, "Released %s", app->disk);
    }
    quit_when_done(app);
}

// Tells the camera that we are done with the disk. The answer comes in
// on_released().
static void release_disk(App* app) {
    if (!app->storage) {
        return;
    }
    GError* error = NULL;
    gboolean ok   = ax_storage_release_async(app->storage, on_released, app, &error);
    if (!ok) {
        syslog(LOG_WARNING, "Could not release %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
    }
    app->releasing = ok;
    app->storage   = NULL;
    g_clear_pointer(&app->folder, g_free);
}

static gboolean check_disk(gpointer user_data);

// Something went wrong with the disk: look again in a while. The camera only
// calls us when the disk's status changes, and that may not happen.
static void retry_later(App* app) {
    if (!app->retry_timer) {
        app->retry_timer = g_timeout_add_seconds(RETRY_SECONDS, check_disk, app);
    }
}

static void on_set_up(AXStorage* storage, gpointer user_data, GError* error) {
    App* app        = user_data;
    app->setting_up = FALSE;
    if (!storage || error) {
        syslog(LOG_ERR, "Could not set up %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        retry_later(app);
        quit_when_done(app);
        return;
    }
    app->storage = storage;
    app->folder  = ax_storage_get_path(storage, &error);
    if (!app->folder) {
        syslog(LOG_ERR, "Could not get the folder on %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        release_disk(app);
        retry_later(app);
        return;
    }
    // The app may stop, or the disk go away, while the camera sets it up.
    if (app->stopping || app->exiting || !app->available) {
        release_disk(app);
        return;
    }
    // Continue with the newest file, if there is one.
    g_autoptr(GPtrArray) files = list_our_files(app);
    g_free(app->file);
    app->file = files->len ? g_strdup(((OurFile*)files->pdata[files->len - 1])->name) : NULL;
    syslog(LOG_INFO, "Our folder is %s; it has %u of our files", app->folder, files->len);
    delete_oldest(app);
}

static void set_up_disk(App* app) {
    GError* error = NULL;
    if (!ax_storage_setup_async(app->disk, on_set_up, app, &error)) {
        syslog(LOG_ERR, "Could not start the setup of %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        retry_later(app);
        return;
    }
    app->setting_up = TRUE;
}

// --- The disk's status -------------------------------------------------------------

// Asks for one status. When that fails we know nothing: *known becomes FALSE.
static gboolean get_status(App* app, AXStorageStatusEventId event, gboolean* known) {
    GError* error   = NULL;
    gboolean status = ax_storage_get_status(app->disk, event, &error);
    if (error) {
        syslog(LOG_WARNING, "Could not get a status of %s: %s", app->disk, error->message);
        g_error_free(error);
        *known = FALSE;
        return FALSE;
    }
    return status;
}

// Looks at the disk, and sets it up or releases it.
static gboolean check_disk(gpointer user_data) {
    App* app = user_data;
    if (app->retry_timer) {
        g_source_remove(app->retry_timer);  // we look now
        app->retry_timer = 0;
    }
    if (app->stopping) {
        return G_SOURCE_REMOVE;
    }
    gboolean known     = TRUE;
    gboolean available = get_status(app, AX_STORAGE_AVAILABLE_EVENT, &known);
    gboolean writable  = get_status(app, AX_STORAGE_WRITABLE_EVENT, &known);
    gboolean full      = get_status(app, AX_STORAGE_FULL_EVENT, &known);
    gboolean exiting   = get_status(app, AX_STORAGE_EXITING_EVENT, &known);
    if (!known) {
        available = FALSE;  // don't use a disk we know too little about
        retry_later(app);
    }
    if (!app->known || available != app->available || writable != app->writable ||
        full != app->full || exiting != app->exiting) {
        syslog(LOG_INFO, "%s: available=%s writable=%s full=%s exiting=%s", app->disk,
               available ? "yes" : "no", writable ? "yes" : "no", full ? "yes" : "no",
               exiting ? "yes" : "no");
    }
    app->known     = TRUE;
    app->available = available;
    app->writable  = writable;
    app->full      = full;
    app->exiting   = exiting;

    if (exiting || !available) {
        release_disk(app);
    } else if (writable && !full && !app->storage && !app->setting_up) {
        set_up_disk(app);
    }
    return G_SOURCE_REMOVE;
}

// Called once after we subscribe, and each time something changes. It doesn't
// say what changed, so check_disk() asks for all four.
static void on_disk_status(gchar* disk, gpointer user_data, GError* error) {
    if (error) {
        syslog(LOG_WARNING, "Status of %s: %s", disk, error->message);
        g_error_free(error);
    }
    check_disk(user_data);
}

// Logs every disk the camera knows, and subscribes to ours.
static gboolean watch_disk(App* app) {
    GError* error = NULL;
    GList* disks  = ax_storage_list(&error);
    if (error) {
        syslog(LOG_ERR, "Could not list the disks: %s", error->message);
        g_error_free(error);
        return FALSE;
    }
    gboolean found = FALSE;
    for (GList* item = disks; item; item = item->next) {
        syslog(LOG_INFO, "The camera has a disk called %s", (gchar*)item->data);
        found = found || g_strcmp0(item->data, app->disk) == 0;
    }
    g_list_free_full(disks, g_free);
    if (!found) {
        syslog(LOG_ERR, "No disk called %s: change the setting Disk and restart the app",
               app->disk);
        return TRUE;  // stay running: restarting at once would not help
    }
    app->subscription = ax_storage_subscribe(app->disk, on_disk_status, app, &error);
    if (!app->subscription) {
        syslog(LOG_ERR, "Could not subscribe to %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }
    return TRUE;
}

// --- Settings (Foundations 2) --------------------------------------------------------

static void restart_timer(guint* timer, int seconds, GSourceFunc callback, App* app) {
    if (*timer) {
        g_source_remove(*timer);
    }
    *timer = g_timeout_add_seconds(seconds, callback, app);
}

static gboolean apply_settings(gpointer user_data) {
    App* app = user_data;
    g_atomic_int_set(&app->apply_pending, 0);
    app->max_total = (gint64)CLAMP(get_int(app, "MaxTotalKB"), 2, 1048576) * 1024;
    app->max_file  = (gint64)CLAMP(get_int(app, "MaxFileKB"), 1, 10240) * 1024;
    // At least two files must fit, or there is never an old one to delete.
    app->max_file  = MIN(app->max_file, app->max_total / 2);
    app->min_free  = (gint64)CLAMP(get_int(app, "MinFreeMB"), 0, 100000000) * 1024 * 1024;
    int sample     = CLAMP(get_int(app, "SampleEverySeconds"), 1, 3600);
    int write      = CLAMP(get_int(app, "WriteEverySeconds"), 1, 3600);
    if (sample != app->sample_every) {
        app->sample_every = sample;
        restart_timer(&app->sample_timer, sample, on_sample_timer, app);
    }
    if (write != app->write_every) {
        app->write_every = write;
        restart_timer(&app->write_timer, write, on_write_timer, app);
    }
    syslog(LOG_INFO,
           "Settings: Disk=%s SampleEverySeconds=%d WriteEverySeconds=%d MaxFileKB=%d "
           "MaxTotalKB=%d MinFreeMB=%d",
           app->disk, sample, write, (int)(app->max_file / 1024), (int)(app->max_total / 1024),
           (int)(app->min_free / 1024 / 1024));
    return G_SOURCE_REMOVE;
}

// Runs inside axparameter: only keep the value and schedule the work (Foundations 2).
static void on_param_changed(const gchar* name, const gchar* value, gpointer user_data) {
    App* app = user_data;
    // Keep the new value. The name comes as root.<app>.<setting>.
    const char* dot = strrchr(name, '.');
    g_hash_table_replace(app->settings, g_strdup(dot ? dot + 1 : name),
                         g_strdup(value ? value : ""));
    if (g_atomic_int_compare_and_exchange(&app->apply_pending, 0, 1)) {
        g_timeout_add(300, apply_settings, app);
    }
}

static gboolean on_signal(gpointer loop) {
    g_main_loop_quit(loop);
    return G_SOURCE_CONTINUE;
}

static gboolean on_release_timeout(gpointer user_data) {
    App* app = user_data;
    syslog(LOG_WARNING, "No answer to the release of %s", app->disk);
    g_main_loop_quit(app->loop);
    return G_SOURCE_REMOVE;
}

int main(void) {
    openlog(APP_NAME, LOG_PID, LOG_USER);
    App app       = {0};
    GError* error = NULL;

    app.params = ax_parameter_new(APP_NAME, &error);
    if (!app.params) {
        syslog(LOG_ERR, "Could not open parameters: %s", error->message);
        return EXIT_FAILURE;
    }
    app.settings = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    const char* settings[] = {"SampleEverySeconds", "WriteEverySeconds", "MaxFileKB", "MaxTotalKB",
                              "MinFreeMB"};
    for (size_t i = 0; i < G_N_ELEMENTS(settings); i++) {
        if (!ax_parameter_register_callback(app.params, settings[i], on_param_changed, &app,
                                            &error)) {
            syslog(LOG_ERR, "Could not watch %s: %s", settings[i], error->message);
            return EXIT_FAILURE;
        }
        g_hash_table_replace(app.settings, g_strdup(settings[i]), get_param(&app, settings[i]));
    }
    app.rows = g_queue_new();
    app.loop = g_main_loop_new(NULL, FALSE);
    app.disk = get_param(&app, "Disk");
    apply_settings(&app);
    if (!watch_disk(&app)) {
        return EXIT_FAILURE;  // the camera starts the app again (runMode respawn)
    }

    g_unix_signal_add(SIGTERM, on_signal, app.loop);
    g_unix_signal_add(SIGINT, on_signal, app.loop);
    g_main_loop_run(app.loop);

    // Write what still waits, tidy up, and give the disk back (lesson 1).
    app.stopping = TRUE;
    g_source_remove(app.sample_timer);
    g_source_remove(app.write_timer);
    write_rows(&app);
    g_autofree gchar* keep = get_param(&app, "KeepFiles");
    if (app.folder && g_strcmp0(keep, "no") == 0) {
        g_autoptr(GPtrArray) files = list_our_files(&app);
        for (guint i = 0; i < files->len; i++) {
            delete_file(&app, ((OurFile*)files->pdata[i])->name);
        }
    }
    release_disk(&app);
    if (app.setting_up || app.releasing) {
        g_timeout_add_seconds(RELEASE_TIMEOUT_SECONDS, on_release_timeout, &app);
        g_main_loop_run(app.loop);
    }
    if (app.subscription && !ax_storage_unsubscribe(app.subscription, &error)) {
        syslog(LOG_WARNING, "Could not unsubscribe: %s", error ? error->message : "unknown error");
        g_clear_error(&error);
    }
    g_queue_free_full(app.rows, g_free);
    g_free(app.file);
    g_free(app.disk);
    ax_parameter_free(app.params);
    g_hash_table_unref(app.settings);
    g_main_loop_unref(app.loop);
    syslog(LOG_INFO, "Stopped");
    return EXIT_SUCCESS;
}
