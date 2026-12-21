// Storage 3: find the camera's own recordings, and save a clip of the newest one.
//
// Recordings belong to the camera, not to the app: we don't read their files.
// We ask the camera for them with VAPIX, its HTTP API:
//
//   1. The camera gives the app its own VAPIX account over D-Bus.
//   2. record/list.cgi lists the recordings, as XML.
//   3. record/export/exportrecording.cgi makes one playable file of a part of a
//      recording. We save it in our own folder on the disk (lesson 1).
//
// An export can take a while, so it runs in a thread of its own.
//
// Settings:
//   Disk               SD_DISK or NetworkShare; read when the app starts
//   CheckEverySeconds  how often to look at the list
//   Export             yes = export the end of the newest finished recording
//   ClipSeconds        how much of it
//   KeepFiles          no = delete clip.mkv when the app stops

#include <axsdk/axparameter.h>
#include <axsdk/axstorage.h>
#include <curl/curl.h>
#include <errno.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#define APP_NAME "sto_recordings"
// The name of the app's VAPIX account: letters, digits and dashes only.
#define VAPIX_ACCOUNT "sto-recordings"
#define RECORD_API "http://127.0.0.12/axis-cgi/record/"
#define FILE_NAME "clip.mkv"
#define MAX_CLIP_BYTES (200 * 1024 * 1024)
#define RELEASE_TIMEOUT_SECONDS 5

typedef struct {
    AXParameter* params;
    GMainLoop* loop;
    gchar* credentials;     // "user:password", kept in memory only
    gchar* disk;
    guint subscription;
    gboolean known;
    gboolean available;
    gboolean writable;
    gboolean full;
    gboolean exiting;
    gboolean setting_up;
    AXStorage* storage;
    gchar* folder;
    gboolean stopping;

    gchar* newest;          // what we logged about the newest recording
    int check_every;
    guint check_timer;
    gboolean export;        // the setting, to see it change to yes
    GThread* exporter;      // NULL = no export runs
    gint cancel;            // 1 = the export must stop now
    gint apply_pending;
} App;

static gchar* get_param(App* app, const char* name) {
    gchar* value = NULL;
    if (!ax_parameter_get(app->params, name, &value, NULL)) {
        return g_strdup("");
    }
    return value;
}

static int get_int(App* app, const char* name) {
    g_autofree gchar* value = get_param(app, name);
    return atoi(value);
}

static gchar* file_path(App* app) {
    return g_build_filename(app->folder, FILE_NAME, NULL);
}

// --- VAPIX from inside the app (IO lesson 2) --------------------------------------

// Asks the camera for a VAPIX account for this app. The manifest allows this
// one D-Bus method (resources.dbus.requiredMethods). The answer is
// "user:password", which is what libcurl wants.
static gchar* get_vapix_credentials(void) {
    GError* error        = NULL;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!bus) {
        syslog(LOG_ERR, "Could not connect to D-Bus: %s", error->message);
        g_error_free(error);
        return NULL;
    }
    GVariant* result = g_dbus_connection_call_sync(
        bus, "com.axis.HTTPConf1", "/com/axis/HTTPConf1/VAPIXServiceAccounts1",
        "com.axis.HTTPConf1.VAPIXServiceAccounts1", "GetCredentials",
        g_variant_new("(s)", VAPIX_ACCOUNT), G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, -1,
        NULL, &error);
    g_object_unref(bus);
    if (!result) {
        // Fatal: the app exits, and the camera restarts it (runMode respawn).
        syslog(LOG_ERR, "Could not get a VAPIX account '%s': %s", VAPIX_ACCOUNT, error->message);
        g_error_free(error);
        return NULL;
    }
    gchar* credentials = NULL;
    g_variant_get(result, "(s)", &credentials);
    g_variant_unref(result);
    return credentials;
}

