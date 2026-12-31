# Instructions for AI assistants

This repository is the Storage and recordings track of a beginner tutorial for ACAP, the app platform of Axis network cameras. Each folder in `lessons/` is one complete app in C, with a lesson text (`README.md`). The reader has done the Foundations lessons (<https://github.com/Mo3he/Axis_ACAP_Tutorials>) but is often new to C: explain what you change, keep code simple, and keep the style of the existing lesson code.

Foundations lesson 6 (<https://axis.mohome.net/Axis_ACAP_Tutorials/06-ai/>) explains this file to readers.

## This track

- All lessons use axstorage, the Edge Storage API. The order is fixed: `ax_storage_list()`, `ax_storage_subscribe()`, wait for the status, `ax_storage_setup_async()`, `ax_storage_get_path()`, normal C file functions, `ax_storage_release_async()`, `ax_storage_unsubscribe()`. The manifest needs the group `storage` (`resources.linux.user.groups`).
- The status callback doesn't say what changed: ask `ax_storage_get_status()` for all four statuses. Set up only when the disk is writable, not full and not exiting. When it is exiting or no longer available, stop at once and release it.
- Setup and release answer later, in a callback on the main loop. At the end of `main()` the loop runs once more, until the release has answered or a timeout passed.
- Never build the path to the disk yourself. Use the folder from `ax_storage_get_path()`; each app has its own. Never format a disk, and never delete a file the app didn't make.
- Files stay on the disk when the app is removed. `KeepFiles=no` makes each app delete its own files when it stops.
- Files are open only for the moment of a write, and end with `fflush()` and `fsync()`: an open file stops the camera from unmounting the disk. Times in files and names are UTC.
- Lesson 3 reads recordings with VAPIX, `record/list.cgi` and `record/export/` (XML answers, parsed with GLib's GMarkup), on `http://127.0.0.12`. The app gets its own VAPIX account over D-Bus (`com.axis.HTTPConf1.VAPIXServiceAccounts1.GetCredentials`, listed in the manifest under `resources.dbus.requiredMethods`). Recording IDs differ between AXIS OS versions and can hold characters such as `:`; always URL-escape them. The export runs in a thread, and a cancel flag stops it.

## How the apps are built

- Apps are cross-compiled inside the ACAP Native SDK container image, `axisecp/acap-native-sdk:12.10.0-<arch>-ubuntu24.04`. Nothing is compiled on the host. Don't suggest installing a compiler, the SDK or libraries on the computer.
- Build a lesson with `./build.sh` in its folder. It runs the lesson's `Dockerfile` with Docker or Podman and leaves the package (`*.eap`) in `build/`. `ARCH=armv7hf ./build.sh` builds for older 32-bit cameras.
- Each `app/` folder has `manifest.json` (schema 2.0.0), `Makefile`, `LICENSE` and the C code. The `Makefile` lists the libraries in `PKGS` and gets their flags from `pkg-config`. Add a library there, by its pkg-config name, when the code needs it.
- The code is compiled with `-Wall -Wextra -Werror`: every warning stops the build. Fix warnings; don't remove the flags.
- When you change a lesson, build it and read the compiler output. A change isn't done until `./build.sh` succeeds.

## The real APIs are in `.sdk/`

- `tools/sdk-headers.sh` copies the SDK's header files into `.sdk/<arch>/include/`. If `.sdk/` is missing, ask the reader to run it.
- **Before you use an ACAP function, look up its declaration in `.sdk/aarch64/include/` and use that exact signature.** Don't guess names or arguments from memory or from other SDK versions: ACAP APIs have changed between versions, and a made-up function only fails when the reader builds.
- Where the APIs used here live. Include them the way the lessons do, for example `#include <axsdk/axparameter.h>`; the table shows where the declarations are:

| API | Header in `.sdk/aarch64/include/` | Used for |
| --- | --- | --- |
| axparameter | `axsdk/ax_parameter/ax_parameter.h` | the app's settings |
| axstorage | `axsdk/axstorage/ax_storage.h` | the disks |
| GLib, GIO | `glib-2.0/` | main loop, timers, threads, strings, XML (`glib/gmarkup.h`), D-Bus (`gio/gdbusconnection.h`) |
| libcurl | `curl/curl.h`, `curl/easy.h` | VAPIX requests on `127.0.0.12` |

- Official documentation: <https://developer.axis.com/acap/>, the API reference at <https://developer.axis.com/acap/api/native-sdk-api/>, the manifest at <https://developer.axis.com/acap/develop/manifest-schemas/>, and the examples at <https://github.com/AxisCommunications/acap-native-sdk-examples> (`axstorage`, `vapix`, `recording-playback`).
- VAPIX from an app: <https://developer.axis.com/acap/how-to-guides/VAPIX-access-for-ACAP-applications/>. The edge storage and recording APIs: <https://developer.axis.com/vapix/network-video/edge-storage-api/>.

## How the apps are written

- One `main.c` per app, plain C with GLib. A `GMainLoop` runs the app; timers use `g_timeout_add_seconds()`; `SIGTERM` and `SIGINT` quit the loop through `g_unix_signal_add()`.
- axstorage calls its callbacks on the main loop. libcurl requests block, so every request has a timeout (`CURLOPT_TIMEOUT`); a long one, such as an export, runs in a thread.
- Logging is `syslog()`. The camera's system log keeps `LOG_INFO` and more important messages, and leaves out `LOG_DEBUG`, even when the app sends it with `setlogmask()` (Foundations lesson 5).
- Settings are declared in `manifest.json` under `paramConfig` and read with axparameter. Never call `ax_parameter_*` from inside a parameter callback: that deadlocks. A callback only keeps the new value it was given (`app->settings`) and schedules the real work on the main loop with `g_timeout_add()`, 300 ms later, as the lessons do; an `apply_pending` flag makes sure several changes at once are applied together, once. That work uses the kept values: call `ax_parameter_get()` only at the start, because later it can meet the camera sending the next change, and then both wait 20 seconds.
- Check every return value and every `GError`, log a clear message, and free what you allocate. Long-running work must not block the main loop.
- Leave `version` and `appName` in `manifest.json` as they are, unless the reader asks. The lesson text installs the package by its file name, which contains the version, and a new `appName` installs a second app next to the old one.
- Keep the comments short and for beginners, like the existing ones.

## Keep a change small

The reader is following a lesson, and compares your change with the lesson text.

- Change the app: the files in `app/`, and the `Makefile` or `Dockerfile` when needed. Don't edit `README.md`, the exercises, images or other lessons unless the reader asks.
- Don't change behavior that wasn't asked for, such as how often the app logs, what it logs, thresholds or features. If the request needs such a change, say so.
- Keep the comments that explain the code. Update a comment only where the code it describes has changed.
- Never write example log lines or output you haven't seen. To show the result, ask the reader to run the app and paste its log.

## Running on the camera

- `tools/cam.sh` talks to the camera with curl: `cam.sh install build/*.eap`, `cam.sh start <appName>`, `cam.sh logs <appName>`, `cam.sh set <appName> <setting> <value>`. `cam.sh help` lists everything.
- `cam.sh` reads the camera's address and login from environment variables, which the reader keeps in `~/acap/Axis_ACAP_Tutorials/camera.env`. **Never open, print or copy `camera.env`, and never put a camera password in code, a command or a file.**
- `camera.env` also sets `VENDOR` and `VENDOR_ID`, which `build.sh` writes into the package. In a terminal that hasn't loaded it, `./build.sh` still works, but the package has the placeholder vendorId `0000000000`, and the camera refuses to replace an installed copy (error 27) or, on AXIS OS 13, to install it at all (error 53). So use `./build.sh` to check that the code compiles, and let the reader install with the VS Code task **ACAP: build, install and start this lesson**, which loads `camera.env` first.
- After a change, the check is: build, install, start, then read the log with `cam.sh logs <appName>`. Ask the reader to paste the log lines if you can't run the commands yourself.
- `cam.sh` prints the curl command for each request; the lessons show both.

## Editing the lesson texts

Only when the reader asks for it:

- American English, sentence-case headings, no em dashes, `->` for menu paths such as **System -> Plain config**.
- Say **Axis device** for Axis hardware in general; say *camera* only where a camera is meant (video, or the reader's own test camera). Never rename what real output or a screenshot shows.
- Shell (scripts and shell blocks): `"$FOO"`, not `"${FOO}"`, unless braces are needed (`${FOO:-x}`, `${FOO}_bar`); static strings in single quotes, or none for one plain word; always quote expansions.
- Images are WebP or SVG.
- Test every command you add to a lesson.
