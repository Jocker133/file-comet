# File Comet — Architecture

> Living document. It grows as we split `main.c` into modules. Goal: after reading
> this, you should understand **how the app actually works** — what happens when you
> click, how the screen is drawn — before diving into the code.

File Comet is a Windows file explorer written in **C11** (plus `font.cpp` in C++ only
for DirectWrite), with **no external dependencies**: everything goes through the Win32
API, OpenGL, and hand-written code. Inspired by modern native file managers.

---

## 1. The three ideas that explain everything else

If you remember only three things:

### a) Immediate-mode UI (no persistent widgets)
There is **no button / list / panel object** that lives between frames. **Every
frame**, the entire UI is **rebuilt from scratch** from the current state (which
folder, which selection, where the mouse is…). A "button" is just a rectangle we
redraw and re-test every frame. The fundamental consequence: hover, selection, opening
a menu… are **recomputed every frame** from the current mouse position. There is
nothing to "sync", nothing that can drift out of sync.

### b) Arenas (bump allocators) instead of scattered `malloc`
An **arena** is a big memory block where you allocate by pushing a cursor
(`arena_push`) and free everything at once by resetting the cursor (`arena_reset`).
`g_frame_arena` is **reset every frame**: everything the immediate-mode UI produces
(the `Box` tree, the shapes to draw) is allocated there, then thrown away next frame.
Zero fragmentation, zero leaks, near-free allocation. (See `arena.c`.)
An arena never clears memory: in TEST builds (`-DARENA_POISON`, set by test.bat, fuzz.bat
and ubsan.bat) every block from `arena_push` is filled with 0xCD and everything released by
`arena_reset` / `arena_pop_to` with 0xDD, so a forgotten field or a read after reset shows up
instead of working by luck. No cost in the shipped build.

**Heap allocations (the rule).** Long-lived or variable-size data (listings handed between
threads, archive buffers, copy plans...) lives on the heap. Two cases:
- **The failure can be handled** — an operation that can give up (open an archive, extract a
  file, copy a batch, read a PDF): plain `malloc` / `calloc` / `realloc` / `_strdup`, and the
  result is **tested** where it is used; the operation fails cleanly (error shown, nothing half
  done). This is most of the code.
- **The failure cannot be handled** — there is no sensible way to continue without the block:
  `xmalloc` / `xcalloc` / `xrealloc` / `xstrdup` (ui/arena.c), which never return NULL: a
  refused allocation writes a crash report and ends the process, instead of a NULL dereference
  somewhere later.
- **A list of strings born and freed together** (paths of a batch, dropped files, clipboard
  content): `StrList` (core/strlist.c) — strings bump-allocated in heap blocks, one
  `strlist_free`, no per-string `_strdup` or free loop. An add refused returns 0 (the operation
  can give up); `strlist_add_all` adds a whole batch or nothing, for lists that only make sense
  whole (a selection to delete, drag or cut). Not an `Arena`: those stop the process on failure
  and have a fixed reservation, while a user selection has no predictable size.
An untested plain allocation is a bug either way. Audit of 2026-11-28: 476 plain allocations,
all tested or handled but three (copy engine conflict names, device path lists, virtual-file
drop bookkeeping), fixed. `realloc` is always assigned to a temporary first.

### c) Batched GPU rendering: (almost) a single draw call
We don't draw element by element. We **accumulate all the frame's shapes** (rounded
rectangles, text glyphs) into an array, then send them to the GPU in **one
`glDrawArraysInstanced`** per "band" (see §3). A rectangle and a glyph are the same
primitive to the shader: an instanced quad with a color and, for text, coordinates
into a glyph **atlas**. (See `renderer.c`.)

---

## 2. The heartbeat: the life of one frame

Everything revolves around **`render_frame()`** (section `§ render_frame & main` in
`main.c`). One frame is:

```
1. INPUT       window_proc() has already drained the Win32 messages (mouse, keyboard)
               and set global flags: g_mouse_x/y, g_click, g_dblclick, g_rclick, etc.
               It also set g_dirty = 1 (a redraw is needed).

2. BUILD       render_frame() calls build_frame_ui(), which REBUILDS the whole UI into
               g_frame_arena:
                 - places the Boxes (sidebar, panes, bars…),
                 - for each interactive element, does the HIT-TESTING right away
                   (is the mouse over it? was it clicked?) and, if so, records a
                   deferred "request" (g_nav_path, g_bm_confirm, g_rename_start…),
                 - emits the SHAPES to draw (rectangles, glyphs) into the arenas.

3. ACTIONS     render_frame() processes the requests recorded during BUILD:
               navigation, opening a menu, renaming, file operations… These actions
               mutate STATE (the current folder, the selection, …) or kick off
               background work (a folder scan).

4. RENDER      The accumulated shapes are sent to the GPU, band by band (§3), and the
               image is presented (SwapBuffers).

5. RESET       g_click, g_dblclick, g_rclick reset to 0 (they only hold for THIS
               frame). g_frame_arena will be reset at the start of the next frame.
```

Key point: **the click is "consumed" during BUILD** (step 2) and the matching action
is played in step 3, *within the same frame*. No event queue, no callbacks: the mouse
state is just a flag read while the UI is rebuilt.

Long work (scanning a folder of thousands of files, computing sizes, recursive search)
is **not** done in the frame: it is offloaded to threads (Windows thread pool), which
wake the UI via a `WM_APP` message when the result is ready. The frame stays smooth
(capped at 60 FPS).

---

## 3. How drawing works (the render "bands")

