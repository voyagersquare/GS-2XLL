# GS-2XLL — Portable Sampling Workstation & MIDI Sequencer Emulation

**GS-2XLL** is a faithful native **C++20 / JUCE 8** (VST3 & Standalone) hardware emulation of the classic **Akai MPC500** portable sampling workstation and MIDI sequencer, featuring a photorealistic 3D hardware user interface modeled and studio-rendered in **Blender 4.0 (Cycles)**.

![GS-2XLL Hardware Render](assets/ui/full_preview.png)

---

## Hardware Emulation Specifications

### Sound Generator & Sampler
- **32-Voice Polyphonic Stereo Sampler** running at **16-bit / 44.1 kHz** linear resolution.
- **Memory Architecture**: Emulated **16 MB standard RAM** (switchable to **128 MB EXM128** expansion in `MODE + PAD 8 [OTHER]`) plus **5 MB Internal Flash ROM** preloaded with a 24-sample factory boom-bap drum, chord, bass, and percussion kit across Banks A & B.
- **24 Programs × 48 Pad Assignments** (12 velocity- & pressure-sensitive pads × 4 Pad Banks `A`, `B`, `C`, `D`).
- **Up to 4-Way Sample Layering & Velocity Switching** per pad (per-layer Sample, Level, Tune, and Velocity Window).
- **Per-Voice 2-Pole Resonant Low-Pass Filter** (Cytomic ZDF State-Variable Filter with Cutoff, Resonance, Velocity-to-Filter, and real-time Q-Link modulation).
- **Amplitude Envelope**: Attack, Decay (`STRT` / `END` modes), Play Mode (`ONE SHOT` / `NOTE ON`), Voice Overlap (`POLY` / `MONO`), and **32 Mute Groups** (hi-hat / chop choking).

### Sampling & Sample Editing (`RECORD` & `TRIM`)
- **Live Audio Sampling & Resampling (`MODE + PAD 4 [RECORD]`)**: Capture audio from Stereo L/R, Mono L, Mono R external inputs (with `REC GAIN` knob & threshold trigger) or internal **MAIN OUT Resampling**.
- **Sample Editing (`MODE + PAD 5 [TRIM]`)**: Non-graphical numeric Start, End, Loop Point, Loop ON/OFF, audition shortcuts (`PAD 9 PLAY ALL`, `PAD 10 PLAY LOOP`, `PAD 11 PLAY TO`, `PAD 12 PLAY FROM`), plus destructive DSP tools: **Normalize**, **Reverse**, **Discard**, **Extract**, and **Time Stretch**.
- **Akai MPC File Compatibility (`.PGM`, `.MID`/`.SEQ`, `.WAV`)**:
  - **Akai `.PGM` (MPC500 / MPC1000 / MPC2500 `MPC1000 PGM 1.00`, 10,756 bytes)**: Load and save complete drum programs (4 layers/pad, velocity ranges, tuning, filter, envelope, mute groups, FX sends, MIDI note map, Q-Link slider) with automatic companion 16-bit/44.1 kHz `.WAV` loading and export.
  - **96 PPQ Multi-Track Sequences (`.MID` / `.SEQ`)**: Import and export 48-track sequences preserving tempo, time signature, track names, MIDI channels, velocities, and durations.
  - **WAV / AIFF / FLAC Import & 16-bit WAV Export**: Load via `MODE + PAD 2 [LOAD]`, drag-and-drop audio files directly onto any pad, or right-click any pad. Save via `MODE + PAD 3 [SAVE]`.