// libcurl hands over the answer in pieces; collect them in a GString.
static size_t on_data(char* data, size_t size, size_t count, void* answer) {
    g_string_append_len(answer, data, size * count);
    return size * count;
}

// A libcurl handle with the options that are the same for every request.
static CURL* new_request(const char* credentials, const char* url, long timeout_seconds) {
    CURL* curl = curl_easy_init();
    if (!curl || curl_easy_setopt(curl, CURLOPT_URL, url) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_USERPWD, credentials) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds) != CURLE_OK) {
        syslog(LOG_ERR, "Could not set up libcurl");
        curl_easy_cleanup(curl);
        return NULL;
    }
    return curl;
}

// Sends the request, and logs why when it fails.
static gboolean send_request(CURL* curl, const char* what) {
    long status  = 0;
    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        syslog(LOG_ERR, "%s failed: %s", what, curl_easy_strerror(res));
        return FALSE;
    }
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (status != 200) {
        syslog(LOG_ERR, "%s: the camera answered HTTP %ld", what, status);
        return FALSE;
    }
    return TRUE;
}

// Gets a small answer, such as XML, as text. Free it with g_free().
static gchar* get_text(const char* credentials, const char* url, const char* what) {
    CURL* curl = new_request(credentials, url, 10);
    if (!curl) {
        return NULL;
    }
    GString* answer = g_string_new(NULL);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, answer);
    gboolean ok = send_request(curl, what);
    curl_easy_cleanup(curl);
    return g_string_free(answer, !ok);
}

// --- XML: the attributes of one kind of element ----------------------------------

// Both answers we read keep everything in attributes:
//   <recording recordingid="..." starttime="..." ... />
// So collect, for each element with the name we want, a table of them.
typedef struct {
    const char* element;
    GPtrArray* found;  // of GHashTable, name -> value
} Search;

static void on_element(GMarkupParseContext* context, const gchar* element, const gchar** names,
                       const gchar** values, gpointer user_data, GError** error) {
    (void)context;
    (void)error;
    Search* search = user_data;
    if (g_strcmp0(element, search->element) != 0) {
        return;
    }
    GHashTable* attributes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    for (int i = 0; names[i]; i++) {
        g_hash_table_insert(attributes, g_strdup(names[i]), g_strdup(values[i]));
    }
    g_ptr_array_add(search->found, attributes);
}

// Returns NULL when the text is not XML.
static GPtrArray* find_elements(const char* xml, const char* element) {
    Search search = {element,
                     g_ptr_array_new_with_free_func((GDestroyNotify)g_hash_table_unref)};
    GMarkupParser parser         = {.start_element = on_element};
    GMarkupParseContext* context = g_markup_parse_context_new(&parser, 0, &search, NULL);
    GError* error                = NULL;
    if (!g_markup_parse_context_parse(context, xml, -1, &error) ||
        !g_markup_parse_context_end_parse(context, &error)) {
        syslog(LOG_ERR, "The answer is not XML: %s", error->message);
        g_error_free(error);
        g_clear_pointer(&search.found, g_ptr_array_unref);
    }
    g_markup_parse_context_free(context);
    return search.found;
}

static const char* attribute(GHashTable* element, const char* name) {
    const char* value = g_hash_table_lookup(element, name);
    return value ? value : "";
}

// --- The list of recordings ---------------------------------------------------------

// The newest recordings on our disk, newest first.
static GPtrArray* list_recordings(App* app, int max) {
    g_autofree gchar* disk = g_uri_escape_string(app->disk, NULL, FALSE);
    g_autofree gchar* url  = g_strdup_printf(
        RECORD_API "list.cgi?recordingid=all&diskid=%s&sortorder=descending&maxnumberofresults=%d",
        disk, max);
    g_autofree gchar* xml = get_text(app->credentials, url, "Listing the recordings");
    return xml ? find_elements(xml, "recording") : NULL;
}

