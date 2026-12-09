# obs_probe

Phase 0.1 of the Video Streaming Platform plan: a small Qt console program that
drives OBS Studio over obs-websocket 5. It answers three questions before the
creator app depends on them:

- How long does a scene switch take, from request to response and to OBS's
  `CurrentProgramSceneChanged` event?
- Does `CreateRecordChapter` work on OBS 33?
- How does OBS's record timecode relate to the wall clock? The edit log (plan
  idea I-1) stamps every live decision with it.

## Before the first run

In OBS: **Tools > WebSocket Server Settings > Enable WebSocket server**, then
OK. Keep authentication on. The probe reads the port and password from OBS's own
settings file (`%APPDATA%\obs-studio\plugin_config\obs-websocket\config.json`),
so you never type the password and it is never printed. To use a different
password, set `OBS_WEBSOCKET_PASSWORD`; for a portable OBS, pass `--obs-config`.

## Running it

From `out\build\x64-Debug\bin`:

```powershell
.\obs_probe.exe list          # read-only: versions, canvas, scenes, inputs, output state
.\obs_probe.exe run           # the probe; prints Findings at the end
.\obs_probe.exe watch         # print every event, with the record timecode while recording
.\obs_probe.exe --help
```

Useful options: `run --record-seconds 30 --switches 20` for a longer sample,
`run --keep-record-format` to leave the recording format alone,
`watch --seconds 60`, and `--verbose` to print every request, response and
timecode sample.

Exit codes: 0 means everything worked; 1 means a probe step or an undo failed
(the output says which); 2 means a bad command line, or OBS could not be reached.

### What `run` does to OBS, and how it puts it back

It refuses to start while OBS is streaming or recording. Otherwise:

1. It removes any `obs_probe ...` scenes and inputs that an interrupted earlier
   run left behind.
2. If the profile's recording format is not Hybrid MP4, it switches it, because
   chapter markers need Hybrid MP4.
3. It creates two scenes from two color sources:
   - `obs_probe pip layout`: a full-screen background, with a "camera stand-in"
     at a quarter size in the bottom-right corner.
   - `obs_probe full layout`: the same stand-in input at full screen. That is
     one input in two layouts with two transforms, the plan's layout model (I-2)
     in miniature.
4. It switches the program to the PIP layout, then starts recording.
5. While recording, it adds a chapter marker, switches between the layouts a few
   times (each switch timed), adds a second marker, and samples
   `GetRecordStatus` every 250 ms.
6. It stops recording.

Each change is paired with its undo as soon as it succeeds. At the end, or on
any failure, the undos run newest first:

- stop the recording
- switch the program scene back
- remove the inputs, then the scenes
- restore the recording format

The only thing left behind is the recording itself (8 seconds by default). Its
path is printed; delete it when you're done.

### Reading the findings

Here is the second real run, from 10/29/2026 (`run --record-seconds 30 --switches 10`):

```
Findings
  OBS              33.0.0 (obs-websocket 5.7.6, RPC 1)
  Scene switch     with transition Fade (300 ms), from sending SetCurrentProgramScene to:
                   the response: n=11, min 3.66 ms, median 5.60 ms, max 34.58 ms
                   SceneTransitionStarted: n=11, min 0.36 ms, median 0.68 ms, max 19.86 ms
                   CurrentProgramSceneChanged: n=11, min 304.09 ms, median 331.98 ms, max 333.57 ms
  Chapter markers  2 of 2 created (recording format hybrid_mp4)
                   "Probe: picture-in-picture layout" requested at 00:00:01.000
                   "Probe: after the scene switches" requested at 00:00:10.306
                   Compare: ffprobe -v error -show_chapters "C:/Users/mason/Videos/2026-10-29 15-33-19.mp4"
  Record clock     [rec] stamps are wall time since RecordStateChanged STARTED.
  OBS timecode     GetRecordStatus lags that clock by 551 ms (median after the first second: 118 samples, range 528 to 571 ms, change +20 ms).
  PIP placement    asked for x=1363 y=767 bounds 480x270 OBS_BOUNDS_SCALE_INNER; OBS has x=1363 y=767 bounds 480x270 OBS_BOUNDS_SCALE_INNER
  Recording file   C:/Users/mason/Videos/2026-10-29 15-33-19.mp4
```

