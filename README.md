# JasonPark Pitch-01 — Feelghood Edition  (v1.2)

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
| **KEY** | C … B (12) | C | Tonic of the scale. Changing KEY or SCALE immediately rewrites the 12 note switches to that key+scale |
| **SCALE** | Chromatic · Major · Minor · Pentatonic | Major | Scale used to quantise the detected pitch |
| **PIANO KEYBOARD** (1 octave) | 7 white keys C D E F G A B + 5 black keys C# D# F# G# A# on top (drives note0..note11) | C Major: C D E F G A B on, black keys off | Real piano layout. Changing KEY/SCALE auto-selects that key+scale; clicking any key toggles it alone (e.g. switch F# on in C Major). Lit white key = ivory/gold glow, lit black key = amber/gold indicator; unlit = dark slate / matte black. Black keys hit-test first |
| **A4** | 430 – 450 Hz (step 1 Hz, 0.1 Hz stored) | 440 Hz | Reference pitch for the note → Hz mapping |
| **RETUNE SPEED** | 0 – 400 ms | **50 ms** (red default mark) | 0 ms = hard tune (instant), larger = gentle natural correction. `0` means the correction reaches the target on the first control hop (~0.3 ms smoother). Ctrl/Cmd + click = 0, double click = 50 |
| **HUMANIZE** | 0 – 100 % | **0 %** (red default mark) | On a **sustained** note the correction is slowed down progressively (up to ×4 time constant) and its depth eased (to 74 %), so the natural breath / intonation drift is kept instead of sounding robotic. The onset of a note stays fast |
| **FLEX / VIBRATO** | −12 … +12 dB (0 = natural) | **0 dB** (red default mark) | Gain on the fast pitch component (the vibrato band above ~3 Hz): +12 dB = ×2 depth, −12 dB = ×0.5. The slow pitch (drift) is always corrected |
| **FORMANT** | −4 … +4 st | **0 st** (red default mark) | Fine formant shift (grain read-rate ×2^(st/12)) |
| **FORMANT PRESERVE** (parameter `formantPreserve`, default **on**) | on / off | on | On: within ±2 semitones (the pitch-correction range) the grains are copied without resampling, so formants stay put; the part of a Transpose beyond ±2 st is resampled (see §5). Off: the whole shift is resampled and formants follow the pitch |
| **TRANSPOSE** (`transpose`, ±12 st) | −12 … +12 st | 0 st | Transposes the target |
| ~~MIX~~ | — | — | **Removed from the panel** — the engine is always 100 % wet (the legacy `mix` APVTS parameter stays only so old sessions load; its value is ignored) |
| **BYPASS** | OFF / ON (black rotary switch) | OFF (active, red jewel lit) | Bit-exact delayed dry signal, wet engine idle |
| **LOW-LATENCY** | OFF / ON (black rotary switch) | ON (green LED lit) | On: latency = 1.25 periods of the band's lowest note; Off: 2 periods (more headroom, longer grain support) |

**Knob gestures** — every knob: **Ctrl (Cmd) + left click = 0**, **double click = printed
default** (50 / 0 / 0 / 0 — the default numeral & tick are printed in RED on
the gold plate). Ctrl+click uses a formal `beginChangeGesture` →
`setValueNotifyingHost` → `endChangeGesture` on the APVTS parameter.

The **four knobs** (RETUNE SPEED · HUMANIZE · FLEX / VIBRATO · FORMANT) are evenly
spaced (220 design px: x = 310 / 530 / 750 / 970) and symmetric about the panel
centre; their captions and the BYPASS / LOW-LATENCY captions sit right above the
top tick numerals / OFF-ON labels (6–10 px gap).

### v1.2 engine fixes (flutter / quality surgery after real Cubase listening)

* **Flutter root cause (fixed): epoch peak-picking** — v1.1 chose each input pitch
  mark as the *highest waveform peak* within ±0.3 period. On a formant vowel the
  waveform has several near-equal lobes per period (F1 ringing) and their heights
  drift with vibrato, so the mark hopped between lobes: measured on a source-filter
  vowel (glottal pulse → F1..F4, ±28 ¢ drift, ±18 ¢ vibrato, breath) the v1.1
  output had **56 phase slips in 2 s (up to 119° per period) and a 102-cent
  p10–p90 pitch spread at +0.35 st** — the audible "떨림". v1.2 locks each mark by
  **normalised cross-correlation** with the previous epoch (integer lag) and
  refines to the nearest waveform peak (parabolic sub-sample). Same signal now:
  **0 phase slips, 18–19 cent spread at every shift** (0 / +0.35 / −0.50 / +1.5 /
  +3.0 st).
