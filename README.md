# JasonPark Pitch-01 — Feelghood Edition

**Ultra-low-latency real-time vocal pitch corrector for Windows (VST3, 64-bit).**
100 % clean-room design and code — only public-domain DSP standards (YIN / CMND pitch
detection, TD-PSOLA grain pitch shifting) and an original JUCE 8.0.4 implementation
written for this project. No third-party pitch-correction code, trademarks or UI
assets are used.

Antique brushed-gold "Feelghood" faceplate in the exact tone family of
**JasonPark EQ-01 / Peak-01** (same gold ramp, median metal RGB ≈ 176, 151, 97;
dark recessed bezels, black hex-socket screws, `Jasonpark` script + red
`FEELGHOOD EDITION` engraving).

---

## 1. Features

| Control | Range | Default | Meaning |
|---|---|---|---|
| **INPUT TYPE** | Soprano · Alto·Tenor · Low Male · Instrument | Alto·Tenor | Pitch-search band (see the latency table) |
| **KEY** | C … B (12) | C | Tonic of the scale |
| **SCALE** | Chromatic · Major · Minor · Pentatonic | Major | Scale used to quantise the detected pitch |
| **12-note keyboard** | C … B, 12 individual Remove/Bypass switches | all on | Turns any note off as a target (e.g. disable F# to stop snapping to it). Active keys are gold/amber lit; keys that are off or outside the current scale are dark |
| **A4** | 430 – 450 Hz (step 1 Hz, 0.1 Hz stored) | 440 Hz | Reference pitch for the note → Hz mapping |
| **RETUNE SPEED** | 0 – 400 ms | 20 ms | 0 ms = hard tune (instant), larger = gentle natural correction. `0` means the correction reaches the target on the first control hop (~0.3 ms smoother) |
| **HUMANIZE** | 0 – 100 % | 35 % | On a **sustained** note the correction is slowed down progressively (up to ×4 time constant) and its depth eased (to 74 %), so the natural breath / intonation drift is kept instead of sounding robotic. The onset of a note stays fast |
| **FLEX / VIBRATO** | −12 … +12 dB (0 = natural) | 0 dB | Gain on the fast pitch component (the vibrato band above ~3 Hz): +12 dB = ×2 depth, −12 dB = ×0.5. The slow pitch (drift) is always corrected |
| **FORMANT** | −4 … +4 st | 0 st | Fine formant shift (grain read-rate ×2^(st/12)) |
| **FORMANT PRESERVE** (parameter `formantPreserve`, default **on**) | on / off | on | On: within ±2 semitones (the pitch-correction range) the grains are copied without resampling, so formants stay put; the part of a Transpose beyond ±2 st is resampled (see §5). Off: the whole shift is resampled and formants follow the pitch |
| **TRANSPOSE** (`transpose`, ±12 st) | −12 … +12 st | 0 st | Transposes the target |
| **MIX** | 0 – 100 % | 100 % | Linear dry/wet mix (50 % is exactly 0.5·dry + 0.5·wet, verified to 3e−8) |
| **BYPASS** | on / off | off (active) | Bit-exact delayed dry signal, wet engine idle |
| **LOW-LATENCY** | on / off | on | On: latency = 1.25 periods of the band's lowest note; Off: 2 periods (more headroom, longer grain support) |

The OLED display shows: detected note (e.g. **A4**), cents read-out and a
−50…+50 cent needle bar, **TARGET** note, the **IN TUNE** pill, a scrolling
**pitch trace** (amber = detected cents, green = corrected cents), **SHIFT**,
**LATENCY** (ms / samples as reported to the DAW), **DETECT** Hz, **CONF** bar and
the **VOICED** lamp. A red jewel lamp lights while the corrector is active (not
bypassed), and a green LED shows LOW-LATENCY mode.

---

## 2. DSP architecture (all in `Source/PitchDsp.h`, 100 % 64-bit `double`)

```
input ─► DC blocker (25 Hz TPT high-pass, double)
      │        └─► ring buffer (harmonic interpolation read)
      │
      ├─► analysis frame (window = 8/11/14/14 ms for Soprano/Alto·Tenor/Low Male/Instrument)
      │      YIN difference function d(τ) = Σ (x − x_τ)²  computed by FFT cross-correlation
      │      of the newest W samples with the frame (radix-2 double FFT, 128…2048 pts)
      │      → CMND (cumulative mean normalised difference)
      │      → first dip below 0.15, else global minimum; parabolic sub-sample refinement
      │      → voiced if: RMS > −65 dBFS, frame "settled", cmndMin < 0.30,
      │        not sibilant (4 kHz band energy share ≤ 0.45), f in band
      │      → voicing hangover 20 ms; instant drop on sibilant / cmnd > 0.45
      │
      ├─► control update every 64-sample hop (1.33 ms @ 48 kHz):
      │      m = 69 + 12·log2(f0 / A4ref)  → nearest allowed note (key/scale × noteMask)
      │      → 1-pole pitch-centre split at 3 Hz:  mSlow = LP(m),  pVib = clamp(m − mSlow, ±0.8 st)
      │      → Humanize: sustain ramp (starts after 0.10 s, full at 0.40 s)
      │            τ_eff = τ_retune · (1 + 3·h),   depth = 1 / (1 + 0.35·h)
      │      → tuneTarget = target + transpose − mSlow ;  tuneApplied += (tuneTarget − tuneApplied)·α
      │      → shift = tuneApplied + (g_v − 1)·pVib ,  g_v = 2^(vibratoDb/12)
      │      → output MIDI = mSlow + shift → grain hop tg = sr / f_out
      │      → grain read-rate ρ:  formant ON:  ρ = 2^((shift − clamp(shift,±2))/12)
      │                             formant OFF: ρ = 2^(shift/12);  × 2^(formantShift/12)
      │
      └─► TD-PSOLA shifter (per sample):
             grain marks spaced tg; each grain is a windowed copy (read-rate ρ, Hermite
             interpolation) of the input around a waveform epoch p selected as the latest
             input period peak ≤ q = o − D − max(0, ρ−1)·S/2
             window: Hann of support S = 2·tg (or a raised-cosine trapezoid of support
             D − 4 when 2·tg does not fit); each grain's weighted mean is removed
             (zero-mean grain → no DC leakage when hop ≠ input period)
             overlap-add into a ring; output = dry + mix·ws·(wet − dry)
```

**Why it is transparent when a note is already in tune:** the grain marks land on
the input period peaks (`o = p + D`) and the Hann-windowed copies with hop = input
period sum to the identical waveform; measured error of an in-tune note against the
delayed input is **−42 … −95 dB**.

**Voiced / unvoiced protection gate:** voice is only shifted while the detector
reports a voiced frame. Sibilants (`ㅅ/ㅊ/ㅍ`, 4 kHz+ noise bursts ≥ 45 % energy share),
breath and white noise drop the voicing **immediately** (no hangover) and pass as
the untouched dry signal; measured residual during a sibilant burst / pure noise
is exactly **0.0** (bit-identical to dry).

### Measured latency (reported with `setLatencySamples`)

Low-Latency **ON** = ⌈1.25 · sr / f_min⌉ samples; OFF = 2 · ⌈sr / f_min⌉, where f_min
is the band's lowest note (Soprano 196 Hz, Alto·Tenor 110 Hz, Low Male 82 Hz,
Instrument 55 Hz):