static gboolean check_recordings(gpointer user_data) {
    App* app                        = user_data;
    g_autoptr(GPtrArray) recordings = list_recordings(app, 1);
    if (!recordings) {
        return G_SOURCE_CONTINUE;
    }
    gchar* newest;
    if (recordings->len == 0) {
        newest = g_strdup_printf("No recordings on %s", app->disk);
    } else {
        GHashTable* recording = recordings->pdata[0];
        const char* stop      = attribute(recording, "stoptime");
        newest = g_strdup_printf("Newest recording: %s, %s, from %s to %s (%s)",
                                 attribute(recording, "recordingid"),
                                 attribute(recording, "recordingtype"),
                                 attribute(recording, "starttime"), *stop ? stop : "now",
                                 attribute(recording, "recordingstatus"));
    }
    // Only log it when it changed.
    if (g_strcmp0(newest, app->newest) != 0) {
        syslog(LOG_INFO, "%s", newest);
    }
    g_free(app->newest);
    app->newest = newest;
    return G_SOURCE_CONTINUE;
}

// --- Exporting a clip, in a thread ----------------------------------------------------

// Everything the thread needs, so that it doesn't touch the App while the main
// loop changes it. The one exception is the cancel flag.
typedef struct {
    App* app;
    gchar* credentials;
    gchar* disk;
    gchar* id;
    gchar* start;
    gchar* stop;
    gchar* path;
    FILE* file;
    gint64 bytes;
} Export;

static void free_export(Export* export) {
    g_free(export->credentials);
    g_free(export->disk);
    g_free(export->id);
    g_free(export->start);
    g_free(export->stop);
    g_free(export->path);
    g_free(export);
}

// libcurl hands over the video in pieces: write each to the file, so that a
// clip never has to fit in memory. Returning less than we got stops the export.
static size_t on_video(char* data, size_t size, size_t count, void* user_data) {
    Export* export = user_data;
    export->bytes += size * count;
    if (g_atomic_int_get(&export->app->cancel) || export->bytes > MAX_CLIP_BYTES) {
        return 0;
    }
    return fwrite(data, size, count, export->file) * size;
}

// Matroska files, such as .mkv, start with these four bytes.
static gboolean is_matroska(const char* path) {
    const unsigned char want[] = {0x1A, 0x45, 0xDF, 0xA3};
    unsigned char start[4]     = {0};
    FILE* file                 = g_fopen(path, "rb");
    if (!file) {
        return FALSE;
    }
    size_t got = fread(start, 1, sizeof(start), file);
    fclose(file);
    return got == sizeof(start) && memcmp(start, want, sizeof(want)) == 0;
}