Text uses **two fonts** (hence two glyph atlases): `g_font` (Segoe UI 14, main UI) and
`g_menu_font` (Segoe UI 12, crisp, for the menu / list / sidebar). Since one batch can
only read a single atlas, we draw in **bands**, in this order:

```
[0 .. g_overlay_start)   main UI (rectangles + 14px text)        -> g_font atlas
g_small_arena            LIST text in the small font             -> g_menu_font atlas
[menu]                   context menu (12px)                     -> g_menu_font atlas
[after the menu]         popups (14px)                           -> g_font atlas
```

Each band = one (or two) `glDrawArraysInstanced`. `g_overlay_start` marks where the
overlays (menu + popups) begin, so the "small font" pass can be slotted in at the
right place. That's why, in the code, you'll see shapes pushed sometimes into
`g_frame_arena`, sometimes into `g_small_arena`: it's the choice of band/atlas.

> ⚠️ **Band counting rule.** The main band's `count` must equal the number of Shapes
> actually pushed into `g_frame_arena` — *never* add the return value of a
> `font_emit_text(&g_small_arena, …)` call to it. The small band is measured separately
> (`g_small_arena.pos / sizeof(Shape)`). Overcounting makes the renderer read past the end
> of the frame-arena shape array: stale shapes from earlier frames get drawn (ghosting),
> and once the read crosses into uncommitted arena pages it's an access violation. This
> exact bug shipped in the first Inspector build.

A **Box** (see `ui.h`) is a node of a *per-frame* layout tree: it has a size, a color,
a stacking axis, and computes its position. `build_frame_ui` builds that tree, then
`ui_emit_shapes` walks it and emits one `Shape` per colored Box. Text is emitted glyph
by glyph (`font_emit_text`) directly as textured shapes.

### DPI awareness (per-monitor v2)

The app declares **PerMonitorV2** in `app.manifest`, so Windows hands it *real physical
pixels* instead of bitmap-stretching the window (which would blur everything on 125/150/200 %
displays). One global, `g_dpi_scale` (`ui_state.h`, defined in `main.c`), carries the current
monitor's scale (1.0 = 96 DPI). Two mechanisms apply it:

- **Layout constants are macros**: `#define LEAF_TAB_H (32.0f * g_dpi_scale)` etc. (in
  `app.h`, `menu.h`, `tree.h`, `tfpop.h` and `main.c`), so every use site scales without
  being touched. The font sizes are *design sizes* (`FONT_MAIN_PX` 14 / `FONT_MENU_PX` 12),
  rasterized at `design * g_dpi_scale` — text is re-rendered crisp, never stretched.
- **`WM_DPICHANGED`** (window moved to a monitor with a different DPI): update `g_dpi_scale`,
  call `dpi_rebuild_fonts()` (destroys and re-creates both fonts via `font_shutdown` at the
  new pixel size, recomputes `ROW_H`), and adopt the window rectangle Windows suggests.

Small icons stay sharp for free: `icons.c` sizes its atlas cells from
`GetSystemMetrics(SM_CXSMICON)`, which Windows already scales for a per-monitor-aware
process, and `view_icon_sz()` multiplies by `g_dpi_scale` so the on-screen size matches the
native cell 1:1. Known limit: small hard-coded paddings (4–12 px) inside the big render
functions are not yet scaled — at 150 %+ the UI is slightly denser than designed.

### The GPU backend: Direct3D 11 (2026-06-10)

The renderer was ported from OpenGL to **Direct3D 11** (`ui/renderer_d3d11.cpp`). The
boundary is `renderer.h`: Shapes, opaque texture handles, and the lifecycle
(`renderer_create/begin/present/resize/destroy`). Nothing above that header knows which API
runs — `font.cpp`, `icons.c` and `main.c` only call the renderer API. The old GL backend is
kept (compilable) in `ui/renderer_gl.c` + `gl_loader.c/h`, excluded from `build.bat`;
swapping the two files in the compile line switches back.

Why D3D11: first-class Windows drivers (fewer iGPU quirks), the **WARP** software rasterizer
as a built-in fallback (the app runs with no GPU driver at all — VM, Remote Desktop), DXGI
**flip-model** presentation (vsync = `Present(1, 0)`, low latency, clean window resize via
`ResizeBuffers` on `WM_SIZE`), and a far better debug story. HLSL is compiled at startup with
`D3DCompile`; the pipeline mirrors the GL one (input layout ≈ VAO, `Map(DISCARD)` ≈ buffer
orphaning, `UpdateSubresource` ≈ `glTexSubImage2D`).

Two quality features live in the shader:
- **Drop shadows** (`use_texture = 3`): the SDF that draws rounded corners also yields a soft
  exponential-falloff halo; `push_shadow` (ui.c) emits one under menus and popups. The blur
  radius travels in `tex_u0`.
- **Gamma-correct blending** (`#define RENDERER_SRGB 1` in renderer_d3d11.cpp): the render
  target view is `_SRGB`, so alpha blending happens in *linear* space (physically correct
  gradients/AA); theme colors are linearized in the shader (`pow 2.2`), shell icons are read
  through an `_SRGB` texture view. Set the define to 0 to compare against the legacy
  (non-linear) blending — text weight is the thing to judge by eye.

### Text robustness

- **Atlas overflow** (`font.cpp`): when the glyph atlas fills up (e.g. a folder full of unique
  CJK names), it is **flushed** — all glyphs forgotten, repacked on demand; the frame loop
  detects `Font.flushed` and re-renders one clean frame. The atlas is also sized by font size
  (2048² above 20 px — high DPI).