| Input Type | f_min | ON @48 kHz | OFF @48 kHz | ON @44.1 kHz |
|---|---|---|---|---|
| Soprano | 196 Hz | **307 smp = 6.40 ms** | 490 smp = 10.21 ms | 225 smp = 5.10 ms |
| Alto·Tenor | 110 Hz | **547 smp = 11.40 ms** | 874 smp = 18.21 ms | 402 smp = 9.12 ms |
| Low Male | 82 Hz | **733 smp = 15.27 ms** | 1172 smp = 24.42 ms | 538 smp = 12.20 ms |
| Instrument | 55 Hz | **1092 smp = 22.75 ms** | 1746 smp = 36.38 ms | 803 smp = 18.21 ms |

The latency was **measured** by cross-correlating output vs. input of in-tune
sine tones (see tests §10): the correlation peak lands on the reported sample
index (±1 sample). The shift itself is applied causally: for a shifted note the
new waveform starts at the same latency and slides its read point within one
input period (documented TD-PSOLA behaviour).

The latency also updates (and is re-reported) when INPUT TYPE or LOW-LATENCY
change.

---

## 3. Verification (`tests/dsp_test.cpp`, pure C++, no JUCE)

```
zig c++ -std=c++20 -O2 -Wall -Wextra -I Source tests/dsp_test.cpp -o Pitch01DspTest && ./Pitch01DspTest
```

