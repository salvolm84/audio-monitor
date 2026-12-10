# AM Relay + AM Monitor

Two JUCE plugins (VST3) for metering many points of a Reaper session in one window.

- **AM Relay**: a transparent insert. Put it on any track, or at several points of the same FX
  chain. Each instance has a label (it defaults to the Reaper track name; type a custom one such
  as "Vox pre-comp") and shows where it sits, for example "Track 3 · FX 2". It never changes the
  audio. It only publishes a copy.
- **AM Monitor**: the global dashboard. Insert it once, anywhere (for example on the master or
  an empty track). It discovers every relay of its project automatically and shows them as a
  grid of tiles.

## Views

Choose a global view in the top bar (or press 1–7), or right-click a tile to give it its own
view. Double-click a tile, or press F over it, to focus it full-size.

| View        | Shows |
|-------------|-------|
| Meters      | Selectable standard: digital peak/RMS, VU, PPM EBU / BBC (Type II), PPM DIN (Type I), K-20/14/12; clip LEDs, M/S LUFS bars, readouts, correlation |
| Waveform    | Scrolling waveform, L/R lanes; zoom from 15 min down to individual samples |
| Spectrum    | Live spectrum (power average of L and R), long-term average (tonal profile), references, overlays |
| Spectrogram | 256 log bands, 60 s of history, on the same time axis as Waveform and Loudness |
| Loudness    | EBU R128: integrated, momentary, short-term, LRA, max true peak, max M/S, PASS/FAIL against a delivery standard, zoomable history (up to 30 min) |
| Vectorscope | Goniometer (M/S rotated) with auto-gain and correlation |
| Phase       | Delay and polarity between L and R of a relay, or between the first two members of a virtual track |

### Time plots: zoom, scroll, hold, link

Waveform, Loudness and Spectrogram share one time axis.

| Gesture | Action |
|---|---|
| Wheel / two-finger vertical scroll | Zoom time around the cursor |
| Shift+wheel, horizontal swipe, or drag | Scroll in time. Scrolling into the past **holds** the view. |
| Alt (Option) or Cmd + wheel | Vertical zoom: waveform gain, LUFS window, spectrogram colour range |
| Pinch | Zoom time |
| Vertical drag | Move the LUFS window / spectrogram colour range |

- **Link views** (on by default): every time plot shows the same window and zoom, so you can
  compare the same moment across sources.
- **Live / Go live** (H): freeze the view, or follow the incoming audio again. Metering keeps
  running while a view is held. **Reset zoom** (Z) returns to a live 10 s window.
- **Sync to playback** (P, REAPER only): Reaper renders tracks up to ~200 ms ahead of what you
  hear. With sync on, every view (plots, meters, spectrum, scope) shows the audible position, from
  `GetPlayPositionEx` mapped onto each source's own timeline.

History kept per source: raw samples for 4 s, a min/max overview for 90 s and 15 min, the
loudness curve for 30 min and the spectrogram for 60 s.

### Spectrum: tonal profile, references, overlays

These controls are in the SPECTRUM group of the second toolbar.

- **Average**: Off, 1 s … 3 min, or **since reset** (the tonal profile of everything played since
  the last reset). It is drawn bold over a faint live spectrum and uses a 16k/32k-point FFT (about
  2.9 Hz resolution). Frames below −70 dBFS are not counted, so pauses don't pull it down.
  **Hold avg** (A) freezes it; **Reset avg** restarts it.
- **Smooth** 1/12, 1/6 or 1/3 octave: band levels, as on an RTA. These don't depend on FFT size,
  so live, average, references and overlays are directly comparable, and pink noise reads flat
  (use Tilt 0). With smoothing off you get per-bin levels, sine-calibrated.
- **Right-click a spectrum tile**:
  - **Capture average as reference…**: saves the current average under a name.
  - **Reference ▸**: pick which reference is drawn (dashed) on every spectrum, or turn on
    **Show difference to reference**, which plots curves relative to it (±24 dB).
  - **Overlay sources ▸**: draws other sources' curves in their own colours, for example to check
    kick against bass masking.
  - References and overlays are saved with the project.

### Loudness standards and export

- **Standard** (top bar): EBU R128 −23, ATSC A/85 −24, Streaming −14, Apple/Podcast −16. It sets
  the target, the colours, the reference lines and the PASS/FAIL badges for integrated loudness
  (within tolerance) and max true peak (below the ceiling).
- **More ▸ Export**: copy the loudness report to the clipboard (paste into a spreadsheet), save it
  as CSV, or save the 10 Hz momentary and short-term history of every source as CSV.

### Virtual tracks

A virtual track is the sum of two or more relays (for example Kick + Bass, or all the drum
mics). It is analysed like any other source, in every view, and marked with a dashed outline and
colour strip, a **VIRTUAL** tag followed by "= A + B", and a **V** in the sidebar.

- Create one with **+ Virtual track** at the bottom of the sidebar, or right-click a source.
  Pick the members, a gain for each (−24 to +12 dB) and a colour. Right-click it to edit or
  delete it.
- **Alignment**: each relay stamps every block with its project timeline position, so while the
  transport plays, members are summed sample-accurately however Reaper schedules the tracks
  (verified live in Reaper; see Testing). When stopped, members are aligned on arrival. Seeks and
  loops resync automatically. A member that stops delivering for more than 0.75 s no longer holds
  the mix back.