* **YIN period jitter (fixed): 5-frame median + octave guard + light smoothing** —
  the detected period used to wobble every hop (1.33 ms), which directly wobbled
  the grain spacing. A 5-frame median with an octave-jump guard (re-anchors after
  4 outliers) and a 2.5 ms 1-pole now drives the shifter.
* **Dry/wet gate chatter (fixed): Schmitt trigger + 80 ms hangover** — v1.1 closed
  the gate on the first frame with CMND > 0.45 or a 4 kHz share > 45 %, so a real
  vocal's ambiguous frames flickered dry↔wet every few ms (the "같이 섞여서 나오는
  느낌"). v1.2 opens at CMND < 0.30, **coasts on the last pitch for 80 ms** on
  ambiguous frames, and closes only on a *confirmed sibilant* (2 consecutive hops:
  > 45 % above 4 kHz AND < 30 % below 1.2 kHz AND CMND ≥ 0.55), 20 ms of silence or
  80 ms of ambiguity. Test: a 60 ms ambiguous gap inside a vowel → v1.1 opened the
  gate twice (chatter 1, voiced 0.952), v1.2 once (0 chatter, voiced 1.000).
* **Always 100 % wet — MIX knob removed** — no dry/wet mix in the DSP any more;
  the delayed dry signal passes only while the voiced gate is closed (unvoiced /
  sibilant) or BYPASS is ON. Dry leak at the input pitch in the vowel tests:
  −59 … −63 dB (the residual is only the finite-window DFT floor).
* **AM envelope ripple (2–40 Hz, peak-to-peak dB, AGC-flattened vowel)** — v1.1:
  0.68 / **1.09** / 0.53 / 0.43 / 0.21 dB at 0 / +0.35 / −0.50 / +1.5 / +3.0 st;
  v1.2: **0.18 / 0.26 / 0.31 / 0.43 / 0.23 dB** (all < 0.5 dB).
* **Unity-gain servo slowed to 0.25 s** — the fast 60/100 ms servo of v1.1 was
  inside the 2–40 Hz warble band; the same 1:1 RMS trim now runs at 0.25 s
  (measured RMS error ≤ 0.06 dB on the standard tones, ≤ 0.19 dB on the vowel).
* **UI** — MIX knob removed (4 knobs, symmetric), captions moved right above the
  top tick numerals / OFF-ON labels, whitespace removed around the switch labels;
  the BYPASS / LOW-LATENCY pointers and the red active jewel were re-verified:
  **bypass OFF → pointer on OFF (225°) + red jewel lit (corrector active)**,
  **bypass ON → pointer on ON (315°)**; **low-latency ON → pointer on ON + green
  LED**; the labels sit exactly on the 225° / 315° pointer rays.

### v1.1 engine fixes (still in)

* **Click-free attack** — the dry→wet gate opens through a 6 ms cosine soft-engage
  ramp; the first (onset-clamped) grains no longer carry a truncated-window DC
  estimate (the grain mean is always taken over the complete natural window);
  bypass changes are smoothed (5 ms). Measured: silence → sudden voiced
  sine / vocal-like burst onset max sample step is **1.00–1.09× the signal's own
  step** (was **19×** before = audible pop); re-onset after a gap 1.01×; bypass →
  active switch 0.98×.
