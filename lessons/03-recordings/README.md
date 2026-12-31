---
title: Find and export recordings
summary: Ask the camera for its own recordings with VAPIX from inside your app, and save the end of the newest one as a video clip.
time: 1 to 2 hours
needs: Lesson 1, at least one recording on the disk
code: yes
---

# Lesson 3: Find and export recordings

## What you'll learn

- How to list the camera's **recordings** with VAPIX, from inside the app
- How to read an **XML** answer with GLib
- How to **export** a part of a recording as one video file
- How to run something slow in a **thread**, and stop it in time

## The idea

The camera can record to the same disk your app writes to: all the time, or when a rule says so. An app can use those recordings, for example to save the ten seconds before a door opened.

Recordings belong to the camera. They are in its own folders, in many small pieces, and an app has no business there. So the app asks for them with **VAPIX**, the camera's HTTP API:

```text
record/list.cgi                     which recordings are there?
record/export/properties.cgi        can I have this part of that one?
record/export/exportrecording.cgi   give it to me as one file
```

An app can't use your login for this. The camera makes it a **service account** of its own, which works only on `127.0.0.12`, an address that only apps on the camera can reach. [IO lesson 2](https://axis.mohome.net/Axis_ACAP_Tutorial_IO/02-drive-output/) explains that part in detail; the code here is the same.

| Setting | Default | Means |
| --- | --- | --- |
| `Disk` | `SD_DISK` | The disk with the recordings, and for the clip. Read when the app starts. |
| `CheckEverySeconds` | `60` | How often to look at the list |
| `Export` | `no` | Changing it to `yes` exports the end of the newest finished recording, once |
| `ClipSeconds` | `10` | How much of it |
| `KeepFiles` | `yes` | `no` deletes `clip.mkv` when the app stops |

![Your app, sto_recordings. 1: it gets its own VAPIX service account from the camera over D-Bus. 2: it asks record/list.cgi on 127.0.0.12 for the newest recordings. 3: it asks exportrecording.cgi for the end of the newest finished one; the camera reads the recording from the SD card. 4: the app writes the video it gets to clip.mkv in its own folder on the SD card.](images/how-it-works.webp)

> [!WARNING]
> Recordings can show people. Follow the rules for recorded video that apply where you are, and delete the clip when you are done.

## Is there a recording?

This asks for the newest one. The app makes the same request, but only for its own disk, with `diskid=SD_DISK`:

```sh
curl -s --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/record/list.cgi?recordingid=all&sortorder=descending&maxnumberofresults=1"
```

If the answer has no `<recording ...>`, record something first: start a recording to the disk from the device's web page, and stop it after half a minute.

## Build, install and run

If you opened a new terminal, load `camera.env` first. Then go to this lesson's folder, and build, install and start the app:

<!-- tabs:install -->
### cam.sh

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/03-recordings
./build.sh
cam.sh install build/Storage_3_Recordings_1_0_0_aarch64.eap
cam.sh start sto_recordings
cam.sh logs sto_recordings
```

### curl

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/03-recordings
./build.sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" -F packfil=@build/Storage_3_Recordings_1_0_0_aarch64.eap \
  "http://$CAM/axis-cgi/applications/upload.cgi"
curl --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/applications/control.cgi?action=start&package=sto_recordings"
curl -s --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/admin/systemlog.cgi" | grep -i sto_recordings
```
<!-- /tabs -->

## What you should see

On our camera, with `CheckEverySeconds` set to `5`:

```text
sto_recordings[217244]: Settings: Disk=SD_DISK CheckEverySeconds=5
sto_recordings[217244]: Newest recording: 9b5e134bb7a2423e09767408e19affcb:20261221131426831960, continuous, from 2026-12-21T13:14:26.831960Z to 2026-12-21T13:14:32.398598Z (completed)
sto_recordings[217244]: The camera has a disk called SD_DISK
sto_recordings[217244]: The camera has a disk called NetworkShare
sto_recordings[217244]: SD_DISK: available=yes writable=yes full=no exiting=no
sto_recordings[217244]: Our folder is /var/spool/storage/areas/SD_DISK/sto_recordings
```

The first word after `Newest recording` is its **ID**. It looks different on other AXIS OS versions, so an app should never take it apart. Then come the type of recording, when it started and stopped, in UTC, and `completed`: it's finished. A recording that still runs ends in `now (recording)`.

Now ask for a clip:

<!-- tabs:install -->
### cam.sh

```sh
cam.sh set sto_recordings Export yes
```

### curl

```sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" --get "http://$CAM/axis-cgi/param.cgi?action=update" \
  --data-urlencode root.sto_recordings.Export=yes
```
<!-- /tabs -->

> [!NOTE]
> Wait a few seconds after the app starts before you change a setting. In the first second or two the camera can save the new value without telling the app. If the log shows nothing new, restart the app: it reads all settings when it starts.

