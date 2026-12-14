# File Comet

A fast, keyboard-friendly file manager for Windows, written in C.

![File Comet: two panes with tabs, Git status and thumbnails](docs/screenshot.png)

File Comet is an independent project, written from scratch. It is inspired by File Pilot (its
speed, its multi-pane layout, its keyboard-first feel) but is not affiliated with its authors.

## Features

- **Panes and tabs**: split the window right or down as many times as you like, with tabs in
  each pane. Details, list, columns, cascade and icon views.
- **Large folders stay fluid**: folders with hundreds of thousands of entries open, sort and
  scroll without freezing; folder sizes are computed in the background.
- **Search**: instant filter, recursive search backed by a name index, and search inside file
  contents (plain text, PDF, Office documents, e-mails).
- **Preview**: images (including animated), video, audio, PDF, text and archives, in a side
  inspector or a quick-look window.
- **Archives**: browse ZIP, 7z and TAR as folders; create and extract ZIP and TAR.
- **File operations**: own copy engine with progress, conflicts and undo; drag and drop with
  Explorer and other applications; batch rename; folder comparison.
- **Organize**: bookmarks, colored tags, recent folders, Git status of files.
- **Keyboard**: command palette, "Go To" popup, and every shortcut can be remapped.
- **Network and devices**: SMB shares (with sign-in), phones and cameras over MTP.
- **31 languages**, six color themes, high-DPI and per-monitor scaling.
- **Portable**: settings live in one JSON file next to the executable.

## Download

Get the latest `FileComet-x.y.z-win64.zip` from the
[Releases](https://github.com/Jocker133/file-comet/releases) page, extract it anywhere and run
`FileComet.exe`. There is no installer. Run it from the extracted folder rather than from inside
the zip: Windows would start it from a temporary folder, where some antivirus programs hold back
unknown executables.

The executable is **not code-signed**, so on first launch Windows SmartScreen shows a
"Windows protected your PC" warning. Click **More info**, then **Run anyway**. Some antivirus
programs may also flag an unsigned executable they have not seen before. If you prefer, you can
build it yourself from source (see below).

## Requirements

- Windows 10 or 11, 64-bit.
- To build: Visual Studio 2022 or the free *Build Tools for Visual Studio*, with the
  **Desktop development with C++** workload (MSVC and the Windows SDK).

There are no other dependencies: no package manager, no third-party libraries.

## Build and run

From a regular command prompt in the repository folder (the scripts set up the compiler
environment themselves):

```bat
build.bat
build\FileComet.exe
```

| Script            | What it does                                                        |
|-------------------|---------------------------------------------------------------------|
| `build.bat`       | Optimized build: `build\FileComet.exe`                              |
| `build.bat debug` | Unoptimized build, for step-by-step debugging                       |
| `build-gl.bat`    | Same app on the OpenGL renderer: `build\FileComet-gl.exe`           |
| `test.bat`        | Unit tests (`build\fc_tests.exe`)                                   |
| `fuzz.bat`        | Unit tests plus a fuzzer, under AddressSanitizer                    |
| `soak.bat`        | Long fuzzing run with rotating seeds                                |
| `ubsan.bat`       | UndefinedBehaviorSanitizer build (needs clang-cl from Visual Studio) |

Command line:

```bat
FileComet.exe [folder] [--new-tab | --same-tab | --new-window]
```

If File Comet is already running, a folder passed on the command line opens in a tab of the
existing window; `--new-window` asks for a separate window instead.

Settings are stored in `FileComet-UserData.json` next to the executable, or in
`%APPDATA%\FileComet\` when that folder is not writable.

## How it works

Three ideas explain most of the code:

1. **Immediate-mode UI.** No widget objects persist between frames. Each frame rebuilds the
   whole interface from the current state, hit-tests the mouse while doing so, and records the
   actions to run. Nothing can drift out of sync.
2. **Arenas instead of scattered allocations.** Everything a frame produces is allocated in an
   arena that is reset at the next frame: no fragmentation, no leaks.
3. **Batched GPU rendering.** Rectangles and text glyphs are the same primitive, collected
   into one array and drawn in a handful of calls with Direct3D 11 (OpenGL in the alternate
   build). Text is rasterized with DirectWrite into a glyph atlas.

Slow work (listing a huge folder, computing sizes, searching) runs on worker threads, which
wake the window when results are ready; the interface itself never waits on the disk.

### Source layout

| Path      | Contents                                                                         |
|-----------|----------------------------------------------------------------------------------|
| `main.c`  | Window, message loop, the per-frame pipeline and the main view                    |
| `core/`   | Small portable building blocks: JSON, string lists, thread pool, hashing, fuzzy matching |
| `ui/`     | UI toolkit: arenas, Direct3D 11 and OpenGL renderers, DirectWrite text, widgets, themes |
| `render/` | File icons and thumbnails                                                        |
| `fs/`     | File system: fast directory listing, change watcher, copy engine, search and indexing, archive formats, network shares, MTP devices, Git status |
| `app/`    | Features: panes, tabs, menus, command palette, options, inspector and preview, tags, bookmarks, batch rename, folder comparison, undo, translations, settings |
| `tests/`  | Unit tests and fuzzer                                                            |
| `tools/`  | Build helpers (icon generator)                                                   |

[ARCHITECTURE.md](ARCHITECTURE.md) goes into detail: the life of a frame, how drawing works,
and how each module fits in.

## Testing

The project has no test framework dependency; tests live in a separate executable so the app
itself stays small.

- **Unit tests** (`test.bat`): several thousand checks on the parts that can be tested without a
  window: sorting, path handling, search matching, JSON settings (including corrupted files),
  text editing, layout.
- **Fuzzer** (`fuzz.bat`): random inputs against the same pure functions, checking invariants
  rather than fixed answers, under AddressSanitizer. Every run is driven by a seed, so any
  failure can be replayed exactly.
- **Long runs** (`soak.bat`) with rotating seeds, and an **UndefinedBehaviorSanitizer** build
  (`ubsan.bat`).

## How it was made

File Comet is built with AI assistance. Most of the code was written by Claude (Anthropic) as a
coding assistant. I decide what to build and how it should behave, then test and refine the
result. Commits made this way carry a `Co-Authored-By: Claude` line.

## Status

File Comet is a personal project under active development. It runs on Windows only for now;
the platform-specific parts are being kept apart from the rest so that a Linux port stays
possible. `main.c` is still large; parts of it are moved into their own modules as features are
touched.

## License

File Comet is released under the [MIT License](LICENSE).