- **`[rec]` stamps** are wall time since the "recording started" event. Checked
  against the file itself, they are right to within one frame:
  - **Chapters:** both landed in the file within a frame of their "requested
    at" times (`ffprobe -show_chapters`).
  - **Fades:** all 10 fades start within a frame of their
    `SceneTransitionStarted` stamps. ffmpeg's `signalstats` on a corner of each
    frame finds them.
  - **Length:** 900 of 900 frames, exactly 30.000 s.
- **OBS timecode:** `GetRecordStatus` counts frames that have come out of the
  encoder, so it lags the file by about half a second. Use it to check that
  recording is running, never to timestamp a moment.
- **Scene switch:** `CurrentProgramSceneChanged` arrives when the transition
  *finishes* (Fade: about 300 ms). `SceneTransitionStarted` arrives at once.
- **PIP placement:** compares bounds, because OBS reports `width`/`height` as
  source size times scale and ignores the bounds.

## Building

Windows, from this folder in a VS 2026 developer prompt:

```powershell
cmake --preset x64-Debug
cmake --build --preset x64-Debug
.\out\build\x64-Debug\bin\obs_probe_tests.exe
```

- **Qt 6.12.0 with Qt WebSockets** comes from `C:\Qt\6.12.0\msvc2022_64`; the
  preset sets `Qt6_ROOT` there, so the `Qt6_ROOT` environment variable (Qt 6.8,
  for video_library) is left alone.
- **aqtinstall 3.3.0 cannot install Qt 6.12 yet.** Qt changed its repository
  layout to one folder per architecture (`qt6_6120/qt6_6120_msvc2022_64/`). So
  on 10/29/2026 only the `qtbase` and `qtwebsockets` archives were downloaded
  from there, checked against their `.sha1` files, and unpacked with Windows'
  `tar` into that folder. The creator app needs more modules, so plan item 1.1's
  setup script will have to do the same.
- **GoogleTest** comes from Conan through `conan_provider.cmake` (copied from
  video_library), as gtest 1.12.1.

Linux gate (Debian trixie, Qt 6.8.2, GCC), from Git Bash:

```bash
docker build -t creator_studio_qt_build:latest tools/obs_probe/docker
MSYS_NO_PATHCONV=1 docker run --rm \
  -v "C:/Users/mason/source/repos/creator_studio/tools/obs_probe:/src" \
  -v creator-studio-obs-probe-linux-build:/build \
  creator_studio_qt_build:latest bash /src/docker/build_and_test.sh
```

## Layout

| File | What |
| --- | --- |
| `src/obs_websocket_protocol.*` | The obs-websocket 5 wire protocol as pure functions, both directions, including the SHA-256 challenge |
| `src/obs_websocket_client.*` | One session over QWebSocket: Hello, Identify, requests with timeouts, events |
| `src/obs_websocket_config.*` | Reads OBS's saved WebSocket settings |
| `src/connection_settings.*` | Decides the URL and password: command line, then environment, then OBS's settings |
| `src/scene_layout.*` | Normalized rectangles turned into `SetSceneItemTransform` values, plus picking an input kind |
| `src/record_clock.*` | Record timecode parsing, and the record-timecode-versus-wall-clock estimate and summary |
| `src/duration_statistics.*` | Min, median and max of the switch timings |
| `src/obs_probe_runner.*` | The list, run and watch sequences, with undo-on-exit |
| `test/fake_obs_server.*` | A stateful stand-in for OBS that every client and runner test runs against |

The protocol, the client and the fake server are written to move into the
creator app's `services/` layer, as the `ObsClient` in the plan's architecture
diagram.