- **Complex-script shaping** (`font.cpp`): Arabic/Hebrew/Indic text cannot be drawn
  per-codepoint (contextual letter forms, ligatures, right-to-left). `font_emit_text` detects
  such codepoints (`needs_shaping`) and routes through **IDWriteTextAnalyzer**: script + bidi
  analysis → uniform runs → UAX#9 visual reordering → `GetGlyphs`/`GetGlyphPlacements` →
  glyphs rasterized *by glyph index*. Each run is split again **by font** with the system font
  fallback (`IDWriteFontFallback::MapCharacters`): Thai goes to Leelawadee UI, Devanagari to
  Nirmala UI, emoji to Segoe UI Emoji; the glyph cache is keyed by (font slot, glyph index),
  and 128 shaped strings are cached (a list measures then draws every name each frame).
  Composed emoji (ZWJ families, skin tones, variation selectors, keycaps, region tags) take the
  shaping path too, so the emoji font assembles them. Advances are rounded one by one, like the
  per-codepoint path: Latin inside a shaped string is drawn pixel for pixel like elsewhere.
  Latin & co. keep the fast per-codepoint path. Known limit: `name_ellide` re-shapes truncated
  prefixes (approximate for RTL).
- **Color emoji** (`font.cpp`): a color font describes an emoji as a stack of layers (COLR),
  each an ordinary glyph with its color (`TranslateColorGlyphRun`). Each layer is rasterized
  in grayscale and composited in software; the result goes into the font atlas, which is
  BGRA (`RTEX_BGRA`, linear, no mips): ordinary glyphs keep their coverage in `.a`. Shape mode
  9 takes its colors from the atlas, the text alpha only fades it.
- **ClearType** (`font_set_cleartype`, Options, off by default): glyphs carry one coverage per
  subpixel (B, G, R in the atlas, display orientation read from the system), shape mode 10.
  Mixing them needs **dual-source blending** (`SV_Target1` / `index = 1`): result = c0 + dst *
  (1 - c1), channel by channel. The renderer picks it per frame, only when a ClearType glyph is
  present: otherwise the usual alpha blend, bit for bit the earlier image. Icons and emoji
  layers always stay grayscale.

### CPU-side clipping

`shape_clip_clamp` (ui.c, unit-tested) culls shapes entirely outside their clip rect and
shrinks partially-visible ones (UVs adjusted pro-rata) at emission time. Rounded rects and
shadows are never shrunk — their SDF needs the original rectangle — and keep relying on the
shader's per-pixel clip test, which remains as the safety net for everything.

---

## 4. Worked example: "I click a bookmark in the sidebar"

Let's follow a click end to end (the kind of scenario this doc wants to make clear).

1. **Windows → `window_proc` (`§ WindowProc`)**: `WM_LBUTTONDOWN` arrives. We set
   `g_mouse_x/y` to the cursor position, `g_click = 1`, and invalidate the window
   (`g_dirty = 1`) to trigger a frame.

