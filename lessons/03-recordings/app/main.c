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
#define RETRY_SECONDS 30

typedef struct {
    AXParameter* params;
    GHashTable* settings;  // the settings: name -> newest value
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
    gboolean releasing;
    guint retry_timer;
    AXStorage* storage;
    gchar* folder;
    gboolean stopping;

    gchar* newest;          // what we logged about the newest recording
    int check_every;
    guint check_timer;
    gboolean export;        // the setting, to see it change to yes
    gboolean wanted;        // asked for a clip that isn't made yet
    GThread* exporter;      // NULL = no export runs
    gint cancel;            // 1 = the export must stop now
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

// libcurl calls this while a request runs, at least about once a second, also
// when no data comes in. Returning 1 stops the request.
static int on_progress(void* cancel, curl_off_t total, curl_off_t now, curl_off_t up_total,
                       curl_off_t up_now) {
    (void)total;
    (void)now;
    (void)up_total;
    (void)up_now;
    return g_atomic_int_get((gint*)cancel);
}

// A libcurl handle with the options that are the same for every request. The
// request stops when *cancel becomes 1; NULL = it can't be stopped.
static CURL* new_request(const char* credentials, const char* url, long timeout_seconds,
                         gint* cancel) {
    CURL* curl = curl_easy_init();
    if (!curl || curl_easy_setopt(curl, CURLOPT_URL, url) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_USERPWD, credentials) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancel) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, cancel ? 0L : 1L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds) != CURLE_OK) {
        syslog(LOG_ERR, "Could not set up libcurl");
        curl_easy_cleanup(curl);
        return NULL;
    }
    return curl;
}

// Sends the request. Returns NULL when it went well, or else what went wrong;
// free that with g_free().
static gchar* send_request(CURL* curl) {
    long status  = 0;
    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        return g_strdup(curl_easy_strerror(res));
    }
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    return status == 200 ? NULL : g_strdup_printf("the camera answered HTTP %ld", status);
}

// Gets a small answer, such as XML, as text. Free it with g_free().
static gchar* get_text(const char* credentials, const char* url, const char* what, gint* cancel) {
    CURL* curl = new_request(credentials, url, 10, cancel);
    if (!curl) {
        return NULL;
    }
    GString* answer = g_string_new(NULL);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, answer);
    g_autofree gchar* problem = send_request(curl);
    curl_easy_cleanup(curl);
    if (problem && !(cancel && g_atomic_int_get(cancel))) {
        syslog(LOG_ERR, "%s failed: %s", what, problem);
    }
    return g_string_free(answer, problem != NULL);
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
    g_autofree gchar* xml = get_text(app->credentials, url, "Listing the recordings", NULL);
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
    gchar* problem;  // why we stopped the export ourselves; NULL = we didn't
} Export;

static void free_export(Export* export) {
    g_free(export->credentials);
    g_free(export->disk);
    g_free(export->id);
    g_free(export->start);
    g_free(export->stop);
    g_free(export->path);
    g_free(export->problem);
    g_free(export);
}

