// Storage 1: write a file to the SD card or a network share.
//
// A disk can be missing, full, read-only, or about to be removed, and that can
// change at any time. The Edge Storage API (axstorage) tells the app:
//
//   1. List the disks and subscribe to the one we want.
//   2. When it is ready, set it up: the camera makes a folder for this app.
//   3. Write in that folder with normal C file functions.
//   4. When the disk is about to go away, or the app stops: release it.
//
// Settings:
//   Disk                SD_DISK or NetworkShare; read when the app starts
//   WriteEverySeconds   how often to add a line to load.csv
//   KeepFiles           no = delete load.csv when the app stops

#include <axsdk/axparameter.h>
#include <axsdk/axstorage.h>
#include <errno.h>
#include <glib-unix.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#define APP_NAME "sto_files"
#define FILE_NAME "load.csv"
#define RELEASE_TIMEOUT_SECONDS 5
#define RETRY_SECONDS 30

typedef struct {
    AXParameter* params;
    GHashTable* settings;  // the settings: name -> newest value
    GMainLoop* loop;
    gchar* disk;            // the disk's ID, such as SD_DISK
    guint subscription;
    // The disk's status, from the Edge Storage API.
    gboolean known;         // FALSE until the first status has arrived
    gboolean available;     // mounted
    gboolean writable;      // not read-only
    gboolean full;
    gboolean exiting;       // about to be unmounted: stop using it now
    // Our use of the disk.
    gboolean setting_up;    // asked for a setup, no answer yet
    gboolean releasing;     // asked for a release, no answer yet
    guint retry_timer;      // 0 = no retry is planned
    AXStorage* storage;     // NULL = not set up
    gchar* folder;          // this app's own folder on the disk
    int lines;              // lines in the file
    gboolean stopping;
    int write_every;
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

// --- The file: normal C, in the folder the camera gave us -----------------------

static gchar* file_path(App* app) {
    return g_build_filename(app->folder, FILE_NAME, NULL);
}

static int count_lines(const char* path) {
    FILE* file = g_fopen(path, "r");
    int lines  = 0;
    int c;
    while (file && (c = fgetc(file)) != EOF) {
        lines += c == '\n';
    }
    if (file) {
        fclose(file);
    }
    return lines;
}

// Adds one line: the time, and how busy the camera's processor is. The file is
// open only for a moment, so the disk is never held up by us.
static gboolean add_line(const char* path) {
    double load = 0;
    if (getloadavg(&load, 1) != 1) {
        syslog(LOG_WARNING, "Could not read the processor load");
        return FALSE;
    }
    g_autoptr(GDateTime) now = g_date_time_new_now_utc();
    g_autofree gchar* time   = g_date_time_format(now, "%Y-%m-%dT%H:%M:%SZ");

    FILE* file = g_fopen(path, "a");
    if (!file) {
        syslog(LOG_ERR, "Could not open %s: %s", path, g_strerror(errno));
        return FALSE;
    }
    // fprintf() only fills a buffer. fflush() hands it to the system, and
    // fsync() waits until it is on the disk: here a full or broken disk shows.
    // TODO 2: Write one line, the time and the load with two decimals, and make sure it is on the
    //    disk: set ok to TRUE only when fprintf(), fflush() and fsync() all went well. Then delete
    //    the line under this TODO.
    gboolean ok = FALSE;
    int why     = errno;
    if (fclose(file) != 0 && ok) {
        ok  = FALSE;
        why = errno;
    }
    if (!ok) {
        syslog(LOG_ERR, "Could not write to %s: %s", path, g_strerror(why));
    }
    return ok;
}

static gboolean on_write_timer(gpointer user_data) {
    App* app = user_data;
    // Only write while everything is fine. Else wait: the status will change.
    if (!app->storage || !app->writable || app->full || app->exiting) {
        return G_SOURCE_CONTINUE;
    }
    g_autofree gchar* path = file_path(app);
    if (add_line(path)) {
        app->lines++;
        syslog(LOG_INFO, "Wrote line %d of %s", app->lines, FILE_NAME);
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
    // TODO 3: Release app->storage with ax_storage_release_async(): the callback is on_released,
    //    and it gets app. Then delete the line under this TODO.
    gboolean ok   = FALSE;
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
    // TODO 4: Get the path of our folder on this disk into app->folder, with
    //    ax_storage_get_path().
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
    g_autofree gchar* path = file_path(app);
    app->lines             = count_lines(path);
    syslog(LOG_INFO, "Our folder is %s; %s has %d lines", app->folder, FILE_NAME, app->lines);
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

    // TODO 5: Decide: release the disk when it is exiting or not available. Otherwise set it up
    //    when it is writable and not full, and we don't have it yet and are not waiting for it.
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

static gboolean apply_settings(gpointer user_data) {
    App* app = user_data;
    g_atomic_int_set(&app->apply_pending, 0);
    int write_every = CLAMP(atoi(get_setting(app, "WriteEverySeconds")), 1, 3600);
    if (write_every != app->write_every) {
        app->write_every = write_every;
        if (app->write_timer) {
            g_source_remove(app->write_timer);
        }
        app->write_timer = g_timeout_add_seconds(write_every, on_write_timer, app);
        syslog(LOG_INFO, "Settings: Disk=%s WriteEverySeconds=%d", app->disk, write_every);
    }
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
    if (!ax_parameter_register_callback(app.params, "WriteEverySeconds", on_param_changed, &app,
                                        &error)) {
        syslog(LOG_ERR, "Could not watch WriteEverySeconds: %s", error->message);
        return EXIT_FAILURE;
    }
    g_hash_table_replace(app.settings, g_strdup("WriteEverySeconds"),
                         get_param(&app, "WriteEverySeconds"));
    app.loop = g_main_loop_new(NULL, FALSE);
    app.disk = get_param(&app, "Disk");
    apply_settings(&app);
    if (!watch_disk(&app)) {
        return EXIT_FAILURE;  // the camera starts the app again (runMode respawn)
    }

    g_unix_signal_add(SIGTERM, on_signal, app.loop);
    g_unix_signal_add(SIGINT, on_signal, app.loop);
    g_main_loop_run(app.loop);

    // Stop writing, tidy up, and give the disk back. The camera answers later, so
    // run the main loop once more until it has.
    app.stopping = TRUE;
    g_source_remove(app.write_timer);
    g_autofree gchar* keep = get_param(&app, "KeepFiles");
    if (app.folder && g_strcmp0(keep, "no") == 0) {
        g_autofree gchar* path = file_path(&app);
        if (g_remove(path) == 0) {
            syslog(LOG_INFO, "Deleted %s", FILE_NAME);
        } else if (errno != ENOENT) {  // ENOENT: there is no file yet
            syslog(LOG_WARNING, "Could not delete %s: %s", FILE_NAME, g_strerror(errno));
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
    g_free(app.disk);
    ax_parameter_free(app.params);
    g_hash_table_unref(app.settings);
    g_main_loop_unref(app.loop);
    syslog(LOG_INFO, "Stopped");
    return EXIT_SUCCESS;
}