static gboolean run_export(Export* export) {
    g_autofree gchar* disk  = g_uri_escape_string(export->disk, NULL, FALSE);
    g_autofree gchar* id    = g_uri_escape_string(export->id, NULL, FALSE);
    g_autofree gchar* start = g_uri_escape_string(export->start, NULL, FALSE);
    g_autofree gchar* stop  = g_uri_escape_string(export->stop, NULL, FALSE);
    g_autofree gchar* query = g_strdup_printf(
        "schemaversion=1&exportformat=matroska&diskid=%s&recordingid=%s&starttime=%s&stoptime=%s",
        disk, id, start, stop);

    // Ask first: a clip can only start at a key frame, so the camera moves the
    // start back a little.
    g_autofree gchar* ask = g_strdup_printf(RECORD_API "export/properties.cgi?%s", query);
    g_autofree gchar* xml = get_text(export->credentials, ask, "Asking about the clip");
    g_autoptr(GPtrArray) found = xml ? find_elements(xml, "ExportProperties") : NULL;
    if (!found || found->len == 0) {
        syslog(LOG_ERR, "The camera can't export this recording: %s", xml ? xml : "no answer");
        return FALSE;
    }
    GHashTable* clip = found->pdata[0];
    const char* size = attribute(clip, "EstimatedFileSize");  // not every AXIS OS says
    syslog(LOG_INFO, "Exporting %s from %s to %s, about %s kB", export->id,
           attribute(clip, "Starttime"), attribute(clip, "Stoptime"), *size ? size : "?");

    // Write under another name first. A file called clip.mkv is always complete.
    g_autofree gchar* part = g_strconcat(export->path, ".part", NULL);
    g_autofree gchar* url  = g_strdup_printf(RECORD_API "export/exportrecording.cgi?%s", query);
    CURL* curl             = new_request(export->credentials, url, 300);
    export->file           = curl ? g_fopen(part, "wb") : NULL;
    if (!export->file) {
        syslog(LOG_ERR, "Could not start the export: %s", g_strerror(errno));
        curl_easy_cleanup(curl);
        return FALSE;
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_video);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, export);
    gboolean ok = send_request(curl, "The export");
    curl_easy_cleanup(curl);
    if (fflush(export->file) != 0 || fsync(fileno(export->file)) != 0) {
        syslog(LOG_ERR, "Could not write the clip: %s", g_strerror(errno));
        ok = FALSE;
    }
    fclose(export->file);
    if (ok && !is_matroska(part)) {
        // The camera answers with XML instead of video when it refuses.
        syslog(LOG_ERR, "The answer is not a Matroska file");
        ok = FALSE;
    }
    if (ok && g_rename(part, export->path) != 0) {
        syslog(LOG_ERR, "Could not rename the clip: %s", g_strerror(errno));
        ok = FALSE;
    }
    if (!ok) {
        g_remove(part);
        return FALSE;
    }
    syslog(LOG_INFO, "Saved %s, %" G_GINT64_FORMAT " bytes", export->path, export->bytes);
    return TRUE;
}

// Back on the main loop: the thread is done, clean it up.
static gboolean on_export_done(gpointer user_data) {
    App* app = user_data;
    if (app->exporter) {
        g_thread_join(app->exporter);
        app->exporter = NULL;
    }
    return G_SOURCE_REMOVE;
}

static gpointer export_thread(gpointer user_data) {
    Export* export = user_data;
    App* app       = export->app;
    run_export(export);
    free_export(export);
    g_idle_add(on_export_done, app);
    return NULL;
}

// Stops an export that runs, and waits for it. At most a moment: libcurl
// calls on_video() for every piece.
static void stop_export(App* app) {
    if (app->exporter) {
        g_atomic_int_set(&app->cancel, 1);
        g_thread_join(app->exporter);
        app->exporter = NULL;
        g_atomic_int_set(&app->cancel, 0);
        g_idle_remove_by_data(app);  // on_export_done() has nothing left to do
    }
}

// The time ClipSeconds before the end of the recording, or its start when the
// recording is shorter. Times are UTC, such as 2026-01-31T12:00:00.123456Z.
static gchar* clip_start(const char* start, const char* stop, int seconds) {
    g_autoptr(GDateTime) first = g_date_time_new_from_iso8601(start, NULL);
    g_autoptr(GDateTime) last  = g_date_time_new_from_iso8601(stop, NULL);
    if (!first || !last) {
        return NULL;
    }
    g_autoptr(GDateTime) from = g_date_time_add_seconds(last, -seconds);
    return g_date_time_compare(from, first) <= 0 ? g_strdup(start)
                                                 : g_date_time_format(from, "%Y-%m-%dT%H:%M:%SZ");
}