// libcurl hands over the video in pieces: write each to the file, so that a
// clip never has to fit in memory. Returning less than we got stops the export.
static size_t on_video(char* data, size_t size, size_t count, void* user_data) {
    Export* export = user_data;
    export->bytes += size * count;
    if (export->bytes > MAX_CLIP_BYTES) {
        export->problem = g_strdup("the clip is too big");
        return 0;
    }
    if (fwrite(data, size, count, export->file) != count) {
        export->problem = g_strdup(g_strerror(errno));
        return 0;
    }
    return size * count;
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

// Has the main loop asked us to stop?
static gboolean is_cancelled(Export* export) {
    return g_atomic_int_get(&export->app->cancel) != 0;
}

// Writes what is still in the buffer, and closes the file. After a cancel there
// is no need to wait until it's all on the disk: the file is deleted anyway.
static gboolean close_clip(Export* export) {
    gboolean ok = is_cancelled(export) ||
                  (fflush(export->file) == 0 && fsync(fileno(export->file)) == 0);
    int why     = errno;
    if (fclose(export->file) != 0 && ok) {
        ok  = FALSE;
        why = errno;
    }
    if (!ok && !export->problem) {
        export->problem = g_strdup(g_strerror(why));
    }
    return ok;
}

// Returns TRUE when there is a new clip.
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
    g_autofree gchar* xml = get_text(export->credentials, ask, "Asking about the clip",
                                     &export->app->cancel);
    if (is_cancelled(export)) {
        syslog(LOG_INFO, "The export was stopped");
        return FALSE;
    }
    g_autoptr(GPtrArray) found = xml ? find_elements(xml, "ExportProperties") : NULL;
    if (!found || found->len == 0) {
        syslog(LOG_ERR, "The camera can't export this recording: %s", xml ? xml : "no answer");
        return FALSE;
    }
    GHashTable* clip = found->pdata[0];
    // Not every AXIS OS says how big the clip will be; -1 means that it doesn't know.
    const char* size = attribute(clip, "EstimatedFileSize");
    syslog(LOG_INFO, "Exporting %s from %s to %s, about %s kB", export->id,
           attribute(clip, "Starttime"), attribute(clip, "Stoptime"), atoi(size) > 0 ? size : "?");

    // Write under another name first. A file called clip.mkv is always complete.
    g_autofree gchar* part = g_strconcat(export->path, ".part", NULL);
    g_autofree gchar* url  = g_strdup_printf(RECORD_API "export/exportrecording.cgi?%s", query);
    CURL* curl = new_request(export->credentials, url, 300, &export->app->cancel);
    if (!curl) {
        return FALSE;
    }
    export->file = g_fopen(part, "wb");
    if (!export->file) {
        syslog(LOG_ERR, "Could not open %s: %s", part, g_strerror(errno));
        curl_easy_cleanup(curl);
        return FALSE;
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_video);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, export);
    g_autofree gchar* problem = send_request(curl);
    curl_easy_cleanup(curl);
    gboolean ok = close_clip(export) && !problem;
    if (is_cancelled(export)) {
        syslog(LOG_INFO, "The export was stopped");
        ok = FALSE;
    } else if (!ok) {
        // Our own reason says more than libcurl's, which only knows that we stopped it.
        syslog(LOG_ERR, "The export failed: %s", export->problem ? export->problem : problem);
    } else if (!is_matroska(part)) {
        // The camera answers with XML instead of video when it refuses.
        syslog(LOG_ERR, "The answer is not a Matroska file");
        ok = FALSE;
    } else if (g_rename(part, export->path) != 0) {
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
    gboolean saved = run_export(export);
    free_export(export);
    g_idle_add(on_export_done, app);
    return GINT_TO_POINTER(saved);
}

// Stops an export that runs, and waits for it: about a second at most, unless
// the disk itself is slow. The clip is still wanted, so it is made later, when
// the disk is ready again.
static void stop_export(App* app) {
    if (app->exporter) {
        g_atomic_int_set(&app->cancel, 1);
        gboolean saved = GPOINTER_TO_INT(g_thread_join(app->exporter));
        app->exporter  = NULL;
        app->wanted    = !saved && app->export;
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

// Makes the clip that was asked for, once, as soon as the disk is ready.
static void export_if_wanted(App* app) {
    if (app->wanted && app->storage && app->writable && !app->full) {
        app->wanted = FALSE;
        start_export(app);
    }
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
    stop_export(app);  // it writes to the disk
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
    syslog(LOG_INFO, "Our folder is %s", app->folder);
    // An app that was killed during an export leaves half a clip.
    g_autofree gchar* path = file_path(app);
    g_autofree gchar* part = g_strconcat(path, ".part", NULL);
    if (g_remove(part) == 0) {
        syslog(LOG_INFO, "Deleted an unfinished clip");
    }
    export_if_wanted(app);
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
    } else if (!writable || full) {
        stop_export(app);
    } else if (!app->storage && !app->setting_up) {
        set_up_disk(app);
    } else {
        export_if_wanted(app);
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
    gboolean export = g_strcmp0(get_setting(app, "Export"), "yes") == 0;
    if (export != app->export) {
        app->export = export;
        app->wanted = export;
        export_if_wanted(app);
        if (app->wanted) {  // such as at start
            syslog(LOG_INFO, "The export waits until %s is ready", app->disk);
        }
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
    const char* settings[] = {"CheckEverySeconds", "ClipSeconds", "Export"};
    for (size_t i = 0; i < G_N_ELEMENTS(settings); i++) {
        if (!ax_parameter_register_callback(app.params, settings[i], on_param_changed, &app,
                                            &error)) {
            syslog(LOG_ERR, "Could not watch %s: %s", settings[i], error->message);
            return EXIT_FAILURE;
        }
        g_hash_table_replace(app.settings, g_strdup(settings[i]), get_param(&app, settings[i]));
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
    release_disk(&app);
    if (app.setting_up || app.releasing) {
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
    g_hash_table_unref(app.settings);
    g_main_loop_unref(app.loop);
    syslog(LOG_INFO, "Stopped");
    return EXIT_SUCCESS;
}