or with CMake: `cmake -B build -DJASONPARK_BUILD_TESTS=ON && cmake --build build --target Pitch01DspTest`

**175 checks, 0 failures** (zig Clang 22, `-O2 -Wall -Wextra` → 0 errors, 0 warnings):

| § | Test | Result |
|---|---|---|
| 1 | scale masks (Chromatic/Major/Minor/Pentatonic, key transposition, note mask) | pass |
| 2 | YIN/CMND detection accuracy, 100–800 Hz sine + complex tones (62 signals) | worst error **0.68 cents** (limit 5) |
| 3 | quantisation Major / Minor / Pentatonic / Chromatic + individual note removal | pass |
| 4 | RETUNE SPEED: 0 ms hard tune vs 200 ms glide | 0 ms: half & 90 % at first voiced hop (0.0 ms); 200 ms: half 136 ms, 90 % 457 ms; measured output 220.000 Hz |
| 5 | HUMANIZE | step after 1.2 s sustain: τ 88.5 ms (0 %) → **248.1 ms (100 %), ×2.80**; onset half 40.0 ms both (not slowed); slow drift ±12 ¢ @0.4 Hz residual **2.30 → 5.44 cents** |
| 6 | voiced / unvoiced gate | sibilant noise, white noise, sibilant burst inside a voiced note: max |out − dry| = **0.000**; voiced 220.00 Hz before/after |
| 7 | FLEX / VIBRATO −12 / 0 / +12 dB | 25.1 / 46.7 / 90.0 cents for a ±50-cent input |
| 8 | FORMANT preserve + fine shift | input centroid 790.8 Hz; transpose +5 st: ON 951.1 vs OFF 1055.9 Hz; +2 st (pure PSOLA range): ON 799.7 vs OFF 887.9 Hz; ON +4 st 1137.7, ON −4 st 762.8 Hz |
| 9 | TRANSPOSE ±7 / ±5 / ±12 st, A4 442 Hz, mix 50 %, bypass | +7 → 329.63 Hz, −5 → 164.81, +12 → 440.00, −12 → 110.00; A4=442 ref in tune passes, A4=440 pulls 442→440; mix 50 % max dev 3e−8; bypass bit-exact |
| 10 | measured latency + in-tune transparency (8 band/mode combos) | lag = reported (±1 smp); in-tune max error **−42 … −95 dB** |
| 11 | NaN / Inf recovery, DC | all finite, recovers to 220.00 Hz; DC 0.3 in → 1.7e−14 out; zero-mean shifted tone DC **1.1e−9** |
| 12 | block-size invariance (1 … 1024 samples) + stereo | pass |
| 13 | synthetic vocal phrase (glides, vibrato, sibilants) | settles to ±4 cents inside the humanize depth; sibilant bursts untouched |
| 14 | CPU: stereo, 10 s @ 48 kHz | **2.5–2.8 % of one core** (≈ 36–40× real time) — single-thread zig -O2 build, rough estimate |

---

## 4. UI preview