static void start_export(App* app) {
    if (app->exporter) {
        syslog(LOG_WARNING, "An export is still running");
        return;
    }
    if (!app->storage || !app->writable || app->full) {
        syslog(LOG_WARNING, "No export: %s is not ready", app->disk);
        return;
    }
    // The newest recording may still be running: take the first finished one.
    g_autoptr(GPtrArray) recordings = list_recordings(app, 20);
    GHashTable* recording           = NULL;
    for (guint i = 0; recordings && i < recordings->len && !recording; i++) {
        if (g_strcmp0(attribute(recordings->pdata[i], "recordingstatus"), "completed") == 0) {
            recording = recordings->pdata[i];
        }
    }
    if (!recording) {
        syslog(LOG_WARNING, "No export: no finished recording on %s", app->disk);
        return;
    }
    const char* stop = attribute(recording, "stoptime");
    gchar* start     = clip_start(attribute(recording, "starttime"), stop,
                                  CLAMP(get_int(app, "ClipSeconds"), 2, 60));
    if (!start) {
        syslog(LOG_ERR, "Could not read the recording's times");
        return;
    }
    Export* export      = g_new0(Export, 1);
    export->app         = app;
    export->credentials = g_strdup(app->credentials);
    export->disk        = g_strdup(app->disk);
    export->id          = g_strdup(attribute(recording, "recordingid"));
    export->start       = start;
    export->stop        = g_strdup(stop);
    export->path        = file_path(app);
    app->exporter       = g_thread_new("export", export_thread, export);
}

// --- The disk: set it up, release it ---------------------------------------------

static void on_released(gpointer user_data, GError* error) {
    App* app = user_data;
    if (error) {
        syslog(LOG_WARNING, "Could not release %s: %s", app->disk, error->message);
        g_error_free(error);
    } else {
        syslog(LOG_INFO, "Released %s", app->disk);
    }
    if (app->stopping) {
        g_main_loop_quit(app->loop);  // main() waits for this
    }
}