With `ClipSeconds` set to `5`, our camera's log goes on like this:

```text
sto_recordings[217244]: Exporting 9b5e134bb7a2423e09767408e19affcb:20261221131426831960 from 2026-12-21T13:14:26.831960Z to 2026-12-21T13:14:32.398598Z, about ? kB
sto_recordings[217244]: Saved /var/spool/storage/areas/SD_DISK/sto_recordings/clip.mkv, 2518234 bytes
```

- **`Exporting`** shows what the camera will really give. We asked for the last 5 seconds, from 13:14:27, but the clip starts a little earlier, at 13:14:26.8. Video can only start at a **key frame**, a complete picture, so the camera goes back to the last one before the time you ask for.
- **`about ? kB`**: some AXIS OS versions estimate the size of the clip here. This one doesn't.
- **`Saved`**: the clip is complete, and it is on the disk.

Each change to `yes` makes one clip. Set `Export` to `no` and to `yes` again for the next one: it replaces the last. If `Export` is still `yes` when the app starts, that counts as a change too, so set it back to `no` when you have your clip.

> [!NOTE]
> Wait a few seconds after the app starts before you change a setting. In the first second or two the camera can save the new value without telling the app. If no `Exporting` line shows up, set `Export` to `no` and to `yes` again.

## Watch the clip

The clip is on the camera's disk. To see the same video on your computer, make the same export yourself, with the values from the log line `Exporting`:

```sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" --get -o clip.mkv \
  "http://$CAM/axis-cgi/record/export/exportrecording.cgi" \
  --data-urlencode schemaversion=1 --data-urlencode exportformat=matroska \
  --data-urlencode diskid=SD_DISK --data-urlencode 'recordingid=<ID>' \
  --data-urlencode 'starttime=<from>' --data-urlencode 'stoptime=<to>'
```

