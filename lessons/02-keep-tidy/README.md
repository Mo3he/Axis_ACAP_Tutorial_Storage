---
title: Keep the disk tidy
summary: Keep your app's files within limits, write in batches, and lose nothing while the disk is full, read-only or away.
time: 45 to 90 minutes
needs: Lesson 1
code: yes
---

# Lesson 2: Keep the disk tidy

## What you'll learn

- How to write in **batches**, with rows waiting in memory
- What **rotation** is: starting new files and deleting the oldest
- How to check the free space before you write
- How to keep collecting while the disk is full or away

## The idea

Lesson 1's app adds to one file forever. With a line every 10 seconds that is little, about 80 MB a year. But an app that writes such a line every millisecond adds more than 90 MB an hour, and fills a 32 GB card in two weeks. The camera needs the same disk for its recordings, so an app must decide how much space it takes, and stay under that.

It also loses lines: while the disk is away, nothing is written. This app separates the two jobs. One timer **collects**: it puts a row in a queue in memory. Another one **writes**: it adds all rows that wait to a file, if the disk is ready. If it isn't, the rows just keep waiting.

| Setting | Default | Means |
| --- | --- | --- |
| `Disk` | `SD_DISK` | The disk to use. Read when the app starts. |
| `SampleEverySeconds` | `10` | How often to make a row |
| `WriteEverySeconds` | `60` | How often to write the rows that wait |
| `MaxFileKB` | `64` | Start a new file when this one is so big. At most half of `MaxTotalKB`: the app lowers it if it's more. |
| `MaxTotalKB` | `1024` | All files of the app together. Above this, the oldest are deleted. |
| `MinFreeMB` | `100` | Don't write when the disk has less free space than this |
| `KeepFiles` | `yes` | `no` deletes the app's files when it stops |

![Your app, sto_tidy, adds a row to a queue in memory every 10 seconds. 1: every 60 seconds it checks if it can write: is the disk there, writable, not full, with enough free space? If not, the rows wait in memory. 2: if so, it adds all waiting rows to the newest file in its folder. 3: when all its files together are too big, it deletes the oldest.](images/how-it-works.webp)

## Build, install and run

If you opened a new terminal, load `camera.env` first. Then go to this lesson's folder, and build, install and start the app:

<!-- tabs:install -->
### cam.sh

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/02-keep-tidy
./build.sh
cam.sh install build/Storage_2_Tidy_1_0_0_aarch64.eap
cam.sh start sto_tidy
cam.sh logs sto_tidy
```

### curl

```sh
cd ~/acap/Axis_ACAP_Tutorial_Storage/lessons/02-keep-tidy
./build.sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" -F packfil=@build/Storage_2_Tidy_1_0_0_aarch64.eap \
  "http://$CAM/axis-cgi/applications/upload.cgi"
curl --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/applications/control.cgi?action=start&package=sto_tidy"
curl -s --anyauth -u "$CAM_USER:$CAM_PASS" \
  "http://$CAM/axis-cgi/admin/systemlog.cgi" | grep -i sto_tidy
```
<!-- /tabs -->

With the default settings it takes hours to fill a file. Make everything small, so you can watch it: a row every second, a write every 5 seconds, files of 1 kB and 2 kB in total:

<!-- tabs:install -->
### cam.sh

```sh
cam.sh set sto_tidy SampleEverySeconds 1
cam.sh set sto_tidy WriteEverySeconds 5
cam.sh set sto_tidy MaxFileKB 1
cam.sh set sto_tidy MaxTotalKB 2
```

### curl

```sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" --get "http://$CAM/axis-cgi/param.cgi?action=update" \
  --data-urlencode root.sto_tidy.SampleEverySeconds=1 \
  --data-urlencode root.sto_tidy.WriteEverySeconds=5 \
  --data-urlencode root.sto_tidy.MaxFileKB=1 \
  --data-urlencode root.sto_tidy.MaxTotalKB=2