// Tells the camera that we are done with the disk. Returns TRUE when
// on_released() will be called.
static gboolean release_disk(App* app) {
    if (!app->storage) {
        return FALSE;
    }
    stop_export(app);  // it writes to the disk
    GError* error = NULL;
    gboolean ok   = ax_storage_release_async(app->storage, on_released, app, &error);
    if (!ok) {
        syslog(LOG_WARNING, "Could not release %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
    }
    app->storage = NULL;
    g_clear_pointer(&app->folder, g_free);
    return ok;
}

static void on_set_up(AXStorage* storage, gpointer user_data, GError* error) {
    App* app        = user_data;
    app->setting_up = FALSE;
    if (!storage || error) {
        syslog(LOG_ERR, "Could not set up %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        return;
    }
    app->storage = storage;
    app->folder  = ax_storage_get_path(storage, &error);
    if (!app->folder) {
        syslog(LOG_ERR, "Could not get the folder on %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        release_disk(app);
        return;
    }
    // The disk may have started to go away while the camera set it up.
    if (app->exiting || !app->available) {
        release_disk(app);
        return;
    }
    syslog(LOG_INFO, "Our folder is %s", app->folder);
    if (app->export) {
        start_export(app);  // asked for before the disk was ready
    }
}

static void set_up_disk(App* app) {
    GError* error = NULL;
    if (!ax_storage_setup_async(app->disk, on_set_up, app, &error)) {
        syslog(LOG_ERR, "Could not start the setup of %s: %s", app->disk,
               error ? error->message : "unknown error");
        g_clear_error(&error);
        return;
    }
    app->setting_up = TRUE;
}

// --- The disk's status -------------------------------------------------------------

static gboolean get_status(App* app, AXStorageStatusEventId event) {
    GError* error   = NULL;
    gboolean status = ax_storage_get_status(app->disk, event, &error);
    if (error) {
        syslog(LOG_WARNING, "Could not get a status of %s: %s", app->disk, error->message);
        g_error_free(error);
        return FALSE;
    }
    return status;
}

// Called once after we subscribe, and each time something changes. It doesn't
// say what changed, so ask for all four.
static void on_disk_status(gchar* disk, gpointer user_data, GError* error) {
    App* app = user_data;
    if (error) {
        syslog(LOG_WARNING, "Status of %s: %s", disk, error->message);
        g_error_free(error);
        return;
    }
    gboolean available = get_status(app, AX_STORAGE_AVAILABLE_EVENT);
    gboolean writable  = get_status(app, AX_STORAGE_WRITABLE_EVENT);
    gboolean full      = get_status(app, AX_STORAGE_FULL_EVENT);
    gboolean exiting   = get_status(app, AX_STORAGE_EXITING_EVENT);
    if (!app->known || available != app->available || writable != app->writable ||
        full != app->full || exiting != app->exiting) {
        syslog(LOG_INFO, "%s: available=%s writable=%s full=%s exiting=%s", disk,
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
    int check_every = CLAMP(get_int(app, "CheckEverySeconds"), 5, 3600);
    if (check_every != app->check_every) {
        app->check_every = check_every;
        if (app->check_timer) {
            g_source_remove(app->check_timer);
        }
        app->check_timer = g_timeout_add_seconds(check_every, check_recordings, app);
        syslog(LOG_INFO, "Settings: Disk=%s CheckEverySeconds=%d", app->disk, check_every);
    }
    g_autofree gchar* text = get_param(app, "Export");
    gboolean export        = g_strcmp0(text, "yes") == 0;
    gboolean changed       = export != app->export;
    app->export            = export;
    // At start the disk isn't ready yet; then on_set_up() starts the export.
    if (export && changed && app->storage) {
        start_export(app);
    }
    return G_SOURCE_REMOVE;
}

// Runs inside axparameter: only schedule the work (Foundations 2).
static void on_param_changed(const gchar* name, const gchar* value, gpointer user_data) {
    (void)name;
    (void)value;
    App* app = user_data;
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
    const char* settings[] = {"CheckEverySeconds", "Export"};
    for (size_t i = 0; i < G_N_ELEMENTS(settings); i++) {
        if (!ax_parameter_register_callback(app.params, settings[i], on_param_changed, &app,
                                            &error)) {
            syslog(LOG_ERR, "Could not watch %s: %s", settings[i], error->message);
            return EXIT_FAILURE;
        }
    }
    app.credentials = get_vapix_credentials();
    if (!app.credentials || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        return EXIT_FAILURE;
    }
    app.loop = g_main_loop_new(NULL, FALSE);
    app.disk = get_param(&app, "Disk");
    apply_settings(&app);
    check_recordings(&app);
    if (!watch_disk(&app)) {
        return EXIT_FAILURE;  // the camera starts the app again (runMode respawn)
    }

    g_unix_signal_add(SIGTERM, on_signal, app.loop);
    g_unix_signal_add(SIGINT, on_signal, app.loop);
    g_main_loop_run(app.loop);

    // Stop, tidy up, and give the disk back (lesson 1).
    app.stopping = TRUE;
    g_source_remove(app.check_timer);
    stop_export(&app);
    g_autofree gchar* keep = get_param(&app, "KeepFiles");
    if (app.folder && g_strcmp0(keep, "no") == 0) {
        g_autofree gchar* path = file_path(&app);
        if (g_remove(path) == 0) {
            syslog(LOG_INFO, "Deleted %s", FILE_NAME);
        } else if (errno != ENOENT) {
            syslog(LOG_WARNING, "Could not delete %s: %s", FILE_NAME, g_strerror(errno));
        }
    }
    if (release_disk(&app)) {
        g_timeout_add_seconds(RELEASE_TIMEOUT_SECONDS, on_release_timeout, &app);
        g_main_loop_run(app.loop);
    }
    if (app.subscription && !ax_storage_unsubscribe(app.subscription, &error)) {
        syslog(LOG_WARNING, "Could not unsubscribe: %s", error ? error->message : "unknown error");
        g_clear_error(&error);
    }
    curl_global_cleanup();
    g_free(app.credentials);
    g_free(app.newest);
    g_free(app.disk);
    ax_parameter_free(app.params);
    g_main_loop_unref(app.loop);
    syslog(LOG_INFO, "Stopped");
    return EXIT_SUCCESS;
}