2. **`render_frame` → `build_frame_ui` (`§ build_frame_ui`)**: the UI is rebuilt.
   Reaching the sidebar "Bookmarks" section, for **each** bookmark row we compute
   `rhov` (is the mouse over this row?). Since `g_click` is true and we're not over the
   trash icon, we record the request: `g_nav_path = b->path` (the bookmark's path). We
   also draw the row (icon + name). (The bookmark store — `g_bm[]`, `bookmark_find`, …
   — now lives in **`bookmarks.c`**; the sidebar reads it via `bookmarks.h`.)

3. **`render_frame` processes the requests**: it sees `g_nav_path` is non-empty →
   `navigate_to(path)` → `request_scan()` → **`kick_scan`** (`§ Scan & navigation`).
   `kick_scan` does not block: it **submits a scan job** to the thread pool and returns
   (special case: if the path is `::ThisPC`, no disk scan — we switch to the virtual
   drives view).

4. **End of frame**: `g_click` goes back to 0. The screen still shows the old folder
   (the scan is running in the background).

5. **The scan finishes** on a worker thread → it posts `WM_APP` → `window_proc` →
   **`consume_scan_result` → `apply_scan_result`** swaps the old file list for the new
   one, restores sort/scroll, and sets `g_dirty = 1`.

6. **Next frame**: `build_frame_ui` rebuilds the list — now showing the target folder's
   contents. Done.

> Variant — the toolbar "bookmark" button: in `pane_emit` (`§ pane_emit`), if the
> mouse is over the button and `g_click` (or `g_dblclick`), we call
> `bookmark_toggle(pane->dir)`. That adds/removes the entry in `g_bm[]`; next frame the
> sidebar shows/hides the row and the button fills/empties. Again: no manual widget
> update — we just changed state, and the immediate-mode UI reflects that new state on
> the following frame.

---

## 5. Module map

Sources are grouped by concern into folders. The build scripts pass `/I <folder>`, so
`#include "x.h"` keeps working unchanged regardless of where a header lives — the source
code itself has no path prefixes.

```
ui/      the INTERFACE KIT, shared     window skeleton, frame loop, GPU backends,
         with future apps (see below)  fonts, widgets, themes, text fields, IME
core/    pool, prof, json             foundational utilities (File Comet only)
render/  icons, thumbs                File Comet's own GPU atlases
fs/      files, filter, search_match, filesystem & search
         fileops, places, watcher
app/     bookmarks, shellmenu, i18n   app-level services
tests/   tests.c, fuzz.c, test.h      unit tests + fuzzer
(root)   main.c                       the orchestrator (being split)
```

**`ui/` is a unit.** It includes nothing outside itself, and `ui\check.bat` proves it: it
builds a small demo app (`ui/demo/kit_demo.c`) from `ui/` alone, once per GPU backend
(`test.bat` runs it). Other apps embed a **copy** of `ui/` in their own repository, so each
stays buildable on its own; `tools/ui-sync.ps1` propagates it and refuses to overwrite a
copy that was edited in place. The kit is edited **here only**. See `ui/README.md`.

Files that are **already self-contained** (one concept = one file):

| File | Role |
|---|---|
| `arena.c/.h` | Arena (bump) allocator. The memory foundation. |
| `ui.c/.h` | Immediate-mode layout: the `Box` tree, scroll/split helpers (pure, tested). |
| `renderer.c/.h` | Sends `Shape`s to the GPU (instanced quads, atlas). |
| `font.cpp/.h` | Text rasterization via DirectWrite; glyph atlas (BGRA); shaping with font fallback; color emoji; optional ClearType. |
| `files.c/.h` | Folder scan, sorting (NLS sort keys), size/date formatting, paths. |
| `filter.c/.h` | Current-folder filter (delegates to the matcher). |
| `search_match.c/.h` | **Unicode** substring search (case + accent insensitive), ASCII fast path. |
| `utf8.c/.h` | UTF-8 encode/decode/edit (caret, insert/delete). |
| `fileops.c/.h` | Copy/cut/paste/delete (shell clipboard), copy names. Serial worker queue; copies and moves go to `copyeng`, the rest (recycle bin, elevation) to the shell. |
| `copyeng.c/.h` | Own copy/move engine (unit-tested): `CopyFile2` per file, same-volume moves as renames, pause/cancel, progress for the card. All name-conflict questions are asked before copying (replace = old item to the Recycle Bin, two folders merge; keep both; skip); errors skip the item and the copy goes on (list + retry); optional verification re-reads each copy uncached and compares it byte for byte. Hands back to the shell, before touching anything: a folder copied into itself, links/junctions; and an access denied before any write (elevation). |
| `copyui.c/.h` | The engine's conflict card (modal, answered from the worker's question) and failures card (retry). |
| `watcher.c/.h` | Watches the visible folders (auto-refresh). |
| `icons.c/.h` | System (shell) icon atlas; per-file icons. |
| `places.c/.h` | Sidebar shortcuts (known folders, drives). |
| `theme.c/.h` | Color palettes. |
| `i18n.c/.h` | Translations (31 languages; Arabic, Hebrew and Persian as text only, the layout is not mirrored), plural forms (`trn`, up to 6 forms), regional variants detected from the full LANGID (Traditional Chinese, Brazilian Portuguese). |
| `shellmenu.c/.h` | Windows context menu (shell verbs, submenus). |
| `inspector.c/.h` | Preview pane (Space bar): WIC image decoding → preview texture (shape mode 4), procedural transparency checkerboard (mode 5), fit/1:1/fill zoom + % badge, auto/right/bottom placement with draggable divider, and a 2-level info card (basic + full shell property store). Plays animated images and videos (below). |
| `mailtext.c/.h` | Saved mails for the preview (unit-tested, fuzzed): `.eml` (MIME: folded and RFC 2047 headers, nested multipart, quoted-printable/base64, charsets, RFC 2231 file names) and Outlook `.msg` (OLE compound file opened on an in-memory copy, MAPI property streams). Yields sender, recipients, date, subject, attachment list and a text body (an HTML-only body is reduced to its text); the inspector shows it in its text viewer. |
| `animframes.c/.h` | Animated images, pure part (unit-tested): WebP animation container parsing, single-frame WebP rebuild, frame compositing (blend / replace / GIF binary transparency), disposal, rotation. |
| `animimg.c/.h` | Animated GIF / WebP playback: one decoding thread per animation (WIC), always one frame ahead; wakes the UI only if it had to wait. |
| `videoplay.c/.h` | Video playback (Media Foundation `IMFMediaEngine`, frame-server mode): hardware decoding on a private D3D11 device, frame read back at the displayed size; file opened with full sharing (rename/delete stay possible). Also plays audio-only files. |
| `mediacover.c/.h` | Album art of an audio file, asked to the shell (`IShellItemImageFactory`, real thumbnails only) on a background thread. |
| `zipfmt.c/.h` | The archive API seen by the rest of the app (`zip_open` / `zip_extract_stream` / `zip_close`, browsing an archive as a folder). Reads ZIP itself (inflate, ZIP64) and dispatches the other formats by name and content: the type comes from the extension, the compression of a tar from its first bytes. |
| `arcpriv.h` | Internal glue between the archive formats: the tar and 7z reader entry points, the sequential tar walk with raw headers, and the writing helpers shared by `zipwrite.c` and `tarwrite.c` (tree walk, atomic replace with undo backup). |
| `pullstream.c/.h` | Turns a decoder that PUSHES its output (inflate, LZMA) into a stream READ on demand: the decoder runs on its own thread into a bounded ring. This is the cursor that lets a .tar.gz or a solid 7z block resume where it stopped instead of decompressing again from the start for each file. |
| `lzma.c/.h` | Hand-written LZMA family decoders: LZMA (range coder, literal / match / rep), LZMA2 chunks, the xz container (blocks, filters, CRC32 / CRC64 checks) and the x86 BCJ filter, all streaming with a bounded window. |
| `tarfmt.c` | Reading tar, tar.gz, tar.xz: ustar headers with checksum, PAX and GNU long names, base-256 sizes. Compressed tars have no random access, hence the cursor (see `pullstream`) and a small cache of listings. |
| `sevenz.c` | Reading 7z (read-only): signature header, encoded headers, folders with their coders and bind pairs, substreams, file properties. Coders: Copy, LZMA, LZMA2, Deflate, BCJ, BCJ2 (four input streams, each read through its own pull stream). Encrypted archives are listed and refused. |
| `tarwrite.c` | Writing tar and tar.gz (same `ZipEdit` as zip; `zipw_apply` routes by extension). A tar has no index, so it is rewritten end to end: kept entries are copied with their RAW headers (permissions, owner, symlinks, PAX extensions survive, even what the listing does not show); only renamed or added entries get a new ustar header, plus PAX for long or non-ASCII names and 8 GB+ sizes. A .tar.gz is produced on a thread and pulled by the deflate compressor. |
| `dircmp.c/.h` | Comparison engine, pure and unit-tested: both trees walked level by level, names sorted case-insensitively and merged; size + date with a 2 s tolerance (FAT, USB sticks and zip round timestamps), or byte-by-byte content for same-size files on request. A folder present on both sides is examined inside and flagged when anything differs, at any depth; a folder present on one side is one row (total size, item count). Junctions are not followed. Cancellable, with progress. |
| `deflate.c/.h` | DEFLATE compressor (RFC 1951), hand-written, streaming: hash chains + lazy matching over a 32 KB window; per block, the cheapest of dynamic Huffman, fixed Huffman or stored. The counterpart of the zip reader's inflate. |
| `zipwrite.c/.h` | Writing into ZIP archives (add, remove, rename, create); tar and tar.gz are routed to `tarwrite.c`, 7z and tar.xz are refused (read-only). Never in place: the new version is written next to the archive, then swapped in one `ReplaceFileW`; unchanged entries are copied byte for byte (no recompression); the old version can be kept for undo. ZIP64 when needed (files or archives over 4 GB, more than 65,535 entries), and only then: an ordinary archive stays readable by tools that ignore it. Also raw copy from another archive (or the same one) during a rewrite: entries are copied compressed, never inflated again. From an archive of another format (tar, 7z), entries are decompressed on a thread and recompressed on the fly. And extraction (`zipw_extract`): files or whole folders streamed to disk, CRC and size checked, dates restored; entry names that would escape the target or alias a device (`..`, `C:`, `CON`, `a:b`...) are skipped and counted. |
| `zipops.c/.h` | The UI side of zip writing and extraction: paste, drop, new folder, delete, rename inside an archive browsed as a folder, "Compress to ZIP" / "Compress to tar.gz"; out of it, paste / copy or move to the other pane / drop to a disk folder or to another archive (raw copy; a move inside one archive is a rename), and "Extract here" / "Extract to `name\`". Runs on the file-operations worker (extraction goes through a hidden staging folder next to the target, so a failure leaves nothing behind), shows a progress card (bar, rate, time left, Cancel without damage) for anything over a second, journals `UNDO_ZIP` / `UNDO_EXTRACT`, asks Replace / Keep both / Skip on name conflicts (a replaced file goes to the Recycle Bin). Read-only archives (7z, tar.xz) refuse writes up front (rename does not even open its field), and a move out of them becomes a copy. |
| `arcclip.c/.h` | Archive items (zip, tar, 7z) to OTHER applications, by Copy / Cut and by drag: published as virtual files (`FileGroupDescriptorW` + one `FileContents` stream per file, extracted on the fly while the target reads). The streams are published from the multithreaded apartment, so the target's reads run on RPC threads and never on the UI thread. One shared opening of the archive per batch (a .tar.gz or a solid 7z block is read once, not from the start for each file). Unsafe names (`..`, `C:`, `CON`...) are skipped; a damaged archive makes the read fail instead of leaving a wrong file. Cut: when the target reports `Paste Succeeded` (move), the items leave the archive. A private format carries the paths so our own paste keeps its usual route. |
| `dragdrop.c/.h` | OLE drag and drop, both ways. Outgoing: the shell's data object for disk files (wrapped to answer the async protocol, so the target copies on its own thread), ours for archive items (`arcclip`). Incoming: files, archive targets, collections, the Recycle Bin, and VIRTUAL files (browsers, mail attachments): names and contents collected, then written on a thread of their own. The same writer serves PASTING virtual files (`dragdrop_paste_virtual`: a Remote Desktop or RustDesk session, an attachment), with names and streams requested on that thread since each request may cross the network. Progress shows on the archive progress card; Cancel removes everything the job wrote, files and the folders it created (never a folder that already existed). |
| `foldercmp.c/.h` | Folder comparison: picking the two folders and the result popup. Folders are picked from the context menu: "Compare with..." keeps a first folder (a small tray at the bottom shows it, with a close button), "Compare with <first>" on a second one sets it beside the first, and the tray's Compare button opens the popup; two selected folders compare at once. The popup is modal: the first folder on the left, the second on the right, the status of each item between them. Hovering a row shows arrows that copy it to the other side; right-click opens or shows either side; toggles show identical items or check contents. The engine runs on its own thread (dropped, not awaited, when the popup closes) and re-runs after a file operation touches either side. Old `::cmp:` tab addresses from earlier sessions open their left folder. |
| `searchgone.c/.h` | Search results deleted elsewhere: every 2 s (and when the window comes back), the rows on screen are checked on disk and the vanished ones removed -- for good, a filter change does not bring them back. |
| `sha1.c/.h` | SHA-1 (FIPS 180-1), hand-written: the hash that names every object of a Git repository. |
| `fuzzy.c/.h` | Fuzzy matching for the palettes (Options): the query letters in order, not necessarily adjacent; every alignment is scored (base 100, -3 per unmatched character, minus the first position, +200 consecutive, -50 per character of gap beyond 5, +50 first letter, +30 camel hump, +25 after a space or underscore) and the best one kept by a bounded recursive search (10 calls per text). An item scores per query word: title + 3/4 of the description + its hidden keywords (translated synonyms such as "zoom" for the font size, never shown, only ever raising the score); kept if the total is positive, ranked by total (quicksort, median of three). Case and accent insensitive. Pure and unit-tested. |
| `gitfmt.c/.h` | Git formats, pure part (unit-tested): index v2-v4 with its cache-tree, loose and packed objects, pack deltas, `.gitignore` rules (wildmatch), config files. Never touches the disk. |
| `gitstat.c/.h` | Git status of the displayed files, **without running `git`**: one thread finds the repository, compares the index to the disk (date and size, then hash) and to HEAD (staged changes), applies `.gitignore`, watches the whole repository (`.git` included) and publishes an immutable snapshot that the list reads per row. Read-only: never writes into `.git`. Local drives only. |
| `bookmarks.c/.h` | **(extracted from `main.c`)** Bookmarks: store + helpers. |
| `pool.c/.h` | Small thread-pool wrapper, three sets of threads: background (indexing, content search), interactive (listing the folder the user just opened) and view (folder sizes and checks for what is on screen) -- so what the user waits for never queues behind a whole-disk pass. |
| `gl_loader.c/.h` | Loads OpenGL function pointers. |