`downloads/jasonpark_pitch01_ui_preview.png` (2560 × 1200) — rendered by
`tools/make_preview.py` from the same design grid (1280 × 600) and the same
coordinates the editor uses (`Source/PluginEditor.h`). State shown: Alto·Tenor,
C Major, A4 = 440 Hz, detected A4 +12 ¢ → target A4, shift −12.0 ¢, latency
11.4 ms / 547 smp, RETUNE 20 ms, HUMANIZE 35 %, FLEX/VIBRATO 0 dB, FORMANT 0 st,
MIX 100 %, BYPASS off (red jewel lit), LOW-LATENCY on (green LED lit), C-major
keys lit.

Tooling (all under `tools/`, reproducible):

```
python3 tools/build_faceplate.py     # Resources/panel_bg.png (2048 x 960 gold faceplate)
python3 tools/make_preview.py        # downloads/jasonpark_pitch01_ui_preview.png
```

---

## 5. Notes & known limits

* **Large transposes and formant preservation** — grain-copy PSOLA cannot create
  harmonics that are absent in the source, so a large Transpose is split: the
  ±2 semitones around the corrected pitch stay pure grain copy (formants untouched),
  the rest is taken by resampling the grain (formants follow that part, like a
  classic harmoniser). With FORMANT PRESERVE off the whole shift is resampled.
* **Transpose down is limited by the latency floor** — the output period cannot
  exceed the latency buffer (D − 4 samples), so very low notes cannot be shifted
  down a full octave (e.g. Low Male at 82 Hz with ON: min output ≈ 65.8 Hz).
* **Shifted notes slide** — the first grain of a note is placed exactly D samples
  after its input epoch; when the pitch is shifted the read point re-aligns within
  one input period, which is the normal TD-PSOLA behaviour.
* **Humanize** acts on sustained notes (ramp 0.10 → 0.40 s); note onsets always use
  the plain RETUNE SPEED.
* **No MIDI side-chain** in this version: key/scale/notes are set on the panel.

---

## 6. Build

* **Windows (local)**: double-click `build_vst3.bat` (CMake + Visual Studio, JUCE
  8.0.4 is fetched by CMake's FetchContent). Output:
  `build/JasonPark_Pitch-01_artefacts/Release/VST3/JasonPark Pitch-01.vst3` and a
  Standalone target.
* **GitHub Actions**: `.github/workflows/build-vst3.yml` runs
  `ci/build_windows.ps1` on `windows-latest` and uploads
  `dist/JasonPark_Pitch-01_VST3_Windows_x64.zip`.
* Copy `JasonPark Pitch-01.vst3` to `C:\Program Files\Common Files\VST3\`.
* JUCE module requirements: `juce_audio_utils`, `juce_audio_processors`, `juce_dsp`.

## 7. Files

```
scratch/vst3-pitch-01/
├── CMakeLists.txt                  JUCE 8.0.4 CMake project (VST3 + Standalone + optional DSP test)
├── build_vst3.bat                  Windows one-click build helper
├── ci/build_windows.ps1            CI build script (VS detection, build, zip)
├── .github/workflows/build-vst3.yml
├── Source/
│   ├── PitchDsp.h                  the complete DSP engine (juce-free, 64-bit double)
│   ├── PluginProcessor.h/.cpp      APVTS parameters, latency reporting, UI readings
│   └── PluginEditor.h/.cpp         gold faceplate editor + live OLED + 12-key keyboard
├── Resources/
│   ├── panel_bg.png                2048 x 960 antique-gold faceplate (built by tools/build_faceplate.py)
│   ├── toggle_lever.png            chrome toggle lever sprite
│   └── signature_dark.png          Jasonpark script autograph
├── tests/dsp_test.cpp              175-check numeric verification harness
└── tools/
    ├── build_faceplate.py          faceplate builder (gold ramp, screws, dials, knobs)
    └── make_preview.py             UI preview renderer (mirrors the editor)
```
