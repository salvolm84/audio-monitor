# AM Relay + AM Monitor

Two JUCE plugins (VST3) for metering many points of a Reaper session in one window.

- **AM Relay**: a transparent insert. Put it on any track, or at several points of the same FX
  chain. Each instance has a label (it defaults to the Reaper track name; type a custom one such
  as "Vox pre-comp"). It never changes the audio. It only publishes a copy.
- **AM Monitor**: the global dashboard. Insert it once, anywhere (for example on the master or
  an empty track). It discovers every relay automatically and shows them as a grid of tiles.

## Views

Choose a global view in the top bar, or right-click a tile to give it its own view.
Double-click a tile to focus it full-size.

| View        | Shows |
|-------------|-------|
| Meters      | Peak (with hold and clip LED) and RMS per channel, momentary and short-term LUFS bars, numeric readouts, stereo correlation |
| Waveform    | Scrolling waveform, L/R lanes; zoom from 15 min down to individual samples |
| Spectrum    | 4096/8192-point FFT (power average of L and R), log frequency axis, long-term average (tonal profile), fractional-octave smoothing, tilt 0/3/4.5 dB/oct |
| Loudness    | EBU R128: integrated, momentary, short-term, LRA, max true peak (4x oversampled), max M/S, zoomable history (up to 30 min) against the target |
| Vectorscope | Goniometer (M/S rotated) with auto-gain and correlation |

### Zooming and scrolling (Waveform and Loudness)

| Gesture | Action |
|---|---|
| Mouse wheel / two-finger vertical scroll | Zoom time around the cursor |
| Shift+wheel, horizontal swipe, or drag | Scroll in time. Scrolling into the past **holds** the view. |
| Alt (Option) or Cmd + wheel | Zoom vertically (waveform gain, or the LUFS window) |
| Pinch | Zoom time |
| Vertical drag on a loudness plot | Move the LUFS window |

- **Link zoom & position** (time bar, on by default): every waveform and loudness plot shows the
  same time window and zoom, so you can compare the same moment across sources. Waveform and
  loudness plots share the time axis.
- **Live / Go live**: freezes the view, or returns it to following the incoming audio.
  Metering keeps running while a view is held.
- **Reset zoom**: returns to a live 10 s window with default vertical zoom.
- Turn linking off to zoom each tile independently. The right-click menu also has Go live,
  Reset zoom and Link options.

History kept per source: raw samples for the last 4 s, a min/max overview for 90 s and 15 min,
and the loudness curve for 30 min.

### Average spectrum (tonal profile)

These controls are in the SPECTRUM group of the second toolbar.

- **Average**: Off, 1 s, 3 s, 10 s, 30 s, 1 min, 3 min, or **since reset** (cumulative: the
  tonal profile of everything played since the last reset). The average is drawn as a bold
  curve over a faint live spectrum.
- **Hold avg** freezes the average on screen (badge HOLD) while the live curve keeps moving.
  **Reset avg** restarts it for all sources; right-click a tile to reset just that source. The
  global **Reset** and **Reset on play** also restart it.
- **Smooth**: 1/12, 1/6 or 1/3-octave **band levels**, as on an RTA: power summed over each
  band. Band levels don't depend on FFT size, so the live and average curves are directly
  comparable, and pink noise reads flat (use Tilt 0). With smoothing off you get per-bin levels,
  calibrated so a sine reads its true level.
- The average uses a larger analysis (16384 points up to 48 kHz, 32768 above, about 2.9 Hz
  resolution, 50 % overlap) for detail in the low end. The live curve uses 4096/8192 points so
  it stays responsive.
- The average is a true power average. Frames below -70 dBFS RMS are not counted, so pauses
  and a stopped transport don't pull the profile down.
- It keeps building while the monitor window is closed. Sliding windows use constant memory
  whatever their length.

### Virtual tracks

