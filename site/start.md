---
title: Storage and recordings
---

## What you'll build

Three small apps for the disks of an Axis device, an SD card or a network share:

1. **Write files.** The app gets its own folder on the disk, adds a line to a file now and then, and lets go of the disk in time when someone unmounts it.
2. **Keep the disk tidy.** The app writes in batches, starts new files, deletes its oldest ones, and keeps its rows in memory while the disk is full or away.
3. **Find and export recordings.** The app asks the camera for its own recordings with VAPIX, and saves the end of the newest one as a clip.

## Before you start

Do [Foundations lessons](https://axis.mohome.net/Axis_ACAP_Tutorials/) 0 to 3 first (lesson 5, debugging, and lesson 6, coding with an AI assistant, are recommended too). This track uses the same computer setup, `build.sh`, `cam.sh` and `camera.env`, and builds on settings.

You need an Axis device with AXIS OS 11.11 up to 13 and a disk: an SD card in its slot, or a network share (NAS) added on the device's web page. Lesson 3 also needs at least one recording on that disk. If your camera only accepts HTTPS, as new AXIS OS 13 cameras do, use `https://` and `-k` in the `curl` commands, as [Foundations lesson 0](https://axis.mohome.net/Axis_ACAP_Tutorials/00-setup/) explains.

Is the disk ready? Ask the device:

```sh
curl -s --anyauth -u "$CAM_USER:$CAM_PASS" "http://$CAM/axis-cgi/disks/list.cgi?diskid=all"
```

Look for `status="OK"` next to `diskid="SD_DISK"` or `diskid="NetworkShare"`.

> [!WARNING]
> Formatting a disk deletes everything on it, also the recordings. These lessons never need it. If your card is new and the device asks for it, check first that nothing on the card is needed.

## Where can an app keep things?

| | Settings | The app's `localdata` folder | SD card or network share |
| --- | --- | --- | --- |
| For | A few short values | Small files the app needs itself | Logs, measurements, pictures, clips |
| Size | Bytes | Kilobytes to a few megabytes | As much as you allow |
| Writing often | No | No: it's the device's own flash memory, which wears out | Yes, in batches |
| Always there | Yes | Yes | No: it can be missing, full or read-only |

The last row is why this track exists. Axis explains the wear in [Persistent storage](https://developer.axis.com/acap/reference/resource-management/persistent-storage/).