```
<!-- /tabs -->

> [!NOTE]
> Wait a few seconds after the app starts before you change a setting. In the first second or two the camera can save the new value without telling the app. A new `Settings:` line in the log shows that the app has it. If none comes, restart the app: it reads all settings when it starts.

## What you should see

This is the log of the app when it starts with these small settings:

```text
sto_tidy[426646]: Settings: Disk=SD_DISK SampleEverySeconds=1 WriteEverySeconds=5 MaxFileKB=1 MaxTotalKB=2 MinFreeMB=100
sto_tidy[426646]: The camera has a disk called SD_DISK
sto_tidy[426646]: The camera has a disk called NetworkShare
sto_tidy[426646]: SD_DISK: available=yes writable=yes full=no exiting=no
sto_tidy[426646]: Our folder is /var/spool/storage/areas/SD_DISK/sto_tidy; it has 0 of our files
sto_tidy[426646]: New file load-20261221-225819.csv
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 130 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 260 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 390 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 520 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 650 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 780 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 910 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225819.csv, now 1040 bytes
sto_tidy[426646]: New file load-20261221-225859.csv
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 130 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 260 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 390 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 520 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 650 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 780 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 910 bytes
sto_tidy[426646]: Wrote 5 rows to load-20261221-225859.csv, now 1040 bytes
sto_tidy[426646]: Deleted load-20261221-225819.csv
sto_tidy[426646]: New file load-20261221-225939.csv
sto_tidy[426646]: Wrote 5 rows to load-20261221-225939.csv, now 130 bytes
```

- **`Wrote 5 rows`**: five rows waited in memory, and went to the disk together. A row is 26 bytes, so five are 130.
- **`now 1040 bytes`**: that is more than 1 kB, 1024 bytes. The next write starts a **new file**.
- **`Deleted`**: two files of 1040 bytes are more than 2 kB, so the oldest one goes.

## Make it wait on purpose

You don't have to fill a disk to see what happens on a full one. Ask for more free space than there is: set `MinFreeMB` to `100000000`, wait a little, and set it back to `100`.

<!-- tabs:install -->
### cam.sh

```sh
cam.sh set sto_tidy MinFreeMB 100000000
sleep 10
cam.sh set sto_tidy MinFreeMB 100
```

### curl

```sh
curl --anyauth -u "$CAM_USER:$CAM_PASS" --get "http://$CAM/axis-cgi/param.cgi?action=update" \
  --data-urlencode root.sto_tidy.MinFreeMB=100000000
sleep 10
curl --anyauth -u "$CAM_USER:$CAM_PASS" --get "http://$CAM/axis-cgi/param.cgi?action=update" \
  --data-urlencode root.sto_tidy.MinFreeMB=100
