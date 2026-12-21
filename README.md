# ACAP Tutorials: Storage and recordings

[![Build](https://github.com/Mo3he/Axis_ACAP_Tutorial_Storage/actions/workflows/build.yml/badge.svg)](https://github.com/Mo3he/Axis_ACAP_Tutorial_Storage/actions/workflows/build.yml)
[![License](https://img.shields.io/github/license/Mo3he/Axis_ACAP_Tutorial_Storage?style=flat)](LICENSE)
[![Super-Linter](https://github.com/Mo3he/Axis_ACAP_Tutorial_Storage/actions/workflows/super-linter.yml/badge.svg)](https://github.com/Mo3he/Axis_ACAP_Tutorial_Storage/actions/workflows/super-linter.yml)
[![Sponsor](https://img.shields.io/badge/Sponsor%20My%20Work-EA4AAA?style=flat&logo=github&logoColor=white)](https://github.com/sponsors/Mo3he)
[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20A%20Coffee-FFDD00?style=flat&logo=buy-me-a-coffee&logoColor=black)](https://www.buymeacoffee.com/mo3he)

Hands-on tutorials for the SD card, network share and recordings of Axis devices with [ACAP](https://developer.axis.com/acap/): write files that survive a restart, keep them within limits, and find and export what the camera recorded. Every lesson is a small app in C.

**[Read the tutorials](https://axis.mohome.net/Axis_ACAP_Tutorial_Storage/)**

-----
> **Disclaimer:** Independent, community-developed tutorials. Not an official
> Axis product and not affiliated with, endorsed by, or supported by Axis
> Communications AB. Use at your own risk.

## Overview

This is the Storage and recordings track of the [ACAP tutorials](https://github.com/Mo3he/Axis_ACAP_Tutorials). Do the Foundations lessons there first: this track uses the same setup, `build.sh`, `cam.sh` and `camera.env`.

| Lesson | You learn to |
| --- | --- |
| [1. Write files to the SD card or network share](lessons/01-write-files/README.md) | Use the Edge Storage API: follow a disk's status, get a folder on it, and let go of it in time |
| [2. Keep the disk tidy](lessons/02-keep-tidy/README.md) | Write in batches, start new files, delete the oldest, and keep rows in memory while the disk is full or away |
| [3. Find and export recordings](lessons/03-recordings/README.md) | List the camera's own recordings with VAPIX from inside the app, and save a clip of the newest one |

## Compatibility

| | |
| --- | --- |
| AXIS OS | 11.11 up to 13. AXIS OS 13 needs [Developer Mode](https://axis.mohome.net/Axis_ACAP_Tutorials/00-setup/) for apps you build yourself. |
| Devices | Any Axis device with an SD card slot and a card in it, or a network share. Lesson 3 also needs at least one recording. |
| Architectures | `aarch64` (default) and `armv7hf` (`ARCH=armv7hf ./build.sh`). |
| Your computer | Windows 10/11 (WSL 2), Linux, macOS (Intel and Apple silicon), with Docker or Podman |

Tested on AXIS OS 11.11, 12.11 and 13.

## Installation

Set up your computer and camera with [Foundations lesson 0](https://axis.mohome.net/Axis_ACAP_Tutorials/00-setup/), then build any lesson:

```sh
cd ~/acap
git clone https://github.com/Mo3he/Axis_ACAP_Tutorial_Storage.git
cd Axis_ACAP_Tutorial_Storage/lessons/01-write-files
./build.sh
cam.sh install build/Storage_1_Files_1_0_0_aarch64.eap
cam.sh start sto_files
```

### With an AI assistant

The repository is set up for VS Code and AI coding assistants such as GitHub Copilot: [`AGENTS.md`](AGENTS.md) tells an assistant how the lessons build and run, `tools/sdk-headers.sh` copies the SDK's header files into `.sdk/` for code completion, and `.vscode/` has tasks to build, install and read the log. Every lesson has a *Build it with AI* section. [Foundations lesson 6](https://axis.mohome.net/Axis_ACAP_Tutorials/06-ai/) explains it all; run `tools/sdk-headers.sh` once in this repository too.

## Configuration

Each lesson app is configured through its settings in the camera's web interface (**Apps -> (app) -> Settings**) or with `cam.sh set`: which disk to use, how often to write, and how much space to take. The lesson pages describe every setting. The tools read the same environment variables as in the [Foundations repository](https://github.com/Mo3he/Axis_ACAP_Tutorials#configuration).

## Ports & security

- The apps open **no network ports**.
- The apps write only in the folder the camera makes for them on the disk, and only delete files they made themselves. They never format a disk, and never change or delete a recording.
- Files on an SD card can be read by anyone who takes the card out, unless the disk is encrypted. Don't store secrets there.
- Removing an app does **not** remove its files from the disk. Set `KeepFiles` to `no` first, and the app deletes them when it stops.
- Lesson 3 calls the camera's own VAPIX API on `127.0.0.12`, an address only apps on the camera can reach, with a service account the camera creates for the app at every start. The account's password is kept in memory only, never in a file or a log.
- Lesson 3 exports video. Follow the rules for recorded video that apply where you are.
- All apps run as the camera's unprivileged app user, never as root.

## How it works

```text
Axis_ACAP_Tutorial_Storage/
├── build-all.sh          maintainers: build every lesson into ./out (releases, CI)
├── lessons/NN-name/      one self-contained app per lesson
│   ├── README.md         the lesson text (also rendered on the website)
│   ├── build.sh          builds this lesson into ./build (identical in every lesson)
│   ├── Dockerfile        builds the app in the ACAP Native SDK image
│   └── app/              manifest.json, LICENSE, Makefile, C code
├── tools/
│   ├── cam.sh            install, start, stop, logs and settings over VAPIX
│   ├── devtest.sh        installs every lesson on real cameras and checks it starts
│   └── build-site.mjs    builds the website in docs/ from the lesson READMEs
├── site/                 website config, start page and styles
└── docs/                 the generated website (served at axis.mohome.net)
```

## Build from source

```sh
lessons/02-keep-tidy/build.sh             # one lesson, into lessons/02-keep-tidy/build
./build-all.sh                               # every lesson, both architectures, into ./out
RUNTIME=podman ./build-all.sh                # force Podman
```

### Website

```sh
npm ci
npm run site
```

Commit the regenerated `docs/` together with the change.

### Releases

```sh
VENDOR='<maintainer vendor>' VENDOR_ID=<maintainer vendorId> ./build-all.sh
tools/devtest.sh out 'user:password@camera1'
```

The packages and `out/device-tests.json` go on a draft GitHub release, which the maintainer's signing tools sign and publish. See [CONTRIBUTING.md](CONTRIBUTING.md) to add a lesson.

## Links

- Tutorials website: <https://axis.mohome.net/Axis_ACAP_Tutorial_Storage/>
- Foundations: <https://axis.mohome.net/Axis_ACAP_Tutorials/>
- ACAP documentation: <https://developer.axis.com/acap/>
- Edge storage API (VAPIX): <https://developer.axis.com/vapix/network-video/edge-storage-api/>
- ACAP Native SDK examples: <https://github.com/AxisCommunications/acap-native-sdk-examples>
- More Axis projects: <https://axis.mohome.net/>
- Axis Communications: <https://www.axis.com/>

## License

The code and text in this repository are licensed under BSD 3-Clause (see [LICENSE](LICENSE)). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