**`main.c`** is, for now, the big piece: it orchestrates everything (frame loop,
input, panes, sidebar rendering, search pipeline, tabs, settings…). It is **split into
labeled sections**: search for the `§ <Name>` token (a table of contents sits at the
top of the file). The **split into files is in progress**, section by section; this
document grows with it.

---

## 6. Tests & robustness

- `test.bat` → unit tests (separate exe, no external lib).
- `fuzz.bat` → tests + a **fuzzer** of the pure functions under **AddressSanitizer**
  (invariants on random inputs, reproducible by seed).
- `soak.bat` → long fuzz run, rotating seeds.
- `ubsan.bat` → fuzz under **UndefinedBehaviorSanitizer** (clang-cl).
- `settings_test.bat [exe]` → the **settings file** through the real executable: the app runs
  with `--settings-roundtrip IN OUT` (load IN by the real read path, write everything to OUT,
  exit; no window; the path is forced before any read, so the user's own file is never
  opened, and an OUT named like it is refused). Checks: defaults are a fixed point; a fixture
  where every value differs from its default (`tests/settings/full.json`, regenerated by
  `make_full.py` when a setting is added) survives a round trip unchanged; a truncated file is
  set aside intact and defaults load. JSON compared structurally by `fc_tests --json-same`.

**Time convention** (important): an absolute timestamp is stored as a `double` or an
`unsigned long long`, **never a `float`** (an f32 loses millisecond precision after a
few hours → animations stutter after several days of uptime). See the guard comment
near `now_ms()`.

