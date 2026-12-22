---
title: Write files to the SD card or network share
summary: Give your app its own folder on the camera's SD card or network share, add to a file there, and let go of the disk in time when it is unmounted, full or removed.
time: 45 to 90 minutes
needs: Foundations lessons 0 to 3, an SD card or a network share in the Axis device
code: yes
---

# Lesson 1: Write files to the SD card or network share

## What you'll learn

- How to list the device's disks and follow their **status** with the **Edge Storage API**, `axstorage`
- How to **set up** a disk, so that your app gets its own folder on it
- How to write a line so that it is really on the disk
- What **exiting** means, and why your app must **release** the disk then

## The idea

An app's settings hold a few short values. Its own `localdata` folder is on the device's built-in flash memory, which wears out when you write to it often. Logs, measurements and pictures belong on a disk: an **SD card** in the device, or a **network share** (a folder on a NAS or server that the device connects to).

A disk is different from built-in memory in one way: it isn't always there. It can be missing, full or read-only, and someone can unmount it while your app runs. So an app doesn't just open a file on it. It asks the device, with the Edge Storage API:

| Status | Means | What the app does |
| --- | --- | --- |
| **available** | The disk is mounted, ready to be used | If not: wait |
| **writable** | It isn't read-only | If not: don't write |
| **full** | There is no space left | If so: don't write, only delete |
| **exiting** | The disk is about to be unmounted | Stop using it now, and release it |

This app adds a line to a file, `load.csv`, every 10 seconds: the time, and how busy the device's processor is. Its settings:

| Setting | Default | Means |
| --- | --- | --- |
| `Disk` | `SD_DISK` | The disk to use: `SD_DISK`, or `NetworkShare`. Read when the app starts. |
| `WriteEverySeconds` | `10` | How often to add a line |
| `KeepFiles` | `yes` | `no` deletes `load.csv` when the app stops |

![Your app, sto_files, uses the Edge Storage API, axstorage. 1: it subscribes, and the API reports the status of the disk SD_DISK. 2: when the disk is ready, the app asks for a setup and gets the path of its own folder. 3: the app adds lines to load.csv in that folder with normal file functions. 4: when the disk is about to go away, or the app stops, the app releases it.](images/how-it-works.webp)

## Build, install and run

If you opened a new terminal, load `camera.env` first. Then go to this lesson's folder, and build, install and start the app. `cam.sh` is the helper script from the setup lessons; the curl tab does the same without it.

<!-- tabs:install -->
### cam.sh

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/01-write-files
./build.sh
cam.sh install build/Storage_1_Files_1_0_0_aarch64.eap
cam.sh start sto_files
cam.sh logs sto_files
```

### curl

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/01-write-files
./build.sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" -F packfil=@build/Storage_1_Files_1_0_0_aarch64.eap \
  "http://$CAM/axis-cgi/applications/upload.cgi"
curl --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/applications/control.cgi?action=start&package=sto_files"
curl -s --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/admin/systemlog.cgi" | grep -i sto_files
```
<!-- /tabs -->

## What you should see

The app logs this:

```text
sto_files[464419]: Settings: Disk=SD_DISK WriteEverySeconds=10
sto_files[464419]: The camera has a disk called SD_DISK
sto_files[464419]: The camera has a disk called NetworkShare
sto_files[464419]: SD_DISK: available=yes writable=yes full=no exiting=no
sto_files[464419]: Our folder is /var/spool/storage/areas/SD_DISK/sto_files; load.csv has 0 lines
sto_files[464419]: Wrote line 1 of load.csv
sto_files[464419]: Wrote line 2 of load.csv
sto_files[464419]: Wrote line 3 of load.csv
sto_files[464419]: Wrote line 4 of load.csv
sto_files[464419]: Wrote line 5 of load.csv
```

The camera lists `NetworkShare` even when no network share is set up: the list says which disks it knows, and the status says which one you can use. `Our folder` is made by the camera, with the app's name.

Now stop the app and start it again:

```text
sto_files[464419]: Released SD_DISK
sto_files[464419]: Stopped
sto_files[465582]: Settings: Disk=SD_DISK WriteEverySeconds=10
sto_files[465582]: The camera has a disk called SD_DISK
sto_files[465582]: The camera has a disk called NetworkShare
sto_files[465582]: SD_DISK: available=yes writable=yes full=no exiting=no
sto_files[465582]: Our folder is /var/spool/storage/areas/SD_DISK/sto_files; load.csv has 5 lines
sto_files[465582]: Wrote line 6 of load.csv
```

The five lines are still there.

## Take the disk away

While the app runs, unmount the SD card: this makes it safe to take the card out. Don't do this while the camera records to it.

```sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/disks/mount.cgi?action=unmount&diskid=SD_DISK"
```

Wait a little, and mount it again:

```sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/disks/mount.cgi?action=mount&diskid=SD_DISK"
```

The log on our camera, which had `WriteEverySeconds` set to `1`:

```text
sto_files[473772]: Wrote line 1 of load.csv
sto_files[473772]: SD_DISK: available=yes writable=no full=no exiting=yes
sto_files[473772]: Released SD_DISK
sto_files[473772]: SD_DISK: available=no writable=no full=no exiting=no
sto_files[473772]: SD_DISK: available=yes writable=yes full=no exiting=no
sto_files[473772]: Our folder is /var/spool/storage/areas/SD_DISK/sto_files; load.csv has 1 lines
sto_files[473772]: Wrote line 2 of load.csv
sto_files[473772]: Wrote line 3 of load.csv
```

Read the four statuses from left to right:

- **`writable=no` and `exiting=yes`**: the camera is about to unmount the disk, and waits for the apps to let go. The app stops writing and releases the disk.
- **`available=no`**: the disk is gone.
- **`available=yes writable=yes`**: it's back. The app sets it up again, finds the line from before, and goes on.

## How the code works

The app is [`app/main.c`](app/main.c). It is C. It has five parts.

### 1. Ask for access to the disks

An app runs as its own user, which may not touch the disks. The manifest asks for membership of the group that may:

```json
"resources": {
  "linux": {
    "user": {
      "groups": ["storage"]
    }
  }
}
```

The `Makefile` adds the library: `axstorage` in `PKGS`.

### 2. List and subscribe

`watch_disk()` starts with the list of disks:

```c
GList* disks = ax_storage_list(&error);
```

It returns the disks' names, their **IDs**. If ours is one of them, the app subscribes to it:

```c
app->subscription = ax_storage_subscribe(app->disk, on_disk_status, app, &error);
```

This asks for a call to `on_disk_status()` now, and again each time something about the disk changes. That call doesn't say what changed, so it leads to `check_disk()`, which asks for all four statuses:

```c
gboolean exiting = get_status(app, AX_STORAGE_EXITING_EVENT, &known);
```

`get_status()` is our own small function around `ax_storage_get_status()`. That can fail, and then its answer, `FALSE`, means nothing: for `exiting` it would even look like good news. So `get_status()` also sets `known` to `FALSE`, and `check_disk()` then treats the disk as not available.

### 3. Set up, and get a folder

```c
if (exiting || !available) {
    release_disk(app);
} else if (writable && !full && !app->storage && !app->setting_up) {
    set_up_disk(app);
}
```

This is the heart of the app. When the disk is fine and we don't have it yet, `ax_storage_setup_async()` asks for it. **Async** means that the function returns at once, and the answer comes later, in the callback `on_set_up()`. It brings an `AXStorage` pointer, our ticket for this disk, and `ax_storage_get_path()` turns that into the path of our folder.

Always use this path. Don't put it together yourself: it's the camera that decides where a disk is.

A setup can fail while the disk's status stays the same. Then no new call to `on_disk_status()` comes, and an app that only waits for one would wait forever. So after each failure `retry_later()` starts a timer, which calls `check_disk()` again after 30 seconds.

### 4. Write a line

From here on it is normal C: `fopen()`, `fprintf()`, `fclose()`. GLib's `g_fopen()` is the same as `fopen()`. Two things matter on a disk that can go away:

```c
gboolean ok = fprintf(file, "%s,%.2f\n", time, load) > 0 && fflush(file) == 0 &&
              fsync(fileno(file)) == 0;
```

- `fprintf()` only puts the text in a buffer. `fflush()` hands it to the system, and `fsync()` waits until it is on the disk. Without them, a full disk can go unnoticed, and the last lines are lost when the power goes.
- The file is open only for this moment. A file that stays open can stop the camera from unmounting the disk.

### 5. Release, also when the app stops

`ax_storage_release_async()` tells the camera that the app is done with the disk. The answer comes later here too. That is a problem at the end of `main()`, where the main loop has stopped and nobody would hear it. So the app runs the loop once more:

```c
release_disk(&app);
if (app.setting_up || app.releasing) {
    g_timeout_add_seconds(RELEASE_TIMEOUT_SECONDS, on_release_timeout, &app);
    g_main_loop_run(app.loop);
}
```

`setting_up` is there for an app that is stopped in the middle of a setup: `on_set_up()` then sees `stopping`, and releases the disk at once. `on_released()` ends the loop, or the timeout does, so the app always stops.

> [!IMPORTANT]
> Files on the disk stay there when you remove the app. To clean up after this lesson, set `KeepFiles` to `no`, and then stop or remove the app: it deletes `load.csv` when it stops.

## Try it yourself

1. **Say how much space is left.** After the setup, log the free space on the disk in megabytes. `statvfs()` from `<sys/statvfs.h>` gives it for a path: multiply `f_bavail` by `f_frsize`.
2. **Use a network share.** Add one on the device's web page, set `Disk` to `NetworkShare` and restart the app. Open the file on your computer.
3. **A header line.** When the file is new, write `time,load` as its first line.
4. **Another value.** Add the camera's uptime, the first number in `/proc/uptime`, as a third column.

## Build it yourself