```
<!-- /tabs -->

On our camera, with a row every second and a write every 2 seconds (`MinFreeMB` was `0` before, and is again after):

```text
sto_tidy[481838]: Settings: Disk=SD_DISK SampleEverySeconds=1 WriteEverySeconds=2 MaxFileKB=64 MaxTotalKB=1024 MinFreeMB=100000000
sto_tidy[481838]: Keeping rows in memory: less than MinFreeMB is free
sto_tidy[481838]: Settings: Disk=SD_DISK SampleEverySeconds=1 WriteEverySeconds=2 MaxFileKB=64 MaxTotalKB=1024 MinFreeMB=0
sto_tidy[481838]: New file load-20261221-230422.csv
sto_tidy[481838]: Wrote 14 rows to load-20261221-230422.csv, now 364 bytes
```

For a while nothing is written, and the app says why, once. Then all 14 rows that waited are written together.

The same happens when you unmount the SD card, as in lesson 1. Our camera's log around an unmount:

```text
sto_tidy[482694]: New file load-20261221-230429.csv
sto_tidy[482694]: Wrote 2 rows to load-20261221-230429.csv, now 52 bytes
sto_tidy[482694]: SD_DISK: available=yes writable=no full=no exiting=yes
sto_tidy[482694]: Released SD_DISK
sto_tidy[482694]: SD_DISK: available=no writable=no full=no exiting=no
sto_tidy[482694]: Keeping rows in memory: the disk is not there
sto_tidy[482694]: SD_DISK: available=yes writable=yes full=no exiting=no
sto_tidy[482694]: Our folder is /var/spool/storage/areas/SD_DISK/sto_tidy; it has 1 of our files
sto_tidy[482694]: Wrote 14 rows to load-20261221-230429.csv, now 416 bytes
sto_tidy[482694]: Wrote 2 rows to load-20261221-230429.csv, now 468 bytes
```

The app goes on with the same file, and the 14 rows it made while the card was away are in it.

## How the code works

The app is [`app/main.c`](app/main.c). It is C. The disk part, from `on_released()` to `watch_disk()`, is the same as in lesson 1. Four parts are new.

### 1. Collect in memory

```c
g_queue_push_tail(app->rows, g_strdup_printf("%s,%.2f\n", time, load));
if (app->rows->length > MAX_WAITING_ROWS) {
    g_free(g_queue_pop_head(app->rows));
    app->lost++;
}
```

`GQueue` is GLib's list with two ends: new rows go in at the tail, and the oldest one is at the head. Memory is small too, so the queue has a limit of 1000 rows. When it is full, the oldest row goes, and the app counts it, to say so in the log later.

Writing in batches is also kinder to the disk. An SD card wears out from many small writes more than from a few larger ones.

> [!NOTE]
> Rows in memory are lost if the device loses its power. `WriteEverySeconds` is how much you accept to lose.

### 2. Can we write now?

`why_wait()` returns the reason not to write, or `NULL`. After the statuses from lesson 1 it looks at the free space:

```c
struct statvfs info;
if (statvfs(app->folder, &info) != 0) {
    return "the free space is unknown";
}
if ((gint64)info.f_bavail * (gint64)info.f_frsize < app->min_free) {
    return "less than MinFreeMB is free";
}
```

`statvfs()` is the standard C function for this. It counts in blocks: `f_bavail` is how many are free, and `f_frsize` is the size of one. `gint64` is a 64-bit number, which has room for the size of any disk.

`write_rows()` logs the reason only when it changes. A disk that is away for a day would otherwise fill the log.

### 3. All or nothing

`append()` writes the text as in lesson 1. When that fails halfway, half a row may be in the file. So it remembers the size from before, and cuts the file back:

```c
if (truncate(path, before.st_size) != 0) {
```

It closes the file first: `fclose()` may still write what is left in the buffer, and that would put half a row back. And if the app can't find out the size from before, it doesn't write at all.

The rows leave the queue only after the write went well. If it didn't, they are written next time.

### 4. Rotate

```c
delete_oldest(app);
if (size >= app->max_file) {
    g_clear_pointer(&app->file, g_free);  // the next write starts a new one
}
```

A new file gets the time in its name, such as `load-20261221-224935.csv`. With the year first, sorting by name is sorting by age. The time is UTC: local time jumps back an hour in autumn, and then a newer file would sort before an older one.

`delete_oldest()` adds up the sizes of the app's files, and deletes from the oldest on until they fit. It never deletes the file the app just wrote to. `list_our_files()` only finds normal files with exactly such a name: `load-`, eight digits, `-`, six digits, `.csv`. So a file you put there yourself, such as `load-notes.csv`, is safe.

The total can go over `MaxTotalKB` for a moment, by one write: the app checks after writing. Make `MaxTotalKB` much larger than what one write adds.

> [!NOTE]
> The names are only as good as the camera's clock. When someone sets it back, new files sort before older ones, and the app deletes in the wrong order until the old names are gone. It still stays within `MaxTotalKB`, and never deletes the file it is writing to. Let the camera get its time from a time server (NTP), so this stays rare.

## Try it yourself

1. **Delete by age.** Add a setting `MaxDays`, and delete files that are older, also when there is space left. The time is in the name, and `g_stat()` gives `st_mtime`.
2. **Make space.** When the disk is full, `why_wait()` only waits. Delete the oldest of our own files then, but never the newest.
3. **A file per day.** Start a new file at midnight UTC instead of at a size.
4. **Tell someone.** Send an event when rows start to wait, as in [Foundations lesson 3](https://axis.mohome.net/Axis_ACAP_Tutorials/03-events/), so a rule can send an email.

## Build it with AI

An AI assistant can explain this app, change it, and help when something breaks. [Foundations lesson 6](https://axis.mohome.net/Axis_ACAP_Tutorials/06-ai/) shows how. Try the *Change it* exercise below yourself first, then with the assistant, and compare.

**Understand it.** In **Ask** mode:

```text
In lessons/02-keep-tidy/app/main.c, what happens to a row from the moment it is made until it is deleted? Name the functions involved, and every place where a row can be lost.
```

**Change it.** This is exercise 1 from *Try it yourself*. In **Agent** mode:

```text
In lessons/02-keep-tidy, add a setting MaxDays (default 30, 0 = off) and delete this app's files that are older than that, except the newest file. Then build the lesson with ./build.sh and fix any errors.
```

**Check its work** before you keep it:

- `MaxDays` is in `manifest.json`, is read in `apply_settings()`, and is in the list of settings the app watches.
- It deletes through `list_our_files()`, so it can't touch other files, and it never deletes `app->file`, the one the app writes to.
- `0` turns it off, and doesn't delete everything.

**When it goes wrong**, paste the exact lines, not a description of them:

```text
The app deletes the wrong files. Here are its settings and its log:
<paste the log lines>
```

> [!NOTE]
> **What we saw.** Claude's change built and worked without a fix from us. It takes a file's age from its last write (`st_mtime`), not from the time in its name, and it added `MaxDays` to the `Settings:` line in the log. To see it without waiting for days, we built the app once more with a "day" of one minute and small files. With `MaxDays` set to 1, our camera deleted each file a little more than a minute after its last row, and never the one the app was writing to. With 0, it deleted nothing. A new `MaxDays` works from the next write, not at once.

## If something goes wrong

<details>
<summary><code>Keeping rows in memory: ...</code></summary>

The rest of the line says why. The app looks again at every write, and tries a failed setup again after 30 seconds, so it goes on by itself. If it says `less than MinFreeMB is free`, compare `MinFreeMB` with the disk's `freesize`, in kB, in the answer of `disks/list.cgi?diskid=all`.

</details>

<details>
<summary><code>... older rows were lost: too many waited</code></summary>

The disk was away for longer than 1000 rows. Make a row less often, or raise `MAX_WAITING_ROWS` in `main.c`: a row takes about 26 bytes, plus some for the queue.

</details>

<details>
<summary>The files are gone after a restart</summary>

`KeepFiles` is `no`: the app deletes its files each time it stops.

</details>

<details>
<summary><code>MaxFileKB</code> is lower in the log than in the settings</summary>

It was more than half of `MaxTotalKB`. Then two files don't fit, and there would never be an old one to delete, so the app uses half. Make `MaxTotalKB` at least a few times `MaxFileKB`.

</details>

## Next

The disk also holds something you didn't write: the camera's recordings. [Lesson 3](../03-recordings/README.md) finds them, and saves a clip.
