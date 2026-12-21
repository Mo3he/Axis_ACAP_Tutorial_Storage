# Contributing

Corrections, clearer explanations and new lessons for the Storage and recordings track are all welcome. Lessons that apply to every ACAP belong in the [Foundations repository](https://github.com/Mo3he/Axis_ACAP_Tutorials) instead. If a step didn't work for you, an issue with your camera model, AXIS OS version, operating system and runtime (Docker or Podman) helps the most.

## Lesson layout

Every lesson is a folder under `lessons/` named `NN-short-name`:

```text
lessons/04-example/
├── README.md     the lesson text, with front matter (title, summary, time, needs, code)
├── build.sh      copied unchanged from another lesson
├── Dockerfile    builds the app from this folder (see an existing lesson)
├── app/          manifest.json, LICENSE, Makefile, C code
└── images/       WebP images only
```

Every lesson must build from its own folder, so it can be copied out as a starting point. `build-all.sh` fails if a lesson's `build.sh` differs from the others.

Each README follows the same sections, in this order: *What you'll learn*, *The idea*, *Build, install and run*, *What you should see*, *How the code works*, *Try it yourself*, *Build it with AI*, *If something goes wrong*, *Axis's examples* (links to Axis's own example code for the same API, where there is one), *Next*. Show real log output from a camera, not invented output.

*Build it with AI* has three prompts for an AI assistant (understand, change, and when it goes wrong) and what to check in the result. Test the *change* prompt for real: run it with GitHub Copilot in agent mode in a fresh copy of the repository, build the result, run it on a camera, and write down what you saw, including the assistant's mistakes. The *change* prompt names the lesson folder and ends with "Then build the lesson with ./build.sh and fix any errors."

`AGENTS.md` tells AI assistants how this repository works. The Foundations repository has the shared part; keep the track repositories' copies in step with it. `.vscode/` and `tools/sdk-headers.sh` are the same in every repository.

## Writing style

- Short sentences, active voice, second person ("you").
- American spelling, sentence-case headings, no em dashes.
- `AXIS OS` for the operating system, `->` for menu paths (**System -> Events**).
- Every code block has a language. Explain each new API the first time it appears.
- Callouts use GitHub syntax (`> [!NOTE]`, `> [!TIP]`, `> [!WARNING]`, `> [!IMPORTANT]`).
- OS or runtime specific steps go in tabs: `<!-- tabs:os -->`, then a `### Windows` / `### macOS` / `### Linux` heading per tab, then `<!-- /tabs -->`.
- Folder layouts use a fenced block with the language `tree`: the usual box-drawing tree, four characters per level, names ending in `/` are folders, and a description after two or more spaces. Start a description with `(built)` for output the build creates. The site draws it with icons; GitHub shows the text.
- Diagrams, including who-talks-to-whom flows, are SVG boxes and arrows (see *Images*), never sequence charts.
- When a lesson uses a helper script (`build.sh`, `cam.sh`, `train.sh`), explain what it does and how, and show the commands to do the same without it.

## App conventions

- `appName` is `sto_<name>` in this repository; `friendlyName` is `Storage <lesson> <Name>` and uses letters, digits, spaces, `-` and `_` only (a colon or a slash breaks the package file name).
- Manifest schema `2.0.0`, non-root (no `user` field), `compatibleOsVersions` from `11.11` to `13`.
- Placeholder vendor details (`"vendor": "Your name"`, `"vendorId": "0000000000"`, `"vendorUrl": "https://example.com"`). `build.sh` replaces them from `VENDOR` and `VENDOR_ID`; the CI build takes those from the repository variables `ACAP_VENDOR` and `ACAP_VENDOR_ID`, so its release drafts can be signed.
- Apps never listen on a network interface.
- Compile with `-Wall -Wextra -Werror`, and log every failure with the reason.
- Write only in the folder from `ax_storage_get_path()`, and delete only files the app made. Never format a disk, and never change or delete a recording.
- Stop using a disk as soon as it is exiting, and release it. Release it when the app stops.
- Every app has a `KeepFiles` setting: `no` deletes its files when it stops.
- VAPIX calls go to `127.0.0.12` with the app's own service account from D-Bus, never with a password from a setting or a file. List the D-Bus method under `resources.dbus.requiredMethods`.

## Images

Diagrams are drawn as SVG (`images/name.svg`) and linked in the Markdown as `images/name.webp`: the site embeds the SVG so it follows the light and dark theme, and `npm run site` renders the WebP copy that GitHub shows. All other images are **WebP only**, cropped to what matters, and never show people, a private space or anything private, such as serial numbers. Live video is fine when it shows no private space, or when the picture is simulated or black. Screenshots of web pages are taken with Playwright and written as WebP directly.

## Exercises

A lesson can have a fill-in-the-TODO exercise. List the pieces to take out of the lesson's files in `lessons/NN-name/exercise.json` (see the comment at the top of `tools/exercises.mjs`). `npm run site` then makes `exercise/`, a copy of the lesson with a `TODO` comment in place of each piece, and writes the step list into the lesson's *Build it yourself* section, between the `exercise-steps` markers. Don't edit `exercise/` by hand: change the lesson or `exercise.json`. CI fails if `exercise/` doesn't match.

## Before you open a pull request

```sh
./build-all.sh        # every lesson builds, both architectures
npm run site          # regenerate docs/ and commit it with your change
```

Install and run the lessons you changed on a camera with an SD card, check its log, and update `CHANGELOG.md`. `tools/devtest.sh` runs every lesson on real cameras and checks its log.

## Adding a track

Tracks are listed in the [Foundations repository](https://github.com/Mo3he/Axis_ACAP_Tutorials/blob/main/CONTRIBUTING.md#adding-a-track).