- The **Phase** view of a virtual track shows the delay (sub-sample, GCC-PHAT) and polarity
  between its first two members.

### Sources sidebar, groups, order, layouts

- Click a source to show or hide it, Alt-click to solo it, All / None for everything. Each row
  shows status, activity and short-term LUFS. **Sources** (S) collapses the sidebar.
- **Groups**: right-click a source ▸ Move to group ▸ New group…. Groups appear as sections with a
  tri-state checkbox (show/hide the group) and a collapse arrow. Right-click a group header to
  rename it, delete it or show only that group.
- **Order**: drag a tile by its header and drop it next to another one. Dropping it next to a
  source in another group moves it into that group.
- **More ▸ Layouts**: save the current views, overrides, visibility, order, groups, zoom and
  spectrum/meter settings under a name, and recall them later.
- **Show other projects** (sidebar footer): by default a monitor shows only the relays of its own
  REAPER project and instance.

### REAPER integration

These need the VST3 versions; elsewhere they simply don't appear.

- Relay location ("Track 3 · FX 2", input FX, master) and the track name come from the REAPER API.
- Right-click a relay tile to **select the track in REAPER**, **open the relay's FX window** or
  **open the track's FX chain**.
- **Offline render**: relays detect it and wait for the monitor instead of overrunning their
  buffer, so a render is measured completely. The monitor shows OFFLINE RENDER and each tile
  shows "render". Run a render, then export the loudness report.

### Other

- **Reset** (Shift+R) clears integrated loudness, LRA, true-peak max, clip LEDs and averages.
  **Reset on play** does it each time the transport starts.
- **More ▸ Display rate**: 15 / 30 / 60 fps. Sources that receive no audio repaint at about 4 fps.
- **?** or F1 shows every shortcut and gesture.
- Settings, layouts, virtual tracks, references and the window size are saved in the project.

## Build

```sh
cmake -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release   # or -G Xcode / Visual Studio
cmake --build build -j
```

- JUCE is taken from `~/JUCE` (`-DJUCE_DIR=...`). If no checkout is found, JUCE 8.0.12 is fetched.
- Plugins are copied to the user plug-in folders (`-DAM_COPY_PLUGINS=OFF` to disable).
- `-DAM_FORMATS="VST3;AU"` also builds AU (no REAPER integration in AU).

## Testing

| Tool | What it checks |
|---|---|
| `AMTests` | EBU 3341/3342 loudness, true peak, average spectrum, analyser history queries, virtual-track mixer alignment, phase/delay estimation, VU/PPM ballistics (IEC 60268-10 bursts), shared-bus round trip |
| `AMHostTest <Relay.vst3> <Monitor.vst3>` | Loads the built VST3s like a DAW: layouts, bit-exact pass-through at 44.1/48/96 kHz with blocks of 1…4096 samples, NaN safety, state round-trip, duplicate identity, editor lifecycle, relay → bus bit-exact, 60 s offline render with no loss |
| `Tests/reaper/run_live_test.sh` | macOS, REAPER installed and closed. Starts a separate REAPER instance with an empty project (master muted), plays and renders two tracks through AM Relay, and checks REAPER location/identity, sample-accurate timeline alignment under anticipative FX (A + inverted A cancels) and a complete render |
| `AMBench [n]` | Analysis cost per source |
| `AMPreview <dir>` | Renders the monitor with simulated relays to PNGs and reports UI paint cost |
| CI (`.github/workflows/ci.yml`) | macOS universal + Windows builds, the tests above (except the live test) and pluginval at strictness 10 |

Measured on an M4 Pro: the analysis costs about 0.15–0.2 % of one core per source (phase analysis
runs only while the Phase view is shown). The UI costs about 0.1–0.4 ms per tile per frame.

## How it works

```
 AM Relay (audio thread)  --memcpy-->  shared memory bus  <--poll every 10 ms--  AM Monitor analysis thread
   label, location, timeline stamps   64 slots x stereo ring                     per-source analysers, virtual mixers
                                                                                 -> UI at 15/30/60 fps
```

- The bus is a named shared-memory region (`/slm_ambus_v3`, about 35 MB), so relays and the
  monitor also find each other when REAPER runs plug-ins in separate or bridged processes.
- Each relay owns one slot: a lock-free single-writer ring (about 1.36 s at 48 kHz), its metadata
  (label, location, track GUID, project and process identity), a heartbeat, and a ring of
  per-block timeline records.
- All analysis runs on the monitor's background thread, so loudness and averages keep building
  while its window is closed.
- A relay that disappears goes "offline" after 3 s, and its slot is reused after 10 s.
  Duplicating a track or FX gives the copy a new identity automatically.
- `AM_BUS_LOG=/path/file.log` (environment variable) logs bus attach / connect / disconnect events
  from inside the host. Mapping failures are always logged to the temp folder.

## Notes and limitations

- Relays publish up to two channels (mono or stereo). Multichannel tracks publish only their
  first two channels.
- Up to 64 relays at a time. Each monitor instance is independent, so you can open several.
- A relay whose track is not being processed shows as "idle". The monitor fills its timeline
  with silence so it stays aligned with the other sources in linked views.
- Virtual tracks mix relays only, not other virtual tracks. Members must share a sample rate.
- Keyboard shortcuts need the plug-in window to have keyboard focus (in REAPER, the FX window's
  "Send all keyboard input to plug-in" option helps).
