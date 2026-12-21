# Exercise: 01-write-files

This is the lesson's app with 5 pieces taken out. Fill in each TODO, then build and install it as in the lesson. The [lesson](../README.md#build-it-yourself) explains each step; the finished code is in [../app](../app).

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

To compare your files with the lesson's, run `./check.sh` in this folder. It shows only the lines that differ.

This folder is generated from the lesson by `tools/exercises.mjs`; change the lesson and `exercise.json`, not these files.
