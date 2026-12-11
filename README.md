<img src="docs/branding/bozoengine_banner.png" alt="BozoEngine" width="100%">

# BozoEngine

The Bozos' own toolchain for native PC ports of PlayStation 2 games: a static recompiler for the game's EE code, and a
runtime that answers the game's calls with native PC code. **No PS2 hardware at any level**: no GS, no VU, no VIF/GIF,
no DMA controller, no IOP machine backend, no SPU2. What the game draws goes to a native renderer; what it plays goes to a native
mixer; what it reads, saves and polls comes from native implementations of the libraries it calls.

To see which games run on it and how far along they are, go to [RecompWatcher](https://thebozos.github.io/RecompWatcher/).
The engine's own plan is in [docs/PLAN.md](docs/PLAN.md).

Ports can also statically compile disc libraries into native C++ and bind their SDK imports to reusable host services.
This has no interpreter or device fallback; see [native library and port services](docs/native-irx.md).

## What a port gets

A port built on the engine is a PC game on Windows and Linux. With the real-time layer (`BOZO_APP`), it gets these
without writing them:

- **A window** (SDL3, OpenGL 3.3): windowed, full screen or borderless, any size; widescreen where the port supports it.
- **Picture options** (the settings window, F2, Video tab, saved in `video.ini`):
  - render scale (the 3D drawn larger and averaged down) and MSAA anti-aliasing;
  - texture smoothing (trilinear, anisotropic);
  - [texture upscaling](docs/texture-upscale.md) (2x, 4x) and the player's own
    [texture packs](docs/texture-replace.md) (PNG or BC7 DDS files drawn instead of the game's textures, made from the
    texture dump's files: `PS2X_TEXTURE_DUMP=1`);
  - the frame rate: the game's, or the monitor's with the frames between interpolated.
- **A settings window made for a controller** (F2, or the gamepad's middle button): the game dimmed behind a panel,
  its sections on the left (LB / RB step through them), each setting a row saying what it does, switches and side by
  side choices instead of drop-down lists; `PS2X_UI_FONT` picks its font (the system's interface font by default).
  `bozo-panel-preview` (`tests/app/panel_preview.cpp`) draws it without a game, as a PNG.
- **Play:** controls and gamepads rebound in the Controls tab, the controller's and the keyboard and mouse's apart
  (gamepad buttons named as the controller labels them),
  multitap, fast forward, pause in the background, and Quit game in the settings window for a controller-only player.
- **[RecompLauncher](https://recomplauncher.com):** started from its Big Picture mode, a game set to windowed opens
  borderless full screen; the controller it reports names the buttons; the log says it started the game
  (`bozo/app/recomp_launcher.h`, which a port's own launcher can read to start the game at once and skip its updates).
- **[Save states](docs/save-states.md):** F5 saves, F7 loads, F6 picks a slot; a state loads in a new process too.
- **Memory cards:** saves imported from or exported to a PS2 memory card file (`.ps2`, PCSX2's), in F2's Memory
  cards tab (`Game::memoryCards`; [libraries.md section 7.1](docs/specs/libraries.md)).
- **Tools:** a frame rate counter (F3); a sampling profiler (F2, Profiler tab); ReShade's effects under the HUD
  (Windows).
- **Its own tabs** beside Controls and Video (`bozo/app/settings_tabs.h`): cheats, a port's own options, drawn with
  the window's rows (`ui::toggleRow`, `ui::choiceRow`, `ui::sliderRow`, `ui::beginRow` / `ui::endRow`) to look like it.
- **Its saves, settings and logs** in a user folder (`%APPDATA%\<port>`, `~/.local/share/<port>`), with a crash
  report (Windows) and message boxes instead of a silent exit.

## Building

CMake 3.20 or newer, Ninja, and a C++20 GCC: MinGW-w64's UCRT64 (MSYS2) on Windows, the system's on Linux. Movies
need FFmpeg's `libavcodec` and `libavutil` (`BOZO_FFMPEG_ROOT`, or pkg-config); SDL3 and Dear ImGui are fetched and built
static. A port usually builds the engine as part of itself (see Releases below); on its own:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBOZO_APP=ON
cmake --build build
ctest --test-dir build
```

`BOZO_APP=OFF` (the default) builds what needs no window: the recompiler, the runtime headless, the checkers. The
checkers (`bozo-run`, `bozo-replay`) need zlib; `-DBOZO_BUILD_TOOLS=OFF` leaves them out.
`tools/bench_lock.sh` shares one machine between game runs, builds and benchmarks.

## Why

- **Own it.** Code written by The Bozos, MIT-licensed, nothing copied from other projects (see "Clean room" in the
  plan).
- **Native by construction.** There are no emulation layers to route around: the runtime implements Sony's libraries
  at the call the game makes (read the pad, open a file, play a movie), not the chips below them.
- **Proved against what works.** Every step is checked against recordings of a working build: the same game state,
  calls, threads and draw lists, frame by frame.

## Layout

| Folder | What |
|---|---|
| `recompiler/` | `bozo-recomp`: ELF loader, function discovery, R5900 (EE) to C++ translation; the R3000A (PS1) profile |
| `runtime/ee/` | The EE kernel (threads, semaphores, interrupt handlers) and the dispatcher |
| `runtime/libs/` | Native Sony libraries: libc/libm, pad (multitap), memory card, CD/DVD, libmpeg (FFmpeg), GS library, VU0 programs, SIF, the 989SND sound driver |
| `runtime/native/`, `tools/native_irx/` | Strict offline library translation and native SDK host services |
| `runtime/render/`, `runtime/audio/` | The native renderer (OpenGL 3.3) and mixer |
| `runtime/app/`, `runtime/host/`, `runtime/port/` | Window, input and settings (SDL3); the real-time host; the API a port's own code uses |
| `tools/` | The checkers (`run`, `replay`), the pack writers (`native_pack`), `externals`, `symbolmap` (names a stripped ELF, [spec](docs/specs/symbol-map.md)), `discovery` (scores function discovery, [spec](docs/specs/discovery.md)), capture and IRX readers, `branding` |
| `tests/` | Instruction, library, audio and runtime tests |
| `reference/` | Hashes of the reference runs the checks compare against (no game data) |
| `docs/` | The plan, the [coverage matrix](docs/coverage.md), the specs the code is written from, the branding |

`tools/branding/make_logo.py` makes The Bozos' logos for any port: `python make_logo.py port <name> "<TITLE>"
"<SUBTITLE>" [fire]` (`--help`).

## Documentation

| Document | What |
|---|---|
| [docs/PLAN.md](docs/PLAN.md) | The plan: goals, architecture, phases, how nothing is allowed to change, clean room |
| [docs/coverage.md](docs/coverage.md) | Which PS2 libraries and IOP modules are answered natively, and which games link them |
| [docs/specs/](docs/specs) | The specs the code is written from: the R5900, the ABI, the kernel, the libraries, 989SND, IOP timing, call logs, capture and replay, the harness, symbol maps, function discovery |
| [docs/native-irx.md](docs/native-irx.md) | Disc libraries compiled to C++, their SDK calls bound to native services |
| [docs/explicit-entries.md](docs/explicit-entries.md) | `bozo-recomp --entries`: entry points from an offline analysis |
| [docs/native-image-processing.md](docs/native-image-processing.md) | Image operations a port gives the renderer (`Material::ImageProcessing`) |
| [docs/save-states.md](docs/save-states.md) | Save states: what is saved, the file, a port's own sections |
| [docs/texture-upscale.md](docs/texture-upscale.md) | Texture upscaling, and which textures a port marks as its art (`Texture::asset`) |
| [docs/texture-replace.md](docs/texture-replace.md) | Texture packs: the files' names (`textureIdentity`), sizes, DDS, settings, loading |
| [docs/perf-notes.md](docs/perf-notes.md), `docs/phase4-*` | Working notes: frame time, the phase 4 milestones |

## Releases

A port builds on a released version, not on a commit. Each release `vX.Y.Z` on
[GitHub](https://github.com/TheBozos/BozoEngine/releases) carries `BozoEngine-X.Y.Z.tar.gz` (the source tree without
`reference/`) and its SHA-256; a port pins both and fetches the archive at configure time:

```cmake
FetchContent_Declare(BozoEngine
  URL https://github.com/TheBozos/BozoEngine/releases/download/v0.7.57/BozoEngine-0.7.57.tar.gz
  URL_HASH SHA256=<the release's .sha256>)
```

Working on the engine and a port together, point the port at a local checkout instead
(`-DFETCHCONTENT_SOURCE_DIR_BOZOENGINE=<checkout>`, or the port's own override).

To release: set `VERSION` in `CMakeLists.txt`'s `project()` on master, then tag that commit `vX.Y.Z` and push the tag.
`.github/workflows/release.yml` checks the tag against the version, builds and tests, and publishes the archive
(`tools/release/source_archive.sh`).

## Licence

MIT, see [LICENSE](LICENSE). Game data is never part of this repository: every port builds from the player's own disc.

By The Bozos (boubou666 and Arzaroth).