---

## 7. Split status (log)

- **bookmarks** → extracted to `app/bookmarks.c/.h` ✅ (first module out of `main.c`).
- **Shared foundation** ✅ — the prerequisite for extracting the coupled modules:
  - `core/ntdll_dir.h` — the NtQueryDirectoryFile types + function pointer, shared by the
    size calculator and the (future) search module.
  - `app/app.h` — the shared core types (`Pane`, `DispRow`, `ViewState`, `TreeDir`) and the
    tab pool (`g_tabs`, `g_active`, `P`). `main.c` defines the globals; modules read them
    via `extern`.
- **search** → extracted to `fs/search.c` + `fs/search.h` ✅ (~750 lines moved out of
  `main.c`). The pipeline is now self-contained; `main.c` drives it through 5 functions
  (`request_search`, `cancel_search`, `consume_search_results`, `apply_search_filter`,
  `search_shared_wait_then_free`). Shared symbols exposed: `now_ms`/`LOG` (app.h),
  `g_hwnd`/`g_search_cur_gen` (search.h). The move was mechanical (by line range, not
  retyped) to stay exact. `main.c` is now ~6540 lines (from ~7480).
- **sizes** → extracted to `fs/sizes.c` + `fs/sizes.h` ✅ (folder-size jobs + cache, ~290
  lines). Another self-contained async subsystem (like search). `main.c` drives it via
  `kick_size_jobs` / `consume_size_results` / `size_cache_save`/`load`; its critical section
  lives in the module (`sizes_init`/`sizes_shutdown`). `g_hwnd` was centralized into `app.h`
  (shared by search and sizes). `main.c` is now ~6250 lines.
- **settings** → extracted to `app/settings.c` + `app/settings.h` ✅ (registry persistence:
  theme, language, window placement, the pane/tab layout tree; ~160 lines). This pulled the
  **layout-tree foundation** into `app.h`: the `PaneNode` type + constants, the node/tab pool
  globals (`g_root`, `g_focus_leaf`, `g_nodes`) and primitives (`node_alloc`, `node_free`,
  `tab_alloc`, `leftmost_leaf`), and `g_theme_idx`. `main.c` is now ~6070 lines.
- **draw primitives** → `push_rect` / `push_rect4` / `push_icon` moved into `ui/ui.c`
  (their natural home — the immediate-mode shape emitter), declared in `ui.h` ✅. Bonus: they
  now live in a module that the test build compiles, so they got a unit test
  (`test_push_primitives`). This unblocks extracting the render-heavy code (menu, sidebar)
  later, since any module can now draw via `ui.h`.