### Pattern Sequencer & Performance
- **96 PPQ Pattern-Based Sequencer**: **99 Sequences**, **48 Tracks per Sequence** (`DRUM` / `MIDI` across 16 MIDI channels), up to **100,000 events**, **20 Songs** (up to 250 steps per song + Song-to-Sequence conversion).
- **Real-Time & Step-Time Workflow**: `REC`, `OVER DUB`, real-time pad `ERASE` (hold `ERASE/UNDO` + pad during playback), `SHIFT + UNDO`, `STEP EDIT` (`MODE + PAD 11`), `SEQ EDIT` (`MODE + PAD 10` — Quantize, Transpose, Shift Timing, Velocity, Insert/Delete Bars, Copy/Clear).
- **Timing Correct & MPC Swing**: Quantize `OFF`, `1/8`, `1/8(3)`, `1/16`, `1/16(3)`, `1/32`, `1/32(3)` with **50%–75% MPC Swing** and Shift Timing.
- **Performance Tools**: `FULL LEVEL`, `12 LEVELS` (12-step progressive Level or semitone Tuning across all 12 pads), `NOTE REPEAT` (locked to Timing Correct & Swing), `TAP TEMPO`, `TRACK MUTE` (48 tracks across 4 banks), `METRONOME` (Count-in, Play/Rec click), and real-time **Q-Link Slider** (`MODE + PAD 1 [SLIDER]` + `AFTER` button for Filter Cutoff, Tuning, or Level).
- **MIDI & Host Sync (`MODE + PAD 7 [MIDI/SYNC]`)**: Internal, MIDI Master/Slave, and DAW VST3 Host Tempo/Transport Sync, plus MIDI In/Out routing.

### Onboard Effects (`MODE + PAD 9 [EFFECT]`)
- **Two Independent Stereo Multi-FX Processors (`FX1` & `FX2`)** with tempo-sync and `FX1 → FX2` serial send routing:
  - `CHORUS`, `FLANGER`, `BIT GRUNGER`, `4-BAND EQ`, `COMPRESSOR`, `PHASE SHIFTER`, `TREMOLO`, `FLYING PAN`, `REVERB`, `DELAY`.
- **Master Stereo Effect Bus**: Simultaneous **4-Band Parametric Master EQ** and **Master Stereo Compressor** ahead of the `MAIN VOLUME` output stage.

---

## Blender 3D UI Pipeline (`blender/`)

The hardware chassis and every control sprite are procedurally modeled and Cycles-rendered from Blender 4.0:
- [`blender/gs2xll_hardware.blend`](blender/gs2xll_hardware.blend) — Full editable 3D hardware scene (exact 266mm × 177mm chassis proportions, knurled rotary knobs, ribbed aluminum DATA jog wheel with concave finger dimple, 4-way cursor keys, 12 beveled rubber pads, Q-Link fader, and piano-black LCD visor).
- [`blender/layout_spec.py`](blender/layout_spec.py) — Single source of truth for normalized control coordinates shared with C++ (`Source/UI/LayoutMetrics.h`).
- [`blender/generate_silkscreen.py`](blender/generate_silkscreen.py) — Generates the 3000×2000 UV-mapped top-panel silkscreen decal.
- [`blender/generate_gs2xll_ui.py`](blender/generate_gs2xll_ui.py) — Rebuilds `.blend` and renders all PNG assets into `assets/ui/`.

To regenerate the Blender renders:
```bash
blender --background --python blender/generate_gs2xll_ui.py
```

---

## Building the Native C++ / JUCE 8 Project (VST3 & Standalone)

### Prerequisites
- CMake ≥ 3.22, C++20 compiler (GCC/Clang/MSVC), Ninja or Make
- On Linux: `libasound2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libgl1-mesa-dev libglu1-mesa-dev`

### Configure & Build
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```
JUCE 8.0.8 is fetched automatically via CMake `FetchContent` (or pass `-DJUCE_DIR=/path/to/JUCE` to use a local checkout).

Build outputs:
- **Standalone App**: `build/GS2XLL_artefacts/Release/Standalone/GS-2XLL`
- **VST3 Plugin**: `build/GS2XLL_artefacts/Release/VST3/GS-2XLL.vst3`

---

## Quick Controls & Keyboard Shortcuts

| Input | Action |
|---|---|
| `Z X C` / `A S D` / `Q W E` / `1 2 3` | Trigger Pads `1–3` / `4–6` / `7–9` / `10–12` |
| `Space` | Play Start / Stop |
| `Arrow Keys` | Cursor Navigation (`< ^ v >`) |
| `+` / `-` or Mouse Scroll on DATA Wheel | Increment / Decrement Selected LCD Field |
| Drag & Drop `.wav`/`.aif`/`.flac` onto Pad | Load Sample Directly to Pad |
| Right-Click any Pad | Open Native Sample File Browser |
| `MODE` + `PAD 1..12` | Enter Hardware Modes (`SLIDER`, `LOAD`, `SAVE`, `RECORD`, `TRIM`, `PROGRAM`, `MIDI/SYNC`, `OTHER`, `EFFECT`, `SEQ EDIT`, `STEP EDIT`, `SONG`) |