A virtual track is the sum of two or more relays (for example Kick + Bass, or all the drum
mics). The monitor analyses it like any other source: every view, zoom/link, hide/solo, focus,
average spectrum and loudness. It is marked with a dashed outline and colour strip, a
**VIRTUAL** tag followed by "= A + B" in the tile header, and a **V** in the sidebar.

- Create one with **+ Virtual track** at the bottom of the sidebar, or right-click a tile or a
  sidebar row and choose "New virtual track with this source...". Pick the member sources,
  a gain for each (−24 to +12 dB) and a colour.
- Right-click a virtual tile or row to edit or delete it. Definitions are saved with the
  project and find their relays again by instance id.
- **Alignment**: each relay stamps every block with the project timeline position, so while the
  transport plays, members are summed sample-accurately however Reaper schedules the tracks.
  With the transport stopped there is no timeline, so members are aligned on arrival. Seeks and
  loops resync automatically. A member that stops delivering for more than 0.75 s no longer
  holds the mix back; it contributes silence until it returns.
- Virtual tracks mix relays only, not other virtual tracks. Members must share a sample rate
  (always true within one Reaper project).

### Sources sidebar

Lists every relay with its status, an activity meter and short-term LUFS. Click a source to
show or hide it, Alt-click to solo it, or use All / None. The **Sources** button collapses the
sidebar. Hidden sources are still analysed (their loudness keeps integrating) and are saved
with the project.

### Resetting

**Reset** clears integrated loudness, LRA, true-peak max and clip LEDs. **Reset on play** does
the same automatically each time the transport starts. You can also right-click a tile to reset
just that source. Settings, per-tile views and the window size are saved in the project.

## Build

```sh
cmake -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release   # or -G Xcode
cmake --build build -j
```

- JUCE is taken from `~/JUCE` by default (`-DJUCE_DIR=...` to change).
- Plugins are copied to `~/Library/Audio/Plug-Ins/VST3` (`-DAM_COPY_PLUGINS=OFF` to disable).
- `-DAM_FORMATS="VST3;AU"` also builds AU. Note that only VST3 receives the Reaper track name.
- `build/AMTests_artefacts/Release/AMTests`: loudness checks against EBU Tech 3341/3342,
  true-peak and shared-bus round-trip tests.
- `build/AMPreview_artefacts/Release/AMPreview <dir>`: renders the monitor UI with simulated
  relays to PNGs (useful for UI work without opening Reaper).

## How it works

```
 AM Relay (audio thread)  --memcpy-->  shared memory bus  <--poll every 10 ms--  AM Monitor analysis thread
   label, colour, heartbeat           64 slots x stereo ring                     per-source analyzers -> UI @ 30 fps
```

- The bus is a named shared-memory region (`/slm_ambus_v2`, about 33 MB). Because it is shared
  memory, relays and the monitor also find each other when Reaper runs plugins in separate or
  bridged processes.
- Each relay owns one slot: a lock-free single-writer ring of about 1.36 s at 48 kHz, plus a
  label, colour, heartbeat, generation counter and a ring of per-block timeline records (used
  to align virtual-track members). The relay's realtime cost is one `memcpy`
  per block.
- All analysis (K-weighting, gating histograms, true-peak, FFT, waveform buckets) runs on the
  monitor's background thread, so loudness keeps integrating while its window is closed.
- A relay that disappears goes "offline" after 3 s, and its slot is reused after 10 s.
  Duplicating a track or FX gives the copy a new identity automatically.

## Notes and limitations

- **Anticipative FX processing**: Reaper renders tracks ahead of time, so the monitor's display
  can lead playback by up to about 200 ms. This does not affect the loudness values. For tight
  visual sync, disable anticipative FX on the monitored tracks (Track > Performance options) or
  globally (Preferences > Buffering).
- Relays publish up to two channels (mono or stereo). Multichannel tracks publish only their
  first two channels.
- Up to 64 relays at a time. Each monitor instance is independent, so you can open several.
- A relay whose track is not being processed shows as "idle". The monitor fills its timeline
  with silence so it stays aligned with the other sources in linked views.