Would you rather write the code than read it? The `exercise` folder is this lesson's app with the important pieces taken out, and a `TODO` comment where each one was. Fill them in, with *How the code works* above as your guide, then build it. Install and start it the same way as above, with the package from the `exercise` folder:

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/01-write-files/exercise
./build.sh
```

<!-- exercise-steps -->

1. `app/manifest.json`: After acapPackageConf, add resources.linux.user.groups with the one group the app needs to use the disks: storage.

   <details><summary>Hint</summary>

   resources sits next to acapPackageConf, at the top level, so a comma goes between them. groups is a list of strings.

   </details>

2. `app/main.c`: Write one line, the time and the load with two decimals, and make sure it is on the disk: set ok to TRUE only when fprintf(), fflush() and fsync() all went well. Then delete the line under this TODO.

   <details><summary>Hint</summary>

   fprintf() returns the number of characters, or less than 0. fflush() and fsync() return 0 when they went well. fsync() wants a file descriptor: fileno(file).

   </details>

3. `app/main.c`: Release app->storage with ax_storage_release_async(): the callback is on_released, and it gets app. Then delete the line under this TODO.

   <details><summary>Hint</summary>

   The declaration is in .sdk/aarch64/include/axsdk/axstorage/ax_storage.h. The last argument is &error.

   </details>

4. `app/main.c`: Get the path of our folder on this disk into app->folder, with ax_storage_get_path().

   <details><summary>Hint</summary>

   It takes the AXStorage pointer and &error, and returns a string that we must free later.

   </details>

5. `app/main.c`: Decide: release the disk when it is exiting or not available. Otherwise set it up when it is writable and not full, and we don't have it yet and are not waiting for it.

   <details><summary>Hint</summary>

   release_disk(app) and set_up_disk(app) do the work. app->storage is NULL while we don't have the disk, and app->setting_up is TRUE while we wait for it.

   </details>

<!-- /exercise-steps -->

Stuck? Open a step's hint above, or run `./check.sh` in the `exercise` folder: it shows only the lines where your files differ from the lesson's. The finished code is in [`app/`](app/).

## Build it with AI

An AI assistant can explain this app, change it, and help when something breaks. [Foundations lesson 6](https://axis.mohome.net/Axis_ACAP_Tutorials/06-ai/) sets up VS Code with GitHub Copilot for these repositories and shows how to review what it does; the prompts work in other AI assistants too. Try the *Change it* exercise below yourself first, then with the assistant, and compare.

**Understand it.** In **Ask** mode:

```text
Explain how lessons/01-write-files/app/main.c decides when to set up and when to release the disk, step by step. Name the functions involved. What happens when the SD card is unmounted while the app runs?
```

**Change it.** This is exercise 1 from *Try it yourself*. In **Agent** mode:

```text
In lessons/01-write-files, log the free space on the disk in megabytes each time the disk has been set up, with statvfs(). Then build the lesson with ./build.sh and fix any errors.
```

**Check its work** before you keep it:

- It uses the path from `ax_storage_get_path()`, not a path it made up.
- It multiplies in 64 bits. `f_bavail * f_frsize` in 32 bits is too small for a large card on a 32-bit camera.
- It uses `f_bavail`, the space an app may use, not `f_bfree`.

**When it goes wrong**, paste the exact lines, not a description of them:

```text
The app doesn't write to the SD card. Here is its log:
<paste the log lines>
```

> [!NOTE]
> **What we saw.** Claude's change built and worked the first time, and we had nothing to fix. After each setup, also when the card was mounted again, our camera logged `Free space on the disk: 226760 MB`, right after the line `Our folder is ...`. The code uses the folder from `ax_storage_get_path()` and `f_bavail`, and it multiplies in 64 bits: a 32-bit camera with a 32 GB card logged the right number too. When `statvfs()` fails, the app only logs a warning and goes on.

## If something goes wrong

<details>
<summary><code>SD_DISK: available=no</code></summary>

No card, or it isn't mounted. Look at the disk's `status` with `disks/list.cgi?diskid=all`, as on this track's start page. `connected` means there is a card but it isn't mounted: mount it as in *Take the disk away*. The app waits, and goes on by itself when the disk is ready.

</details>

<details>
<summary><code>No disk called ...: change the setting Disk and restart the app</code></summary>

The lines above it in the log name the disks this device knows. Copy one of those names, exactly as it is written, into `Disk`. Then restart the app: it reads this setting only when it starts.

</details>

<details>
<summary><code>available=yes writable=no</code></summary>

The disk is read-only. An SD card adapter has a small lock switch on its side; a network share needs a user that may write. The disk can also be locked: see `locked` in the answer of `disks/list.cgi`.

</details>

<details>
<summary><code>Could not write to ...: No space left on device</code></summary>

The disk is full. The camera deletes its own oldest recordings to make space, unless it's told to keep them, but not the files of apps. Lesson 2 keeps an app within limits.

</details>

## Axis's examples

Axis's own example code for the same thing, to compare with:

- [`axstorage`](https://github.com/AxisCommunications/acap-native-sdk-examples/tree/main/axstorage): uses all disks at the same time, and writes two files to each.

## Next

This file grows forever, and lines are lost while the disk is away. [Lesson 2](../02-keep-tidy/README.md) solves both.