* **Unity gain (input = output)** — the overlap-add wet is a true weighted
  average (`acc / wsum`) and a slow RMS servo matches the wet RMS to the
  (delayed) input RMS. Measured steady-state **RMS error ≤ 0.06 dB** for 0 / +2 /
  −3 / +5 st on sine and complex tones. (Peak: sine ≤ +0.5 dB; complex tones
  −1.3 … −1.5 dB, the crest-factor rebalancing of formant-preserved PSOLA.)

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
      │        not sibilant (4 kHz share > 0.45 AND 1.2 kHz share < 0.30 AND CMND > 0.55), f in band
      │      → voicing gate (Schmitt trigger): opens on a voiced frame, coasts on the
      │        last pitch for an 80 ms hangover on ambiguous frames, closes only on a
      │        confirmed sibilant (2 hops), 20 ms of silence or 80 ms of ambiguity
      │
      ├─► control update every 64-sample hop (1.33 ms @ 48 kHz):
      │      YIN period → 5-frame median + octave guard + 2.5 ms 1-pole smoothing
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
             interpolation) of the input around an epoch p: the latest tracked input
             pitch mark ≤ q = o − D − max(0, ρ−1)·S/2.  A new mark is found by
             normalised cross-correlation of the previous epoch's waveform template
             (integer lag within ±22 % of one period) and refined to the nearest
             waveform peak (parabolic sub-sample) — no peak-picking.
             window: COLAs Hann of support S = 2·tg (or a raised-cosine trapezoid of
             support D − 4 when 2·tg does not fit); each grain's weighted mean is removed
             (zero-mean grain → no DC leakage when hop ≠ input period; the mean is
             always taken over the complete natural window, even for an onset grain
             whose first samples were already in the past)
             overlap-add into a ring; wet = acc / Σw (weighted average), gated by a
             6 ms cosine soft-engage ramp; ALWAYS 100 % wet (no mix):
             out = dryDc + engage·ws·(wetGain·wet − dryDc),  ws = clamp(Σw, 0, 1)
             (dryDc = delayed DC-blocked input — passes only while the gate is closed)
             wetGain = SLOW unity-gain RMS servo (sqrt(dry² EMA / wet² EMA), 0.25 s) → 1:1