**Matroska**, `.mkv`, is a container for video and sound. [VLC](https://www.videolan.org/vlc/) plays it.

## How the code works

The app is [`app/main.c`](app/main.c). It is C. The disk part is the same as in lesson 1, and the service account is the same as in IO lesson 2. Four parts are new.

### 1. Ask for the list

```c
g_autofree gchar* url = g_strdup_printf(
    RECORD_API "list.cgi?recordingid=all&diskid=%s&sortorder=descending&maxnumberofresults=%d",
    disk, max);
```

A disk can hold thousands of recordings. `sortorder=descending` puts the newest first, and `maxnumberofresults` makes sure that we only get what we need.

`disk` has been through `g_uri_escape_string()`. A URL gives characters such as `&` and `:` a meaning of their own, so each value that goes into one must be **escaped** first. Recording IDs need it too: on some versions of AXIS OS they have a `:` in them.

### 2. Read the XML

The answer is XML, with everything we need in attributes:

```text
<recording diskid="..." recordingid="..." starttime="..." stoptime="..." ...>
```

GLib has a small XML reader, `GMarkup`. It goes through the text once, and calls our function at the start of each element:

```c
GMarkupParser parser = {.start_element = on_element};
```

`on_element()` puts the attributes of every `<recording>` in a `GHashTable`, a table from name to value. After that, `attribute(recording, "starttime")` is all it takes. GMarkup reads simple XML only, not everything XML can do, but this is simple.

### 3. Export in a thread

```c
app->exporter = g_thread_new("export", export_thread, export);
```

An export may take minutes, and the main loop can't wait for that: it's where the news comes in that the disk is exiting. So the export runs in a **thread**, next to the main loop. The list of recordings is a short answer, so the app does ask for that on the main loop, and gives up after 10 seconds. Two rules keep the thread safe:

- The thread gets its own copy of everything it needs, in `Export`. It doesn't read the app's settings or paths while the main loop may be changing them.
- The one thing they share is `cancel`, a number that both only touch with `g_atomic_int_get()` and `g_atomic_int_set()`, which are made for this.

`release_disk()` starts with `stop_export()`: it sets `cancel`, and waits for the thread with `g_thread_join()`. The thread must notice that soon, also when the camera is slow and no video comes in. For this libcurl has a progress function:

```c
curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress)
```

It is off until `CURLOPT_NOPROGRESS` is set to `0`. Then libcurl calls it about once a second or more often, whether there is data or not. `on_progress()` returns `cancel`, and anything but `0` makes libcurl stop. So the file is closed before the disk goes away. The same happens when the disk becomes full or read-only.

A clip that was stopped is still **wanted**: the app remembers that, and starts again when the disk is ready.

### 4. A file that is always complete

```c
g_autofree gchar* part = g_strconcat(export->path, ".part", NULL);
```

The video goes into `clip.mkv.part`. Only when all of it is there, and it starts with the four bytes every Matroska file starts with, `g_rename()` gives it its real name. Whoever finds a `clip.mkv` can trust it. If the app is killed halfway, the `.part` file stays behind, and the app deletes it the next time it sets up the disk. The check of the four bytes matters: when the camera refuses an export, it can answer with an XML message instead of a video.

## Try it yourself

1. **List more.** Log the five newest recordings at start, not only the newest.
2. **One clip per recording.** Put the start time in the file's name, and keep the last five clips, with what you learned in lesson 2.
3. **Only one kind.** Export only recordings that a rule started: `recordingtype` is `triggered`.
4. **Export on an event.** Start the export when an input becomes active, with `axevent` as in [IO lesson 1](https://axis.mohome.net/Axis_ACAP_Tutorial_IO/01-read-input/).

## Build it with AI

An AI assistant can explain this app, change it, and help when something breaks. [Foundations lesson 6](https://axis.mohome.net/Axis_ACAP_Tutorials/06-ai/) shows how. Try the *Change it* exercise below yourself first, then with the assistant, and compare.

**Understand it.** In **Ask** mode:

```text
In lessons/03-recordings/app/main.c, which code runs in the export thread and which on the main loop? What do they share, and what happens when the SD card is unmounted during an export?
```

**Change it.** This is exercise 1 from *Try it yourself*. In **Agent** mode:

```text
In lessons/03-recordings, log the five newest recordings when the app starts, one line each. Later, keep logging only the newest one when it changes. Then build the lesson with ./build.sh and fix any errors.
```

**Check its work** before you keep it:

- It uses `list_recordings()` with another number, and doesn't fetch everything.
- It works with fewer than five recordings, and with none.
- It frees the list, or uses `g_autoptr(GPtrArray)` as the code does now.

**When it goes wrong**, paste the exact lines, not a description of them:

```text
The export doesn't work. Here is the app's log:
<paste the log lines>
```

> [!NOTE]
> **What we saw.** Claude's change built and worked without a fix from us. At start, our camera logged one line `Newest recording: ...` and four lines `Older recording: ...`. The next checks, which ask for one recording only, didn't repeat them, and the export still worked. The app asks for five until it gets its first answer, so when the first request fails, the list comes a little later instead of never. No new recording was made while we watched, so we didn't see the line for a new newest one.

## If something goes wrong

<details>
<summary><code>No recordings on SD_DISK</code></summary>

The disk is empty, or the recordings are on another one. Leave `diskid` out, as in *Is there a recording?*, and look at the `diskid` in the answer.

</details>

<details>
<summary><code>No export: no finished recording on SD_DISK</code></summary>

The newest 20 recordings all still run, or there are none. Stop one, or wait until it's finished.

</details>

<details>
<summary><code>Could not get a VAPIX account</code></summary>

The Axis device has no VAPIX service accounts, or only an early version of them: they came with AXIS OS 11.6, and got their final form in 11.9. Update its AXIS OS. The manifest must also list the D-Bus method under `resources.dbus.requiredMethods`.

</details>

<details>
<summary><code>The camera can't export this recording: ...</code></summary>

The rest of the line is the camera's answer, with an error code and a text. The recording may just have been deleted to make space, or it may be damaged.

</details>

<details>
<summary><code>The export failed: ...</code></summary>

The rest of the line says why. `the clip is too big` means more than 200 MB, the limit `MAX_CLIP_BYTES` in `main.c`: lower `ClipSeconds`. `No space left on device` means the disk is full. Other texts come from libcurl or the camera.

</details>

<details>
<summary><code>Listing the recordings failed: the camera answered HTTP 400</code></summary>

The camera doesn't accept the request. That happens when the disk in the setting `Disk` isn't there, such as `NetworkShare` when no network share is set up.

</details>

<details>
<summary><code>Listing the recordings failed: Couldn't connect to server</code> or <code>Timeout was reached</code></summary>

The app can't reach `127.0.0.12`. If the camera uses a proxy (**System -> Network -> Global proxies**), add `127.0.0.12` to its **No proxy** list.

</details>

## Axis's examples

Axis's own example code for the parts, to compare with:

- [`vapix`](https://github.com/AxisCommunications/acap-native-sdk-examples/tree/main/vapix): a VAPIX service account from D-Bus, and a request with libcurl.
- [`recording-playback`](https://github.com/AxisCommunications/acap-native-sdk-examples/tree/main/recording-playback): newer APIs that find recordings over D-Bus and give the app each piece of video as a file. They came with ACAP Native SDK 12.11, so this lesson, which also runs on AXIS OS 11.11, doesn't use them.

## Next

This is the last lesson of this track so far. For more ideas, look at the [other tracks](https://axis.mohome.net/Axis_ACAP_Tutorials/).