- **shared UI frame-state** → `app/ui_state.h` ✅. The immediate-mode frame state (mouse
  position, click/dblclick/rclick flags + modifiers, hover-cursor hints, the per-frame shape
  arenas, the two fonts, and the overlay-band marker) is now exposed via `extern`. Pure
  plumbing (de-static, no logic change) — but it's the **enabler for extracting any UI module**
  (menu, sidebar, popups), which all read this frame state.
- **menu** → extracted to `app/menu.c` + `app/menu.h` ✅ (~550 lines: the context-menu model,
  build, render, hit-test, shell verbs). This was the **first core-UI extraction** and the most
  entangled: it shares ~14 `g_menu_*` globals with the input/render loop (kept defined in
  `main.c`, `extern` in `menu.h`), the `ACT` enum with the file-op dispatcher `menu_action`
  (which stays in `main.c`), and pulled the `COL()` color macro into `theme.h` + a couple of
  frame globals (`g_dirty`, `g_nav_path`) into `ui_state.h`. `main.c` is now ~5450 lines (from
  ~7480 at the start of the split).
- **tree view** → extracted to `app/tree.c` + `app/tree.h` ✅ (~110 lines: Details-mode folder
  expand/collapse cache + `tree_flatten`). Clean (only `app.h`/`files.h`/`filter.h`); the two
  render constants `TREE_INDENT`/`TREE_CHEV_W` (shared with `main.c`'s row rendering) went to
  `tree.h`. `main.c` is now ~5340 lines.
- **commands** → extracted to `app/commands.c` + `app/commands.h` ✅ (~60 lines: the keyboard
  command table `g_commands[]`, `command_dispatch`, `command_shortcut`, plus the two view-zoom /
  tree-toggle actions). The `MODK_*` enum and `Command` struct went to `commands.h`; the deferred
  `g_tree_toggle_path` request buffer joined `ui_state.h`. The tooltip globals (`g_tip_*`) stay in
  `main.c` (interleaved with the frame loop). `main.c` is now ~5280 lines.
- **pane accessors** → extracted to `app/pane.c` ✅ (~50 lines, declared in `app.h`). The display
  abstraction every part of the app reads through: `pane_list`/`pane_filt`/`pane_fcount` (search vs
  normal listing), `pane_disp_count`/`pane_disp_entry` (flat list vs flattened tree), plus
  `selection_clear`/`apply_selection`. Extracting this **first** unblocked `scan.c` and the render
  functions (they all resolve display rows through it). `g_sb_sel_path` (sidebar selection) joined
  `ui_state.h`.
- **type-filter popup** → extracted to `app/tfpop.c` + `app/tfpop.h` ✅ (~130 lines: the per-pane
  inclusion set `type_label_*`/`tfilter_reset`/`type_is_hidden`, the popup's live state, and its
  model `tfpop_build_list`/`open`/`visible`/`geom`). The `TFPOP_*` defines + `TFType` struct went
  to the header; the popup's **input** (WndProc) and **drawing** (build_frame_ui) stay in `main.c`
  and read the state via `extern`. The interleaved `g_vslider_*` (view-size popup) stayed in
  `main.c` — different feature.
- **scan + navigation** → extracted to `fs/scan.c` + `fs/scan.h` ✅ (~215 lines: the async
  `scan_work` producer, the per-pane worker→UI mailbox `g_mailbox`, `sort_current_view`,
  `reset_view_to_all`, viewstate save/restore, `kick_scan`/`request_scan`, and the back/forward
  navigation). The **consumer** (`consume_scan_result`/`apply_scan_result`) stays in `main.c`
  because it touches the rename/watcher/size-job UI flow; it reaches the mailbox via `extern`. The
  mailbox lock is still `Initialize`/`Delete`d in `main()`.
- **layout-tree primitives** → extracted to `app/tabs.c` + `app/tabs.h` ✅ (~265 lines: the tab
  pool + the panel tree (`NODE_LEAF`/`NODE_SPLIT`) manipulation — `tab_label`/`tab_free`, the
  hit-testers `leaf_at`/`leaf_strip_at`/`divider_at`, `focus_leaf_set`, `leaf_split_into`/`close`/
  `detach`, `leaf_new_tab`/`activate_tab`/`close_tab`, `pane_at`). `node_alloc`/`node_free`/
  `leftmost_leaf`/`tab_alloc` keep their `app.h` declarations (shared with `settings.c`).
  `g_rename_active` joined `ui_state.h`. The tree *rendering* (`layout_node`/`emit_node`) stays in
  `main.c`. Three stale `static` forward-decls in `main.c` had to be removed (they conflicted with
  the now-public prototypes in `tabs.h`).
- **drawing widgets** → extracted to `ui/widgets.c` + `ui/widgets.h` ✅ (~115 lines:
  `toolbar_button`, `push_checkbox`, `name_ellide`, and the hand-drawn `push_search_icon`/
  `push_tree_icon`/`push_spinner`). These sit one level above `ui.c`'s raw shape primitives. The
  Segoe Fluent icon codepoints (`ICON_BACK`…`ICON_VIEWDET`) moved to `ui/glyphs.h` so both
  `main.c` and `widgets.c` share them. `ui.c` stays dependency-light (pure layout + shapes).
- **file operations** → extracted to `app/fileactions.c` + `app/fileactions.h` ✅ (~215 lines:
  `collect_selected_paths`, in-place rename open/commit, `create_new_entry`, `refresh_current_dir`,
  and the context-menu dispatcher `menu_action` — declared in `menu.h`). The shared in-place-rename
  editing state (`g_rename_index`/`buf`/`caret`/`sel`/`pending`/`pending_dir`) and the deferred
  request flags (`g_nav_into`, `g_tree_open_path`/`is_dir`) joined `ui_state.h` — they are written
  by WndProc keyboard input, read by the renderer, and used here. `main.c` is now ~4350 lines
  (from ~7480 at the start of the split).
- **popups (2026-11-28)** — `main.c` had grown back to ~19 860 lines. Six popup subsystems
  moved out, each as state + model + drawing, with their **keyboard still in WndProc** (it reads
  the state through the module header, like `tfpop.h`):
  - `app/grepop_ui.c` — drawing of the content-search popup (model already in `grepop.c`).
  - `app/palkit.c` — drawing helpers shared by the palettes: field, typed-letter highlight,
    filter pills.
  - `app/gotopop.c` — Go To: state, the sectioned list (`goto_build`), drawing. `GotoRow` lives
    in its header (the breadcrumb list reuses it).
  - `app/cmdpal.c` — command palette: category and command tables, mouse-gesture assignment,
    drawing. `cmd_run` (the action executor) stays in `main.c`: it drives the whole app state.
  - `app/options.c` — Options: the settings table, reading/writing each setting, drawing.
  - `app/bcpop.c` — breadcrumb drop-down: async listing, path completion, drawing.
  Moved mechanically (by parsed top-level item, comments attached, never retyped); unused
  includes pruned by compiling each file alone. One latent bug surfaced: `g_font_name` was
  declared `extern char g_font_name[]` in `app.h`, so `sizeof` was 0 outside `main.c` — now
  declared with its size. `main.c` is now ~15 500 lines.
- **`pane_emit` cut into functions (2026-11-28)** — 1 665 lines → a 75-line dispatcher:
  `emit_pane_toolbar` (back / forward, breadcrumb, filter field), then ONE view —
  `emit_miller` / `emit_treemap` (already separate), `emit_thispc_view`, `emit_grid_view`, or
  `emit_col_headers` + `emit_list_rows` — then the shared tail (scrollbar, indexing overlay,
  inactive-pane veil). Each function recomputes from `PaneView` only the locals it reads; none
  of them was ever written inside the old body, so the flow is unchanged. Still in `main.c`
  (engine). Next candidates, which need a context struct rather than a move: the toolbar's four
  parts (they hand a running x position to each other) and the per-row body of `emit_list_rows`.
- **popups own their input (2026-11-28)** — the keyboard, typing, wheel and click handling of the
  five popups moved from WndProc into their modules (`gotopop_key/_char/_wheel`, `cmdpal_*`,
  `options_*`, `bcpop_*`, `grepop_*`); WndProc only routes and repaints. Their state became
  `static`: each header now exposes its `g_*_open` flag (read by the popup stack) and functions,
  down from 11-21 variables. Side effects: Go To's opening, written three times in `main.c`, is
  `gotopop_open()` (same for the palette and Options); the breadcrumb list no longer borrows Go
  To's query globals to call `goto_build` (query passed as parameters); the general "open in a new
  tab" request is `g_newtab_path` in `ui_state.h`; two write-only variables of the palette were
  removed. `push_rect_outlined` (ui/widgets) replaces 18 copies of "1 px outline + inset fill".
- **runtime files (2026-11-28)** — `fc_debug.log`, `fc_stderr.log`, crash dumps and
  `fc_sizecache.dat` live in the **settings directory** (next to the exe when portable, else
  `%APPDATA%\FileComet`), no longer in the process's current directory, which depended on how
  the app was launched. Wide paths throughout; the old size cache is read once if the new one is
  missing.
- **StrList (2026-11-28)** — `core/strlist.c` replaces `FopStrs` (archive operation lists) and
  the hand-made `char **` path lists: drag and drop (pending right-drop, Explorer drop), outgoing
  drags, the deferred permanent delete, device (MTP) copies and clipboard, clipboard reading
  (`fileops_clipboard_get`, `fileops_paths_free` removed), archive items cut to other apps.
  Batches that must be whole (delete, drag, cut, device copy) are now all-or-nothing: a refused
  allocation used to drop one path silently.

## What stays in `main.c`, and why

After the split, `main.c` is the **immediate-mode engine** — the part where input and rendering are
two halves of *one* per-frame loop and share frame-local state directly:

- **`WindowProc`** — the Win32 message handler. Translates mouse/keyboard into the per-frame state
  flags and the text-field/drag editing state.
- **The render pipeline** — `pane_build` (geometry + hit-testing for one panel), `pane_emit` (draws
  one panel's text/rows), `layout_node`/`emit_node` (the panel-tree split layout + drag overlay),
  and `build_frame_ui` (assembles the whole frame: panels, sidebar, status bar, popups). Plus the
  small geometry helpers they share (`theme`/`box_color`, the `PaneView` struct, row/grid metrics,
  the view-size popup geometry).
- **`render_frame` + `main`** — the GL frame loop and entry point.

These are coupled by ~25 per-frame interaction globals (filter-field caret/selection, view-size
popup geometry, tooltip timing, scrollbar drag, bookmark-confirm, sidebar collapse). WndProc *sets*
them; the renderer *reads/draws* them. That coupling is intrinsic to immediate-mode UI, not a
left-over tangle. Splitting the renderer into its own file is possible (it would need a shared
`frame_state.h` exposing those globals), but it relocates the engine rather than decoupling an
independent subsystem. **Decision (2026-06-09): keep the engine together in `main.c`.** The clean
subsystem extractions above are the decoupling; the immediate-mode core stays as one cohesive unit
so that the input→state→render flow can be read in one place rather than chased across a big extern
header. This is the deliberate stopping point of the split — not an unfinished step.