```

**Why it is transparent when a note is already in tune:** the grain marks land on
the input period peaks (`o = p + D`) and the Hann-windowed copies with hop = input
period sum to the identical waveform; measured error of an in-tune note against the
delayed input is **−42 … −95 dB**.

**Voiced / unvoiced protection gate (v1.2):** voice is shifted while the Schmitt
gate is open. A *confirmed sibilant* (`ㅅ/ㅊ/ㅍ`: > 45 % of the energy above 4 kHz,
< 30 % below 1.2 kHz, and an aperiodic frame CMND ≥ 0.55 — 2 consecutive hops) and
white noise close the gate and pass as the untouched dry signal (measured residual
exactly **0.0**, bit-identical to dry); an ambiguous in-band consonant / breath
frame coasts on the last pitch for up to **80 ms** instead of chattering dry/wet.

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

**261 checks, 0 failures** (zig Clang 22, `-O2 -Wall -Wextra` → 0 errors, 0 warnings):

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
| 9 | TRANSPOSE ±7 / ±5 / ±12 st, A4 442 Hz, always 100 % wet, bypass | +7 → 329.63 Hz, −5 → 164.81, +12 → 440.00, −12 → 110.00; A4=442 ref in tune passes, A4=440 pulls 442→440; always wet: output 261.63 Hz, input-pitch leak **−88.9 dB**; bypass bit-exact |
| 10 | measured latency + in-tune transparency (8 band/mode combos) | lag = reported (±1 smp); in-tune max error **−42 … −95 dB** |
| 11 | NaN / Inf recovery, DC | all finite, recovers to 220.00 Hz; DC 0.3 in → 1.7e−14 out; zero-mean shifted tone DC **1.1e−9** |
| 12 | block-size invariance (1 … 1024 samples) + stereo | pass |
| 13 | synthetic vocal phrase (glides, vibrato, sibilants) | settles to ±4 cents inside the humanize depth; sibilant bursts untouched |
| 14 | CPU: stereo, 10 s @ 48 kHz | **≈ 2 % of one core** (≈ 47× real time) — single-thread zig -O2 build, rough estimate |
| 15 | **attack transient** (silence → sine / vocal-like burst, hard tune, retune 50 ms, transpose +5, Low-Latency OFF, gap re-onset, bypass→active) | onset max sample step **1.00–1.09×** the signal's own max step (click-free); re-onset 1.01×; bypass switch 0.98× |
| 16 | **unity gain** (0 / +2 / −3 / +5 st; sine + complex tone) | output RMS == input RMS within **±0.06 dB** (limit ±0.3); peak −0.06 … +0.50 dB (sine), −1.3 … −1.4 dB (complex, formant-preserved PSOLA crest) |
| 17 | **vocal quality** — source-filter vowel (glottal pulse → F1..F4; ±28 ¢ drift @0.35 Hz, ±18 ¢ vibrato @5.3 Hz, breath noise, AGC envelope) at 0 / +0.35 / −0.50 / +1.5 / +3.0 st | AM envelope ripple (2–40 Hz) **0.18 / 0.26 / 0.31 / 0.43 / 0.23 dB** (all < 0.5; v1.1 was 0.68 / 1.09 / 0.53 / 0.43 / 0.21); **0 phase slips** (v1.1: 68 total, 56 at +0.35 st, up to 119°/period); **0 gate chatter**; pitch p10–p90 17–20 ¢ (v1.1: 102 ¢ at +0.35 st); dry leak −59 … −63 dB; RMS 1:1 within 0.2 dB; finite, DC ~ 0 |
| 17a | vocal range 150–450 Hz: D3 (146.8 Hz) and A4 (440 Hz), in tune / +0.35 st | AM ripple 0.13–0.29 dB, 0 phase slips, 0 chatter, pitch p10–p90 13–14 ¢ (v1.1 also passed these two pitches; the v1.1 flutter hit hardest around A3 220 Hz) |
| 17b | vowel + 90 ms sibilant burst; vowel + 60 ms ambiguous in-band noise gap | burst interior bit-identical to dry, vowel 220 Hz before/after; ambiguous gap: gate openings **1** (chatter 0), voiced 1.000 (v1.1: 2 openings, voiced 0.952) |

---

## 4. UI preview

`downloads/jasonpark_pitch01_ui_preview_v3.png` (2560 × 1200) — rendered by
`tools/make_preview.py` from the same design grid (1280 × 600) and the same
coordinates the editor uses (`Source/PluginEditor.h`). State shown: Alto·Tenor,
C Major, A4 = 440 Hz, detected A4 +12 ¢ → target A4, shift −12.0 ¢, latency
11.4 ms / 547 smp, **defaults** RETUNE 50 ms, HUMANIZE 0 %, FLEX/VIBRATO 0 dB,
FORMANT 0 st (4 knobs, symmetric, pointers on the RED default numerals, no MIX),
BYPASS OFF (pointer on the OFF label, red jewel lit), LOW-LATENCY ON (pointer on
the ON label, green LED lit), C-major white keys lit.

UI style (v1.2): bold dark-engraved sans text on the gold plate (#16120c with a
pale lower highlight), four WA-2A style black bakelite pointer knobs (x = 310 /
530 / 750 / 970 design px) with brushed silver centre caps + white indicator
lines + black fine tick rings, captions 6–10 px above the top tick numerals,
black bakelite rotary OFF/ON switches whose white pointer bar lies on the exact
225° (OFF) / 315° (ON) rays of the engraved labels, and a real 1-octave piano
keyboard (7 white keys + 5 overlapping black keys).

Tooling (all under `tools/`, reproducible):

```
python3 tools/build_faceplate.py     # Resources/panel_bg.png (2048 x 960 gold faceplate)
python3 tools/make_preview.py        # downloads/jasonpark_pitch01_ui_preview_v3.png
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
* **Formant-preserved transposes** keep the spectral envelope in place, which also
  means harmonic amplitudes are rebalanced (complex-tone peak −1.3 … −1.5 dB while
  RMS is matched to ±0.06 dB); with FORMANT PRESERVE off the shift is a clean
  resample and the peak error is +0.07 dB.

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
│   ├── toggle_lever.png            (v1.0 chrome toggle lever sprite, no longer used)
│   └── signature_dark.png          Jasonpark script autograph
├── tests/dsp_test.cpp              261-check numeric verification harness
└── tools/
    ├── build_faceplate.py          faceplate builder (gold ramp, screws, engraved text, WA-2A dials)
    └── make_preview.py             UI preview renderer (mirrors the editor: piano keys, WA-2A knobs, rotary switches)
```
