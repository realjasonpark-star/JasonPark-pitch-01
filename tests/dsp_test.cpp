//==============================================================================
//  JasonPark Pitch-01 — numeric DSP verification (pure C++, no JUCE needed)
//
//  Build & run:
//    zig c++ -std=c++20 -O2 -Wall -Wextra -I Source tests/dsp_test.cpp -o dsp_test && ./dsp_test
//
//  Everything is measured on the real streaming engine (Source/PitchDsp.h):
//    pitch detection (YIN/CMND), scale quantisation, retune speed, humanize,
//    unvoiced / sibilant protection, natural vibrato, formant preservation,
//    transpose, reference pitch, bypass (always 100 % wet, no mix), transpose/latency clamp,
//    measured latency (samples / ms) per Input Type and Low-Latency mode,
//    NaN/Inf/DC safety, block-size invariance and 1-core CPU load,
//    and a source-filter vowel quality suite (AM envelope ripple 2-40 Hz, period phase
//    slips, gate chatter, dry leak, pitch stability, RMS 1:1).
//==============================================================================

#include "PitchDsp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace jpitch;

static int gPass = 0, gFail = 0;

static void check (bool ok, const std::string& name)
{
    if (ok) { ++gPass; }
    else    { ++gFail; std::printf ("  [FAIL] %s\n", name.c_str()); }
}

static double midiToHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }
static double centsBetween (double a, double b) { return 1200.0 * std::log2 (a / b); }

//==============================================================================
// signal helpers
//==============================================================================

static std::vector<float> makeSine (double f, double sr, double sec, double amp = 0.5, double ph0 = 0.0)
{
    const size_t n = (size_t) std::llround (sec * sr);
    std::vector<float> v (n);
    for (size_t i = 0; i < n; ++i)
        v[i] = (float) (amp * std::sin (2.0 * kPi * f * (double) i / sr + ph0));
    return v;
}

/** Harmonic complex tone: sum_{k=1..nh} (amp / k) sin(2 pi k f t + k*k*0.7). */
static std::vector<float> makeComplex (double f, double sr, double sec, int nh = 6, double amp = 0.4)
{
    const size_t n = (size_t) std::llround (sec * sr);
    std::vector<float> v (n, 0.0f);
    for (int k = 1; k <= nh; ++k)
    {
        const double a = amp / (double) k;
        const double ph = 0.7 * (double) (k * k);
        for (size_t i = 0; i < n; ++i)
            v[i] += (float) (a * std::sin (2.0 * kPi * (double) k * f * (double) i / sr + ph));
    }
    return v;
}

/** Sine whose pitch contour is given by midiAt(i). Phase is continuous. */
template <typename Fn>
static std::vector<float> makePitched (Fn midiAt, double sr, double sec, double amp = 0.5)
{
    const size_t n = (size_t) std::llround (sec * sr);
    std::vector<float> v (n);
    double ph = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double f = midiToHz (midiAt ((double) i / sr));
        v[i] = (float) (amp * std::sin (ph));
        ph += 2.0 * kPi * f / sr;
    }
    return v;
}

static std::vector<float> makeNoise (size_t n, uint32_t seed, double amp)
{
    std::vector<float> v (n);
    uint32_t s = seed;
    for (size_t i = 0; i < n; ++i)
    {
        s = s * 1664525u + 1013904223u;
        const double u = ((double) (s >> 8) / 16777216.0) * 2.0 - 1.0;
        v[i] = (float) (amp * u);
    }
    return v;
}

/** Sibilant-like band noise: second difference of white noise (energy above ~4 kHz). */
static std::vector<float> makeSibilant (double sr, double sec, double amp = 0.5)
{
    const size_t n = (size_t) std::llround (sec * sr);
    const std::vector<float> w = makeNoise (n + 8, 0xC0FFEEu, 1.0);
    std::vector<float> v (n, 0.0f);
    // RBJ high-pass 4 kHz (Q 0.707) so the burst really lives in the sibilant band
    const double w0 = 2.0 * kPi * 4000.0 / sr, cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * 0.70710678);
    const double a0 = 1.0 + alpha;
    const double b0 = (1.0 + cw) * 0.5 / a0, b1 = -(1.0 + cw) / a0, b2 = (1.0 + cw) * 0.5 / a0;
    const double a1 = -2.0 * cw / a0, a2 = (1.0 - alpha) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const double x = w[i + 4];
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        v[i] = (float) (amp * y);
    }
    return v;
}

//==============================================================================
// streaming runner: captures the output plus the published control values once per hop
//==============================================================================
struct RunResult
{
    std::vector<float> out;
    std::vector<float> outCents;      // per hop (64 samples)
    std::vector<float> inCents;
    std::vector<int>   target;
    std::vector<int>   voiced;
    std::vector<double> shift;
};

struct Runner
{
    PitchCorrectorDsp dsp;
    double sr = 48000.0;
    int band = kAltoTenor;
    bool lowLatency = true;

    void init (double sampleRate, int inputType, bool lowLat = true)
    {
        sr = sampleRate;
        band = inputType;
        lowLatency = lowLat;
        dsp.prepare (sr);
        dsp.configure (inputType, lowLat);
    }

    RunResult run (const std::vector<float>& in, const Parameters& pIn, int numCh = 1, int blockSize = 64)
    {
        Parameters p = pIn;
        p.inputType = band;
        p.lowLatency = lowLatency;
        const int hop = 64;
        RunResult r;
        r.out.assign (in.size(), 0.0f);
        std::vector<float> bufL (blockSize), bufR (blockSize);
        for (size_t off = 0; off < in.size(); off += (size_t) blockSize)
        {
            const int n = (int) std::min<size_t> ((size_t) blockSize, in.size() - off);
            for (int i = 0; i < n; ++i)
            {
                bufL[(size_t) i] = in[off + (size_t) i];
                bufR[(size_t) i] = (numCh == 2) ? in[off + (size_t) i] : 0.0f;
            }
            float* ch[2] = { bufL.data(), bufR.data() };
            dsp.processBlock (ch, numCh, n, p);
            for (int i = 0; i < n; ++i)
            {
                r.out[off + (size_t) i] = bufL[(size_t) i];
            }
            if (n == hop)
            {
                r.outCents.push_back ((float) dsp.getOutputCents());
                r.inCents.push_back ((float) dsp.getCents());
                r.target.push_back (dsp.getTargetMidi());
                r.voiced.push_back (dsp.isVoiced() ? 1 : 0);
                r.shift.push_back (dsp.getAppliedShiftSemis());
            }
        }
        return r;
    }
};

/** Reference implementation of the engine's 25 Hz first-order TPT DC blocker. */
static std::vector<float> dcBlockRef (const std::vector<float>& in, double sr)
{
    const double g = std::tan (kPi * 25.0 / sr), G = g / (1.0 + g);
    double s = 0.0;
    std::vector<float> out (in.size());
    for (size_t i = 0; i < in.size(); ++i)
    {
        const double x = in[i];
        const double v = (x - s) * G;
        const double lp = v + s;
        s = lp + v;
        out[i] = (float) (x - lp);
    }
    return out;
}

/** Dry reference of the engine: the 25 Hz DC-blocked input delayed by the latency D
    (what the output must be while the voicing gate is closed / unvoiced). */
static std::vector<float> dryDelayedRef (const std::vector<float>& in, int D, double sr)
{
    const std::vector<float> dry = dcBlockRef (in, sr);
    std::vector<float> out (in.size(), 0.0f);
    for (size_t i = 0; i < in.size(); ++i)
        out[i] = (i >= (size_t) D) ? dry[i - (size_t) D] : 0.0f;
    return out;
}

/** Frequency of a sine-like segment from upward zero crossings (linear interpolation). */
static double measureHz (const std::vector<float>& x, size_t a, size_t b, double sr)
{
    if (b > x.size()) b = x.size();
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = a + 1; i < b; ++i)
    {
        if (x[i - 1] <= 0.0f && x[i] > 0.0f)
        {
            const double t = (double) (i - 1) + (0.0 - (double) x[i - 1]) / ((double) x[i] - (double) x[i - 1]);
            if (first < 0.0) first = t;
            last = t;
            ++count;
        }
    }
    if (count < 3 || last <= first) return 0.0;
    return (double) (count - 1) / ((last - first) / sr);
}

/** RMS of a segment. */
static double rmsOf (const std::vector<float>& x, size_t a, size_t b)
{
    if (b > x.size()) b = x.size();
    double e = 0.0;
    for (size_t i = a; i < b; ++i) e += (double) x[i] * (double) x[i];
    return std::sqrt (e / (double) std::max<size_t> (1, b - a));
}

static double dbfs (double v) { return 20.0 * std::log10 (std::max (v, 1e-30)); }

static int makeLatency (int inputType, double sr, bool lowLat);

/** Magnitude at frequency f over a Hann-windowed segment (direct DFT). */
static double goertzelMag (const std::vector<float>& x, size_t a, size_t len, double f, double sr)
{
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (size_t i = 0; i < len; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) (len - 1));
        const double s = (double) x[a + i] * w;
        const double ang = 2.0 * kPi * f * (double) i / sr;
        re += s * std::cos (ang);
        im -= s * std::sin (ang);
        wsum += w;
    }
    return 2.0 * std::sqrt (re * re + im * im) / wsum;
}

/** Fundamental of a harmonic tone: fine peak search of the direct DFT magnitude around fGuess. */
static double measureFundamental (const std::vector<float>& x, size_t a, size_t len, double fGuess, double sr)
{
    double bestF = fGuess, bestM = -1.0;
    for (double f = fGuess * 0.92; f <= fGuess * 1.08; f += fGuess * 0.0025)
    {
        const double m = goertzelMag (x, a, len, f, sr);
        if (m > bestM) { bestM = m; bestF = f; }
    }
    // fine pass
    const double f0 = bestF, step = fGuess * 0.0025;
    for (double f = f0 - step; f <= f0 + step; f += step * 0.1)
    {
        const double m = goertzelMag (x, a, len, f, sr);
        if (m > bestM) { bestM = m; bestF = f; }
    }
    return bestF;
}

/** Energy-weighted spectral centroid measured on the harmonics k*f0 (kmin..kmax). */
static double harmonicCentroid (const std::vector<float>& x, size_t a, size_t len, double f0, double sr,
                                int kmin, int kmax)
{
    double num = 0.0, den = 0.0;
    for (int k = kmin; k <= kmax; ++k)
    {
        const double f = f0 * (double) k;
        if (f > 0.45 * sr) break;
        const double m = goertzelMag (x, a, len, f, sr);
        num += f * m * m;
        den += m * m;
    }
    return (den > 0.0) ? num / den : 0.0;
}

static bool allFinite (const std::vector<float>& x)
{
    for (float v : x) if (! std::isfinite (v)) return false;
    return true;
}

//==============================================================================
// individual tests
//==============================================================================

static Parameters defaultParams()
{
    Parameters p;
    p.key = 0; p.scale = kMajor; p.noteMask = 0xFFFu;
    p.retuneMs = 10.0; p.humanize = 0.0; p.vibratoDb = 0.0;
    p.formantPreserve = true; p.formantShiftSt = 0.0;
    p.refPitchHz = 440.0; p.transposeSt = 0; p.lowLatency = true;
    p.bypass = false;
    return p;
}

static void testScaleMasks()
{
    std::printf ("[1] scale masks\n");
    check (scaleMask (0, kChromatic) == 0xFFFu, "C chromatic = 12 notes");
    check (scaleMask (0, kMajor) == 0xAB5u, "C major mask");             // C D E F G A B = 1+4+16+32+128+512+2048 = 0xAB5
    check (scaleMask (9, kMinor) == 0xAB5u, "A minor mask equals C major pitch classes");
    check (scaleMask (0, kMinor) == 0x5ADu, "C minor mask");             // C D Eb F G Ab Bb
    check (scaleMask (0, kPentatonic) == 0x295u, "C pentatonic mask");   // C D E G A
    check (scaleMask (2, kMajor) == 0xAD6u, "D major mask");             // D E F# G A B C#
    check (__builtin_popcount (scaleMask (7, kMajor)) == 7, "G major has 7 notes");
    check (__builtin_popcount (scaleMask (3, kPentatonic)) == 5, "Eb pentatonic has 5 notes");
}

//------------------------------------------------------------------------------
static void testPitchDetection (double sr)
{
    std::printf ("[2] YIN / CMND pitch detection accuracy (100 Hz .. 800 Hz, sine + complex)\n");
    struct Case { int band; double hz; };
    const Case cases[] = {
        // Alto / Tenor band: 110 .. 800 Hz
        { kAltoTenor, 110.0 }, { kAltoTenor, 130.81 }, { kAltoTenor, 146.83 }, { kAltoTenor, 196.0 },
        { kAltoTenor, 220.0 }, { kAltoTenor, 261.63 }, { kAltoTenor, 329.63 }, { kAltoTenor, 392.0 },
        { kAltoTenor, 440.0 }, { kAltoTenor, 523.25 }, { kAltoTenor, 659.26 }, { kAltoTenor, 784.0 },
        // Soprano band: 196 .. 1100 Hz
        { kSoprano, 200.0 }, { kSoprano, 329.63 }, { kSoprano, 440.0 }, { kSoprano, 659.26 },
        { kSoprano, 880.0 }, { kSoprano, 1046.5 },
        // Low Male band: 82 .. 500 Hz  (100 Hz .. 800 Hz sweep spans Low Male + Alto/Tenor)
        { kLowMale, 82.41 }, { kLowMale, 100.0 }, { kLowMale, 110.0 }, { kLowMale, 146.83 },
        { kLowMale, 220.0 }, { kLowMale, 329.63 }, { kLowMale, 493.88 },
        // Instrument band: 55 .. 1500 Hz
        { kInstrument, 55.0 }, { kInstrument, 82.41 }, { kInstrument, 110.0 }, { kInstrument, 440.0 },
        { kInstrument, 880.0 }, { kInstrument, 1480.0 },
    };

    double worstCents = 0.0;
    int tested = 0;
    for (const auto& c : cases)
    {
        for (int kind = 0; kind < 2; ++kind)
        {
            const std::vector<float> sig = (kind == 0) ? makeSine (c.hz, sr, 0.45)
                                                       : makeComplex (c.hz, sr, 0.45, 6, 0.3);
            Runner run; run.init (sr, c.band, true);
            Parameters p = defaultParams(); p.scale = kChromatic;
            RunResult r = run.run (sig, p);

            // average the detected pitch over the last 150 ms (target note + inCents/100 = detected MIDI)
            double sumMidi = 0.0; int cnt = 0;
            const size_t startHop = (size_t) ((0.30 * sr) / 64.0);
            for (size_t h = startHop; h < r.outCents.size(); ++h)
            {
                if (! r.voiced[h]) continue;
                sumMidi += (double) r.target[h] + (double) r.inCents[h] / 100.0;
                ++cnt;
            }
            const double detected = midiToHz (cnt > 0 ? sumMidi / (double) cnt : 0.0);
            const double err = std::fabs (centsBetween (detected, c.hz));
            worstCents = std::max (worstCents, err);
            char name[128];
            std::snprintf (name, sizeof name, "detect %.2f Hz %s (band %d) err %.2f cents", c.hz,
                           kind == 0 ? "sine" : "complex", c.band, err);
            check (cnt > 10 && err < 5.0 && allFinite (r.out), name);
            ++tested;
        }
    }
    std::printf ("    %d signals, worst error %.2f cents (limit 5.0)\n", tested, worstCents);
}

//------------------------------------------------------------------------------
static void testScaleQuantisation (double sr)
{
    std::printf ("[3] scale quantisation (Major / Minor / Pentatonic / Chromatic / individual note remove)\n");
    auto targetFor = [&] (double midiIn, uint32_t mask, int key, int scale) -> int
    {
        Runner run; run.init (sr, kAltoTenor, true);
        Parameters p = defaultParams(); p.key = key; p.scale = scale; p.noteMask = mask;
        const std::vector<float> sig = makeSine (midiToHz (midiIn), sr, 0.40);
        RunResult r = run.run (sig, p);
        return r.target.back();
    };

    // C major: C(60) D(62) E(64) F(65) G(67) A(69) B(71)
    check (targetFor (60.35, 0xFFF, 0, kMajor) == 60, "C4 +35 cents -> C4");
    check (targetFor (61.40, 0xFFF, 0, kMajor) == 62, "C#4 +40 cents in C major -> D4 (nearest allowed)");
    check (targetFor (62.10, 0xFFF, 0, kMajor) == 62, "D4 +10 cents -> D4");
    check (targetFor (66.30, 0xFFF, 0, kMajor) == 67, "F#4 +30 cents in C major -> G4");
    check (targetFor (64.75, 0xFFF, 0, kMajor) == 65, "E4 +75 cents -> F4 (closer than E)");

    // A minor (key A, minor): A B C D E F G -> pitch classes 9,11,0,2,4,5,7
    check (targetFor (68.60, 0xFFF, 9, kMinor) == 69, "G#4 +60 cents in A minor -> A4");
    check (targetFor (70.55, 0xFFF, 9, kMinor) == 71, "Bb4 +55 cents in A minor -> B4");

    // C pentatonic: C D E G A (no F, no B)
    check (targetFor (65.20, 0xFFF, 0, kPentatonic) == 64, "F4+20c in C pentatonic -> E4");
    check (targetFor (65.80, 0xFFF, 0, kPentatonic) == 67, "F4+80c in C pentatonic -> G4");
    check (targetFor (71.10, 0xFFF, 0, kPentatonic) == 72, "B4+10c in C pentatonic -> C5");

    // chromatic: nearest semitone
    check (targetFor (60.55, 0xFFF, 0, kChromatic) == 61, "C4+55c chromatic -> C#4");
    check (targetFor (60.45, 0xFFF, 0, kChromatic) == 60, "C4+45c chromatic -> C4");

    // D major: D E F# G A B C# (pitch classes 2,4,6,7,9,11,1)
    check (targetFor (64.40, 0xFFF, 2, kMajor) == 64, "E4+40c in D major -> E4");
    check (targetFor (65.70, 0xFFF, 2, kMajor) == 66, "F4+70c in D major -> F#4");

    // individual note removal (noteMask): remove E (bit 4) in C major
    const uint32_t noE = 0xFFFu & ~(1u << 4);
    check (targetFor (64.20, noE, 0, kMajor) == 65, "E4 disabled in C major, E4+20c -> F4");
    check (targetFor (64.05, noE, 0, kMajor) == 65, "E4 disabled, E4+5c -> F4");
    const uint32_t noEF = 0xFFFu & ~((1u << 4) | (1u << 5));
    check (targetFor (64.30, noEF, 0, kMajor) == 62, "E and F disabled, E4+30c -> D4");
    // disabling every note = no target at all
    {
        Runner run; run.init (sr, kAltoTenor, true);
        Parameters p = defaultParams(); p.noteMask = 0u;
        RunResult r = run.run (makeSine (midiToHz (60.4), sr, 0.4), p);
        check (r.target.back() == 0 && std::fabs (r.shift.back()) < 1e-12, "all notes disabled -> no target, zero shift");
    }
}

//------------------------------------------------------------------------------
struct ConvMetrics { double onsetMs = -1, halfMs = -1, ninetyMs = -1; };

/** Feeds a tone at (note + offsetCents); measures how the corrected output pitch converges.
    stepAtSec < 0 : from the note onset (outCents starts at offsetCents and settles to 0).
    stepAtSec > 0 : after a long sustain the input jumps by stepCents (outCents starts at
                    stepCents after the jump and settles to 0). */
static ConvMetrics convergence (double sr, const Parameters& pIn, double noteMidi, double offsetCents,
                                double sec = 1.2, double stepAtSec = -1.0, double stepCents = 0.0)
{
    Runner run; run.init (sr, kAltoTenor, pIn.lowLatency);
    Parameters p = pIn;
    const double base = noteMidi + offsetCents / 100.0;
    std::vector<float> sig = makePitched ([&] (double t)
    {
        const bool after = (stepAtSec > 0.0) && (t >= stepAtSec);
        return base + (after ? stepCents / 100.0 : 0.0);
    }, sr, sec);
    RunResult r = run.run (sig, p);

    ConvMetrics m;
    const double hopSec = 64.0 / sr;
    auto firstBelow = [&] (size_t hFrom, double threshold) -> double
    {
        for (size_t h = hFrom; h < r.outCents.size(); ++h)
            if (r.voiced[h] && std::fabs ((double) r.outCents[h]) <= threshold) return (double) h * hopSec;
        return -1.0;
    };

    if (stepAtSec < 0.0)
    {
        size_t hStart = 0;
        for (size_t h = 0; h < r.voiced.size(); ++h) if (r.voiced[h]) { hStart = h; break; }
        const double t0 = (double) hStart * hopSec;
        m.onsetMs = t0 * 1000.0;
        const double tH = firstBelow (hStart, std::fabs (offsetCents) * 0.5);
        const double t90 = firstBelow (hStart, std::fabs (offsetCents) * 0.10);
        m.halfMs = (tH >= 0.0) ? (tH - t0) * 1000.0 : -1.0;
        m.ninetyMs = (t90 >= 0.0) ? (t90 - t0) * 1000.0 : -1.0;
    }
    else
    {
        // step response after a long sustain: time constant estimated from the 80 % -> 20 % decay
        // (after the input jump the detector needs a few ms to see it, so start at 80 %)
        const size_t h0 = (size_t) (stepAtSec / hopSec);
        size_t h80 = h0;
        for (; h80 < r.outCents.size(); ++h80)
            if (r.voiced[h80] && std::fabs ((double) r.outCents[h80]) >= 0.8 * std::fabs (stepCents)) break;
        const double t80 = (double) h80 * hopSec;
        const double t20 = firstBelow (h80, std::fabs (stepCents) * 0.20);
        if (t20 >= 0.0)
        {
            const double tau = (t20 - t80) / std::log (4.0);
            m.halfMs = tau * 1000.0;
            m.ninetyMs = tau * std::log (10.0) * 1000.0;
        }
    }
    return m;
}

static void testRetuneSpeed (double sr)
{
    std::printf ("[4] Retune Speed (0 ms hard tune vs 200 ms slow glide)\n");
    {
        Parameters p = defaultParams(); p.retuneMs = 0.0;
        const ConvMetrics m = convergence (sr, p, 57.0, 40.0);
        std::printf ("    0 ms  : half %.1f ms, 90%% %.1f ms\n", m.halfMs, m.ninetyMs);
        check (m.halfMs >= 0.0 && m.halfMs <= 8.0, "retune 0 ms: half-way in <= 8 ms (hard tune)");
        check (m.ninetyMs >= 0.0 && m.ninetyMs <= 18.0, "retune 0 ms: 90 % in <= 18 ms");
    }
    {
        Parameters p = defaultParams(); p.retuneMs = 200.0;
        const ConvMetrics m = convergence (sr, p, 57.0, 40.0, 2.0);
        std::printf ("    200 ms: half %.1f ms, 90%% %.1f ms\n", m.halfMs, m.ninetyMs);
        // exponential with tau = 200 ms: half = 138.6 ms, 90 % = 460.5 ms
        check (m.halfMs > 90.0 && m.halfMs < 200.0, "retune 200 ms: half-way in 90..200 ms");
        check (m.ninetyMs > 330.0 && m.ninetyMs < 600.0, "retune 200 ms: 90 % in 330..600 ms");
    }
    // audio-level confirmation: output frequency of the hard-tuned tone reaches the target
    {
        Parameters p = defaultParams(); p.retuneMs = 0.0; p.scale = kChromatic;
        Runner run; run.init (sr, kAltoTenor, true);
        const double fIn = midiToHz (57.40);
        RunResult r = run.run (makeSine (fIn, sr, 0.8), p);
        const double fOut = measureHz (r.out, (size_t) (0.5 * sr), (size_t) (0.8 * sr), sr);
        const double err = centsBetween (fOut, 220.0);
        std::printf ("    measured audio output: %.3f Hz (target 220.000, %+.2f cents)\n", fOut, err);
        check (std::fabs (err) < 4.0, "retune 0 ms: audio output at A3 within 4 cents");
    }
}

//------------------------------------------------------------------------------
/** Step response time constant of the applied correction (shift) after a sustained note's
    pitch steps by stepCents at t = sustainSec.  Uses the published shift, which is the
    retune smoother output itself (no detector-dynamics or vibrato-split side effects). */
static double stepTauMs (double sr, const Parameters& pIn, double noteMidi, double offsetCents,
                         double sustainSec, double stepCents)
{
    Runner run; run.init (sr, kAltoTenor, pIn.lowLatency);
    std::vector<float> sig = makePitched ([&] (double t)
    {
        return noteMidi + (offsetCents + (t >= sustainSec ? stepCents : 0.0)) / 100.0;
    }, sr, sustainSec + 1.6);
    RunResult r = run.run (sig, pIn);
    const double hopSec = 64.0 / sr;
    const size_t h0 = (size_t) (sustainSec / hopSec);
    if (h0 < 2 || h0 >= r.shift.size()) return -1.0;
    const double s0 = r.shift[h0 - 2];
    const double sEnd = r.shift.back();
    const double delta = sEnd - s0;
    if (std::fabs (delta) < 1e-9) return -1.0;
    auto progress = [&] (size_t h) { return (r.shift[h] - s0) / delta; };
    size_t h20 = h0; while (h20 < r.shift.size() && progress (h20) < 0.2) ++h20;
    size_t h80 = h20; while (h80 < r.shift.size() && progress (h80) < 0.8) ++h80;
    if (h20 >= r.shift.size() || h80 >= r.shift.size()) return -1.0;
    return ((double) (h80 - h20) * hopSec) / std::log (4.0) * 1000.0;   // 20 % -> 80 % = tau * ln 4
}

static void testHumanize (double sr)
{
    std::printf ("[5] Humanize (sustained note: slower correction, drift kept; onset stays fast)\n");

    // (a) step response after a 1.2 s sustain: humanize slows the time constant
    Parameters p0 = defaultParams(); p0.retuneMs = 60.0; p0.humanize = 0.0;
    Parameters p1 = p0; p1.humanize = 100.0;
    const double tau0 = stepTauMs (sr, p0, 57.0, 30.0, 1.2, 20.0);
    const double tau1 = stepTauMs (sr, p1, 57.0, 30.0, 1.2, 20.0);
    std::printf ("    step after 1.2 s sustain (time constant τ): humanize 0%% %.1f ms | humanize 100%% %.1f ms (ratio %.2fx)\n",
                 tau0, tau1, tau0 > 0 ? tau1 / tau0 : 0.0);
    check (tau0 > 45.0 && tau0 < 110.0, "humanize 0%: 60 ms retune -> τ 45..110 ms");
    check (tau1 > 2.2 * tau0, "humanize 100%: sustained-note correction is > 2.2x slower");
    check (tau1 > 140.0, "humanize 100%: τ > 140 ms (slow)");

    // (b) onset stays fast even with humanize 100% (the slowdown only eases in on a sustained note)
    const ConvMetrics o0 = convergence (sr, p0, 57.0, 40.0);
    const ConvMetrics o1 = convergence (sr, p1, 57.0, 40.0);
    std::printf ("    onset: humanize 0%% half %.1f ms | humanize 100%% half %.1f ms\n", o0.halfMs, o1.halfMs);
    check (o1.halfMs < o0.halfMs * 1.6 + 4.0, "humanize 100%: note onset is NOT slowed down");

    // (c) slow natural drift (0.4 Hz, ±12 cents) on a sustained note: humanize keeps more of it
    auto driftResidual = [&] (double hum) -> double
    {
        Parameters p = defaultParams(); p.retuneMs = 20.0; p.humanize = hum; p.scale = kChromatic;
        Runner run; run.init (sr, kAltoTenor, true);
        std::vector<float> sig = makePitched ([&] (double t)
        {
            return 57.0 + (25.0 + 12.0 * std::sin (2.0 * kPi * 0.4 * t)) / 100.0;
        }, sr, 4.5);
        RunResult r = run.run (sig, p);
        // after 1.5 s: measure the residual oscillation of the output pitch around its mean
        const double hopSec = 64.0 / sr;
        size_t h0 = (size_t) (1.5 / hopSec);
        double mean = 0.0; int cnt = 0;
        for (size_t h = h0; h < r.outCents.size(); ++h) { mean += r.outCents[h]; ++cnt; }
        mean /= (double) std::max (1, cnt);
        double amp = 0.0;
        for (size_t h = h0; h < r.outCents.size(); ++h) amp = std::max (amp, std::fabs ((double) r.outCents[h] - mean));
        return amp;   // cents, peak residual of the 12-cent slow drift
    };
    const double d0 = driftResidual (0.0);
    const double d100 = driftResidual (100.0);
    std::printf ("    slow drift (±12 cents @0.4 Hz): residual humanize 0%% %.2f cents | humanize 100%% %.2f cents\n", d0, d100);
    check (d0 < 2.5, "humanize 0%: slow drift corrected down to < 2.5 cents");
    check (d100 > 1.6 * d0 && d100 > 3.0, "humanize 100%: keeps clearly more of the natural drift");
}

//------------------------------------------------------------------------------
static void testUnvoicedProtection (double sr)
{
    std::printf ("[6] voiced / unvoiced protection gate (sibilant + high-band noise stays dry)\n");

    // (a) pure sibilant noise: never voiced, output == dry-delayed reference (gate closed)
    {
        const std::vector<float> noise = makeSibilant (sr, 0.6, 0.5);
        Parameters p = defaultParams(); p.retuneMs = 0.0; p.humanize = 0.0;
        Runner a; a.init (sr, kAltoTenor, true);
        RunResult ra = a.run (noise, p);
        const std::vector<float> ref = dryDelayedRef (noise, a.dsp.getLatencySamples(), sr);

        bool anyVoiced = false;
        for (int v : ra.voiced) anyVoiced |= (v != 0);
        double maxDiff = 0.0;
        for (size_t i = 0; i < noise.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::fabs (ra.out[i] - ref[i]));
        const double refRms = rmsOf (ra.out, (size_t) (0.2 * sr), (size_t) (0.5 * sr));
        std::printf ("    sibilant noise: voiced-anywhere=%d, max |out - dry| = %.3e (%.1f dB re signal)\n",
                     (int) anyVoiced, maxDiff, dbfs (maxDiff / std::max (1e-12, refRms)));
        check (! anyVoiced, "sibilant noise never opens the voiced gate");
        check (maxDiff < 1e-6 && allFinite (ra.out), "sibilant noise passes through untouched (0 distortion)");

        // raw white noise too
        const std::vector<float> white = makeNoise ((size_t) (0.4 * sr), 12345u, 0.4);
        Runner c; c.init (sr, kAltoTenor, true);
        RunResult rc = c.run (white, p);
        const std::vector<float> refW = dryDelayedRef (white, c.dsp.getLatencySamples(), sr);
        bool anyVoicedW = false;
        for (int v : rc.voiced) anyVoicedW |= (v != 0);
        double maxDiffW = 0.0;
        for (size_t i = 0; i < white.size(); ++i) maxDiffW = std::max (maxDiffW, (double) std::fabs (rc.out[i] - refW[i]));
        std::printf ("    white noise: voiced-anywhere=%d, max diff %.3e\n", (int) anyVoicedW, maxDiffW);
        check (! anyVoicedW && maxDiffW < 1e-6, "white noise stays dry");
    }

    // (b) voiced tone with a 100 ms sibilant burst in the middle
    {
        const double fIn = midiToHz (57.40);                      // A3 + 40 cents -> corrected to 220 Hz
        const size_t n = (size_t) (0.9 * sr);
        std::vector<float> sig (n);
        for (size_t i = 0; i < n; ++i) sig[i] = (float) (0.5 * std::sin (2.0 * kPi * fIn * (double) i / sr));
        const std::vector<float> sib = makeSibilant (sr, 0.10, 0.5);
        const size_t at = (size_t) (0.40 * sr);
        for (size_t i = 0; i < sib.size() && at + i < n; ++i) sig[at + i] = sib[i];

        Parameters p = defaultParams(); p.retuneMs = 0.0;
        Runner a; a.init (sr, kAltoTenor, true);
        RunResult ra = a.run (sig, p);
        const std::vector<float> ref = dryDelayedRef (sig, a.dsp.getLatencySamples(), sr);

        // middle 60 ms of the burst: output must equal the dry reference
        const size_t ba = at + (size_t) (0.02 * sr), bb = at + (size_t) (0.08 * sr);
        double maxDiff = 0.0, sigRms = 0.0;
        for (size_t i = ba; i < bb; ++i)
        {
            maxDiff = std::max (maxDiff, (double) std::fabs (ra.out[i] - ref[i]));
            sigRms += (double) ra.out[i] * (double) ra.out[i];
        }
        sigRms = std::sqrt (sigRms / (double) (bb - ba));
        std::printf ("    burst middle: max |wet - dry| = %.3e (%.1f dB below burst rms %.3f)\n",
                     maxDiff, dbfs (maxDiff / std::max (1e-12, sigRms)), sigRms);
        check (maxDiff < 1e-6, "sibilant burst interior passes dry untouched");

        // and the voiced parts still get corrected
        const double fOutBefore = measureHz (ra.out, (size_t) (0.25 * sr), (size_t) (0.39 * sr), sr);
        const double fOutAfter  = measureHz (ra.out, (size_t) (0.65 * sr), (size_t) (0.88 * sr), sr);
        std::printf ("    voiced output: before %.2f Hz, after %.2f Hz (target 220.00)\n", fOutBefore, fOutAfter);
        check (std::fabs (centsBetween (fOutBefore, 220.0)) < 6.0, "voiced part before burst corrected to A3");
        check (std::fabs (centsBetween (fOutAfter, 220.0)) < 6.0, "voiced part after burst corrected to A3");
    }
}

//------------------------------------------------------------------------------
static double vibratoDepthOfOutput (double sr, double vibratoDb)
{
    Parameters p = defaultParams(); p.retuneMs = 5.0; p.vibratoDb = vibratoDb; p.scale = kChromatic;
    Runner run; run.init (sr, kAltoTenor, true);
    // A3 (220 Hz) with ±50 cent vibrato at 5.5 Hz
    const std::vector<float> sig = makePitched ([&] (double t)
    {
        return 57.0 + (50.0 * std::sin (2.0 * kPi * 5.5 * t)) / 100.0;
    }, sr, 1.6);
    RunResult r = run.run (sig, p);
    const double hopSec = 64.0 / sr;
    const size_t h0 = (size_t) (0.6 / hopSec);
    double mn = 1e9, mx = -1e9;
    for (size_t h = h0; h < r.outCents.size(); ++h) { mn = std::min (mn, (double) r.outCents[h]); mx = std::max (mx, (double) r.outCents[h]); }
    return 0.5 * (mx - mn);      // peak deviation in cents
}

static void testVibrato (double sr)
{
    std::printf ("[7] Natural Vibrato (-12 / 0 / +12 dB -> x0.5 / x1 / x2 depth)\n");
    const double v0 = vibratoDepthOfOutput (sr, 0.0);
    const double vm = vibratoDepthOfOutput (sr, -12.0);
    const double vp = vibratoDepthOfOutput (sr, 12.0);
    std::printf ("    vibrato depth: -12 dB %.1f cents | 0 dB %.1f cents | +12 dB %.1f cents (input 50)\n", vm, v0, vp);
    check (v0 > 40.0 && v0 < 60.0, "vibrato 0 dB keeps the natural ±50 cent vibrato");
    check (vm > 19.0 && vm < 32.0, "vibrato -12 dB halves the depth (~25 cents)");
    check (vp > 85.0 && vp < 115.0, "vibrato +12 dB doubles the depth (~100 cents)");

    // audio-level check: zero-crossing period wobble is present with 0 dB
    Parameters p = defaultParams(); p.retuneMs = 5.0; p.vibratoDb = 0.0; p.scale = kChromatic;
    Runner run; run.init (sr, kAltoTenor, true);
    const std::vector<float> sig = makePitched ([&] (double t)
    {
        return 57.0 + (50.0 * std::sin (2.0 * kPi * 5.5 * t)) / 100.0;
    }, sr, 1.2);
    RunResult r = run.run (sig, p);
    check (allFinite (r.out) && rmsOf (r.out, (size_t) (0.6 * sr), (size_t) (1.1 * sr)) > 0.2, "vibrato output stable");
}

//------------------------------------------------------------------------------
static void testFormantPreservation (double sr)
{
    std::printf ("[8] Formant Preservation (ON: envelope stays, OFF: envelope follows pitch) + fine FORMANT shift\n");
    // harmonic complex, f0 = 220 Hz (A3, in tune), spectral envelope peaked at 700 Hz
    const double f0in = 220.0;
    const size_t n = (size_t) (1.2 * sr);
    std::vector<float> sig (n, 0.0f);
    for (int k = 1; k <= 40; ++k)
    {
        const double f = f0in * (double) k;
        if (f > 0.45 * sr) break;
        const double env = 1.0 / (1.0 + std::pow ((f - 700.0) / 150.0, 2.0)) + 0.15;
        const double a = 0.25 * env / std::sqrt ((double) k);
        const double ph = 0.37 * (double) (k * k);
        for (size_t i = 0; i < n; ++i)
            sig[i] += (float) (a * std::sin (2.0 * kPi * f * (double) i / sr + ph));
    }
    // normalize
    double pk = 0.0; for (float v : sig) pk = std::max (pk, (double) std::fabs (v));
    for (float& v : sig) v = (float) (v * 0.5 / pk);

    const size_t a = (size_t) (0.6 * sr), len = 16384;
    const double inCentroid = harmonicCentroid (sig, a, len, f0in, sr, 1, 30);

    auto outCentroid = [&] (bool preserve, double shiftSt, int transpose, double& outHz) -> double
    {
        Parameters p = defaultParams(); p.retuneMs = 5.0; p.scale = kChromatic; p.transposeSt = transpose;
        p.formantPreserve = preserve; p.formantShiftSt = shiftSt;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p);
        const double fOut = 220.0 * std::pow (2.0, (double) transpose / 12.0);
        outHz = measureFundamental (r.out, (size_t) (0.7 * sr), len, fOut, sr);
        return harmonicCentroid (r.out, (size_t) (0.7 * sr), len, fOut, sr, 1, 30);
    };
    double hzOn = 0, hzOff = 0, hzUp = 0, hzDown = 0, hzSmall = 0;
    const double cOn   = outCentroid (true,  0.0, 5, hzOn);
    const double cOff  = outCentroid (false, 0.0, 5, hzOff);
    const double cUp   = outCentroid (true,  4.0, 5, hzUp);
    const double cDown = outCentroid (true, -4.0, 5, hzDown);
    // within the +-2 st pitch-correction range the formant ON envelope must stay put
    const double cSmallOn = outCentroid (true, 0.0, 2, hzSmall);
    double hzTmp = 0;
    const double cSmallOff = outCentroid (false, 0.0, 2, hzTmp);

    std::printf ("    input centroid %.1f Hz (envelope peak 700 Hz)\n", inCentroid);
    std::printf ("    transpose +5 st -> output %.2f / %.2f Hz; centroid ON %.1f | OFF %.1f | ON+4st %.1f | ON-4st %.1f\n",
                 hzOn, hzOff, cOn, cOff, cUp, cDown);
    std::printf ("    transpose +2 st (pure PSOLA range) -> centroid ON %.1f | OFF %.1f\n", cSmallOn, cSmallOff);
    check (std::fabs (centsBetween (hzOn, 293.665)) < 8.0, "transpose +5: output fundamental 293.66 Hz");
    check (std::fabs (centsBetween (hzOff, 293.665)) < 8.0, "transpose +5 (formant OFF): output fundamental 293.66 Hz");
    check (cOn < cOff * 0.92, "formant ON keeps the envelope lower than OFF (no chipmunk shift)");
    check (std::fabs (cOn - inCentroid) / inCentroid < 0.25, "formant ON: envelope centroid within 25 % of the input");
    check (std::fabs (cSmallOn - inCentroid) / inCentroid < 0.06 && cSmallOn < cSmallOff * 0.97, "formant ON within +-2 st: envelope untouched (OFF follows pitch)");
    check (cUp > cOn * 1.10, "formant shift +4 st raises the envelope");
    check (cDown < cOn * 0.90, "formant shift -4 st lowers the envelope");
}

//------------------------------------------------------------------------------
static void testTransposeRefMixBypass (double sr)
{
    std::printf ("[9] Transpose / reference pitch / always 100%% wet (no mix) / bypass\n");

    // transpose
    for (int st : { 7, -5, 12, -12 })
    {
        Parameters p = defaultParams(); p.retuneMs = 5.0; p.scale = kChromatic; p.transposeSt = st;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (makeSine (220.0, sr, 1.0), p);
        const double fOut = measureHz (r.out, (size_t) (0.5 * sr), (size_t) (0.98 * sr), sr);
        const double want = 220.0 * std::pow (2.0, (double) st / 12.0);
        const double err = centsBetween (fOut, want);
        std::printf ("    transpose %+3d st: output %.2f Hz (want %.2f, %+.1f cents)\n", st, fOut, want, err);
        check (std::fabs (err) < 8.0 && allFinite (r.out), "transpose output frequency");
    }

    // reference pitch
    {
        Parameters p = defaultParams(); p.retuneMs = 5.0; p.scale = kChromatic; p.refPitchHz = 442.0;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (makeSine (442.0, sr, 0.9), p);
        const double fOut = measureHz (r.out, (size_t) (0.5 * sr), (size_t) (0.88 * sr), sr);
        std::printf ("    A4=442 ref, input 442 Hz: output %.2f Hz (no correction expected)\n", fOut);
        check (std::fabs (centsBetween (fOut, 442.0)) < 3.0, "A4 = 442 Hz: 442 Hz input stays at 442 Hz");

        Parameters p2 = defaultParams(); p2.retuneMs = 5.0; p2.scale = kChromatic; p2.refPitchHz = 440.0;
        Runner run2; run2.init (sr, kAltoTenor, true);
        RunResult r2 = run2.run (makeSine (442.0, sr, 0.9), p2);
        const double fOut2 = measureHz (r2.out, (size_t) (0.5 * sr), (size_t) (0.88 * sr), sr);
        std::printf ("    A4=440 ref, input 442 Hz: output %.2f Hz (pulled to 440)\n", fOut2);
        check (std::fabs (centsBetween (fOut2, 440.0)) < 4.0, "A4 = 440 Hz: 442 Hz input pulled down to 440 Hz");
    }

    // always 100 % wet: there is no dry/wet mix any more; a +3 st transpose must leave no
    // component at the input pitch and land exactly on the target note.
    {
        const double fIn = midiToHz (57.40);                 // A3 + 40 cents, transpose +3 st -> C4 (261.63 Hz)
        const std::vector<float> sig = makeSine (fIn, sr, 1.2);
        Parameters p = defaultParams(); p.retuneMs = 0.0; p.scale = kChromatic; p.transposeSt = 3;
        Runner a; a.init (sr, kAltoTenor, true);
        RunResult r = a.run (sig, p);
        const double fOut = 220.0 * std::pow (2.0, 3.0 / 12.0);      // 261.63 Hz
        const size_t wa = (size_t) (0.5 * sr), wl = (size_t) (0.5 * sr);
        const double mOut = goertzelMag (r.out, wa, wl, fOut, sr);
        const double mIn  = goertzelMag (r.out, wa, wl, fIn, sr);
        const double leakDb = 20.0 * std::log10 (std::max (1e-30, mIn) / std::max (1e-30, mOut));
        const double fMeas = measureHz (r.out, wa, wa + wl, sr);
        std::printf ("    always wet: output %.2f Hz (want %.2f), input-pitch leak %.1f dB\n", fMeas, fOut, leakDb);
        check (std::fabs (centsBetween (fMeas, fOut)) < 6.0, "always 100% wet: output pitch = target note");
        check (leakDb < -40.0, "always 100% wet: no dry (input pitch) component in the output");
    }

    // bypass: bit-exact delayed raw input
    {
        std::vector<float> sig = makeNoise ((size_t) (0.5 * sr), 777u, 0.5);
        Parameters p = defaultParams(); p.bypass = true;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p);
        const int D = run.dsp.getLatencySamples();
        bool exact = true;
        for (size_t i = 0; i < sig.size(); ++i)
        {
            const float expect = (i >= (size_t) D) ? sig[i - (size_t) D] : 0.0f;
            if (r.out[i] != expect) { exact = false; break; }
        }
        std::printf ("    bypass: D = %d samples, bit-exact = %d\n", D, (int) exact);
        check (exact, "bypass is the bit-exact input delayed by the reported latency");
    }
}

//------------------------------------------------------------------------------
static void testLatencyAndTransparency (double sr)
{
    std::printf ("[10] measured latency (cross-correlation) + in-tune transparency\n");
    struct Case { int band; const char* name; double hz; };
    const Case cases[] = {
        { kSoprano,    "Soprano",    440.0 },
        { kAltoTenor,  "Alto/Tenor", 220.0 },
        { kLowMale,    "Low Male",   110.0 },
        { kInstrument, "Instrument", 220.0 },
    };
    for (const auto& c : cases)
    {
        for (int ll = 0; ll < 2; ++ll)
        {
            const bool lowLat = (ll == 0);
            const std::vector<float> sig = makeSine (c.hz, sr, 1.2, 0.5);
            Parameters p = defaultParams(); p.lowLatency = lowLat; p.retuneMs = 5.0; p.scale = kChromatic;
            Runner run; run.init (sr, c.band, lowLat);
            RunResult r = run.run (sig, p);
            const int D = run.dsp.getLatencySamples();
            const std::vector<float> ref = dcBlockRef (sig, sr);

            // cross-correlation lag search around D
            const size_t a = (size_t) (0.6 * sr), len = (size_t) (0.4 * sr);
            int bestLag = 0; double bestCorr = -1e300;
            for (int lag = D - 40; lag <= D + 40; ++lag)
            {
                double acc = 0.0;
                for (size_t i = 0; i < len; ++i)
                {
                    const long src = (long) (a + i) - (long) lag;
                    if (src < 0) continue;
                    acc += (double) ref[(size_t) src] * (double) r.out[a + i];
                }
                if (acc > bestCorr) { bestCorr = acc; bestLag = lag; }
            }
            // transparency: out[n] vs reference[n - D]
            double maxErr = 0.0;
            for (size_t i = a; i < a + len; ++i)
                maxErr = std::max (maxErr, (double) std::fabs (r.out[i] - ref[i - (size_t) D]));
            const double ms = 1000.0 * (double) D / sr;
            std::printf ("    %-10s lowLat=%-3s D=%4d samples = %6.2f ms | measured lag %4d | in-tune max err %.4f (%.1f dB)\n",
                         c.name, lowLat ? "ON" : "OFF", D, ms, bestLag, maxErr, dbfs (maxErr));
            check (std::abs (bestLag - D) <= 1, std::string (c.name) + " measured latency == reported latency (±1 sample)");
            check (maxErr < 0.02, std::string (c.name) + " in-tune note passes transparently (< -28 dB error)");
            check (D == (int) run.dsp.getLatencyFor (c.band, lowLat), std::string (c.name) + " getLatencyFor agrees");
        }
    }
    // latency table @48k
    std::printf ("    @48 kHz (Low-Latency ON = 1.25 periods, OFF = 2 periods of the band's lowest note):\n");
    std::printf ("      Soprano %d (%.2f ms) | Alto/Tenor %d (%.2f ms) | Low Male %d (%.2f ms) | Instrument %d (%.2f ms)\n",
                 makeLatency (kSoprano, sr, true), 1000.0 * makeLatency (kSoprano, sr, true) / sr,
                 makeLatency (kAltoTenor, sr, true), 1000.0 * makeLatency (kAltoTenor, sr, true) / sr,
                 makeLatency (kLowMale, sr, true), 1000.0 * makeLatency (kLowMale, sr, true) / sr,
                 makeLatency (kInstrument, sr, true), 1000.0 * makeLatency (kInstrument, sr, true) / sr);
    std::printf ("      Low-Latency OFF: Soprano %d (%.2f) | Alto/Tenor %d (%.2f) | Low Male %d (%.2f) | Instrument %d (%.2f ms)\n",
                 makeLatency (kSoprano, sr, false), 1000.0 * makeLatency (kSoprano, sr, false) / sr,
                 makeLatency (kAltoTenor, sr, false), 1000.0 * makeLatency (kAltoTenor, sr, false) / sr,
                 makeLatency (kLowMale, sr, false), 1000.0 * makeLatency (kLowMale, sr, false) / sr,
                 makeLatency (kInstrument, sr, false), 1000.0 * makeLatency (kInstrument, sr, false) / sr);
    check (makeLatency (kSoprano, sr, true) == (int) std::ceil (1.25 * std::ceil (sr / 196.0)), "Soprano latency = 1.25 periods of 196 Hz");
    check (makeLatency (kAltoTenor, sr, true) == (int) std::ceil (1.25 * std::ceil (sr / 110.0)), "Alto/Tenor latency = 1.25 periods of 110 Hz");
    check (makeLatency (kLowMale, sr, true) == (int) std::ceil (1.25 * std::ceil (sr / 82.0)), "Low Male latency = 1.25 periods of 82 Hz");
    check (makeLatency (kInstrument, sr, true) == (int) std::ceil (1.25 * std::ceil (sr / 55.0)), "Instrument latency = 1.25 periods of 55 Hz");
    check (makeLatency (kAltoTenor, sr, false) == 2 * (int) std::ceil (sr / 110.0), "Low-Latency OFF doubles the latency (2 periods)");
    // vocal bands: Low-Latency ON must stay within the 5 .. 16 ms target
    check (1000.0 * makeLatency (kSoprano, sr, true) / sr >= 5.0 && 1000.0 * makeLatency (kSoprano, sr, true) / sr <= 16.0, "Soprano ON latency in 5..16 ms");
    check (1000.0 * makeLatency (kAltoTenor, sr, true) / sr >= 5.0 && 1000.0 * makeLatency (kAltoTenor, sr, true) / sr <= 16.0, "Alto/Tenor ON latency in 5..16 ms");
    check (1000.0 * makeLatency (kLowMale, sr, true) / sr >= 5.0 && 1000.0 * makeLatency (kLowMale, sr, true) / sr <= 16.0, "Low Male ON latency in 5..16 ms");
}

//------------------------------------------------------------------------------
static void testSafety (double sr)
{
    std::printf ("[11] NaN / Inf / DC safety\n");
    {
        // NaN and Inf injected mid-stream
        const double fIn = midiToHz (57.40);
        std::vector<float> sig = makeSine (fIn, sr, 1.2);
        for (size_t i = (size_t) (0.45 * sr); i < (size_t) (0.45 * sr) + 40; i += 3) sig[i] = std::numeric_limits<float>::quiet_NaN();
        for (size_t i = (size_t) (0.55 * sr); i < (size_t) (0.55 * sr) + 30; i += 2) sig[i] = std::numeric_limits<float>::infinity();
        sig[(size_t) (0.60 * sr)] = -std::numeric_limits<float>::infinity();

        Parameters p = defaultParams(); p.retuneMs = 0.0;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p);
        const bool fin = allFinite (r.out);
        const double fOut = measureHz (r.out, (size_t) (0.85 * sr), (size_t) (1.18 * sr), sr);
        std::printf ("    after NaN/Inf bursts: all finite=%d, recovers to %.2f Hz (target 220)\n", (int) fin, fOut);
        check (fin, "output has no NaN / Inf after non-finite inputs");
        check (std::fabs (centsBetween (fOut, 220.0)) < 6.0, "engine recovers and re-tunes after the glitch");
    }
    {
        // DC input: output DC decays to zero (25 Hz input DC blocker)
        std::vector<float> dc ((size_t) (1.0 * sr), 0.3f);
        Parameters p = defaultParams();
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (dc, p);
        double mean = 0.0;
        const size_t a = (size_t) (0.8 * sr), b = (size_t) (1.0 * sr);
        for (size_t i = a; i < b; ++i) mean += (double) r.out[i];
        mean /= (double) (b - a);
        std::printf ("    DC 0.3 input: output mean over last 200 ms = %.3e\n", mean);
        check (std::fabs (mean) < 1e-4 && allFinite (r.out), "DC input is blocked (output DC ~ 0)");

        // zero-mean tone: no DC added
        Runner run2; run2.init (sr, kAltoTenor, true);
        RunResult r2 = run2.run (makeSine (midiToHz (57.4), sr, 1.0), p);
        double mean2 = 0.0;
        for (size_t i = (size_t) (0.5 * sr); i < (size_t) (1.0 * sr); ++i) mean2 += (double) r2.out[i];
        mean2 /= (double) (0.5 * sr);
        std::printf ("    zero-mean tone: output mean = %.3e\n", mean2);
        check (std::fabs (mean2) < 1e-4, "no DC introduced on a zero-mean tone");
    }
}

//------------------------------------------------------------------------------
static void testBlockSizeAndMonoStereo (double sr)
{
    std::printf ("[12] block-size invariance + stereo\n");
    const double fIn = midiToHz (57.40);
    const std::vector<float> sig = makeSine (fIn, sr, 0.6);
    Parameters p = defaultParams(); p.retuneMs = 0.0;

    Runner a; a.init (sr, kAltoTenor, true); RunResult ra = a.run (sig, p, 1, 64);
    Runner b; b.init (sr, kAltoTenor, true); RunResult rb = b.run (sig, p, 1, 512);
    Runner c; c.init (sr, kAltoTenor, true); RunResult rc = c.run (sig, p, 1, 37);
    bool same1 = true, same2 = true;
    for (size_t i = 0; i < sig.size(); ++i)
    {
        if (ra.out[i] != rb.out[i]) same1 = false;
        if (ra.out[i] != rc.out[i]) same2 = false;
    }
    check (same1, "output independent of block size (64 vs 512)");
    check (same2, "output independent of block size (64 vs 37)");

    Runner s; s.init (sr, kAltoTenor, true); RunResult rs = s.run (sig, p, 2, 128);
    check (allFinite (rs.out) && rmsOf (rs.out, (size_t) (0.3 * sr), (size_t) (0.6 * sr)) > 0.2, "stereo processing works");
}

//------------------------------------------------------------------------------
static void testRealPhrase (double sr)
{
    std::printf ("[13] synthetic vocal phrase (glides, vibrato, sibilant bursts)\n");
    // A3 -> C4 -> E4 -> A4 with legato glides, 5.5 Hz vibrato on held notes, sibilant bursts between
    auto midiAt = [&] (double t) -> double
    {
        if (t < 0.50) return 57.0 + 0.40;                                  // A3 + 40c
        if (t < 1.00) return 57.0 + 0.40 + (60.0 - 57.0 - 0.40) * std::min (1.0, (t - 0.50) / 0.06);   // glide to C4
        if (t < 1.50) return 60.0 - 0.35;                                  // C4 - 35c
        if (t < 2.00) return 60.0 - 0.35 + (64.25 - 60.0 + 0.35) * std::min (1.0, (t - 1.50) / 0.06);   // glide to E4 +25c
        if (t < 2.50) return 64.25 + 0.5 * std::sin (2.0 * kPi * 5.5 * (t - 1.5)) / 12.0;               // E4 with vibrato
        return 69.0 - 0.30;                                                // A4 - 30c
    };
    std::vector<float> sig = makePitched (midiAt, sr, 3.0, 0.45);
    for (double t0 : { 0.50, 1.50, 2.50 })
    {
        const std::vector<float> sib = makeSibilant (sr, 0.07, 0.45);
        const size_t at = (size_t) (t0 * sr);
        for (size_t i = 0; i < sib.size() && at + i < sig.size(); ++i) sig[at + i] = sib[i];
    }

    Parameters p = defaultParams(); p.retuneMs = 12.0; p.humanize = 35.0; p.scale = kChromatic;
    Runner run; run.init (sr, kAltoTenor, true);
    RunResult r = run.run (sig, p);
    check (allFinite (r.out), "phrase output finite");
    double peak = 0.0; for (float v : r.out) peak = std::max (peak, (double) std::fabs (v));
    std::printf ("    peak %.3f\n", peak);
    check (peak < 1.2, "phrase output does not clip/blow up");

    const double hopSec = 64.0 / sr;
    auto centsAt = [&] (double t) { return (double) r.outCents[(size_t) (t / hopSec)]; };
    std::printf ("    settled cents: t=0.45 %.2f | t=0.95 %.2f | t=1.45 %.2f | t=2.45 %.2f | t=2.95 %.2f\n",
                 centsAt (0.45), centsAt (0.95), centsAt (1.45), centsAt (2.45), centsAt (2.95));
    check (std::fabs (centsAt (0.45)) < 5.0, "A3 +40c corrected to A3");
    check (std::fabs (centsAt (0.95)) < 5.0, "glide to C4 corrected");
    check (std::fabs (centsAt (1.45)) < 5.0, "C4 -35c corrected to C4");
    check (std::fabs (centsAt (2.95)) < 5.0, "A4 -30c corrected to A4");
    // measured audio during the last note
    const double fOut = measureHz (r.out, (size_t) (2.75 * sr), (size_t) (2.99 * sr), sr);
    std::printf ("    final note audio %.2f Hz (want 440)\n", fOut);
    check (std::fabs (centsBetween (fOut, 440.0)) < 8.0, "final A4 audio within 8 cents of 440 Hz");

    // sibilant burst interior stays dry: compare to the dry-delayed reference
    const std::vector<float> refDry = dryDelayedRef (sig, run.dsp.getLatencySamples(), sr);
    double maxDiff = 0.0;
    for (double t0 : { 0.50, 1.50, 2.50 })
    {
        const size_t a = (size_t) ((t0 + 0.025) * sr), b = (size_t) ((t0 + 0.055) * sr);
        for (size_t i = a; i < b; ++i) maxDiff = std::max (maxDiff, (double) std::fabs (r.out[i] - refDry[i]));
    }
    std::printf ("    sibilant bursts interior: max |wet-dry| = %.3e\n", maxDiff);
    check (maxDiff < 1e-6, "sibilant bursts inside the phrase pass dry");
}

//------------------------------------------------------------------------------
/** Maximum |x[i] - x[i-1]| over [a, b): the crispest indicator of a click / pop. */
static double maxAbsStep (const std::vector<float>& x, size_t a, size_t b)
{
    if (b > x.size()) b = x.size();
    double m = 0.0;
    for (size_t i = std::max<size_t> (1, a); i < b; ++i)
        m = std::max (m, std::fabs ((double) x[i] - (double) x[i - 1]));
    return m;
}

static double peakOf (const std::vector<float>& x, size_t a, size_t b)
{
    if (b > x.size()) b = x.size();
    double p = 0.0;
    for (size_t i = a; i < b; ++i) p = std::max (p, (double) std::fabs (x[i]));
    return p;
}

/** Vocal-like harmonic burst (8 harmonics, formant-ish envelope around 800 Hz). */
static std::vector<float> makeVocalBurst (double hz, double sr, size_t n, double amp = 0.30)
{
    std::vector<float> v (n, 0.0f);
    for (int k = 1; k <= 8; ++k)
    {
        const double f = hz * (double) k;
        if (f > 0.40 * sr) break;
        const double env = 1.0 / (1.0 + std::pow ((f - 800.0) / 260.0, 2.0)) + 0.08;
        const double a = amp * env;
        const double ph = 0.5 * (double) (k * k);
        for (size_t i = 0; i < n; ++i)
            v[i] += (float) (a * std::sin (2.0 * kPi * f * (double) i / sr + ph));
    }
    return v;
}

static void testAttackTransient (double sr)
{
    std::printf ("[15] attack transient - sudden voiced onset / re-onset / bypass switch (no click)\n");

    // (a) 0.25 s silence, then a sudden voiced burst (sine / vocal-like complex)
    auto onsetCase = [&] (const char* name, double hz, bool complex, Parameters pIn, bool lowLat = true)
    {
        const size_t n0 = (size_t) (0.25 * sr), n1 = (size_t) (0.75 * sr);
        std::vector<float> sig (n1, 0.0f);
        std::vector<float> b = complex ? makeVocalBurst (hz, sr, n1 - n0)
                                       : makeSine (hz, sr, 0.50, 0.5);
        for (size_t i = n0; i < n1; ++i) sig[i] = b[i - n0];

        Parameters p = pIn; p.lowLatency = lowLat;
        Runner run; run.init (sr, kAltoTenor, lowLat);
        RunResult r = run.run (sig, p);

        // the input's own steepest sample step in the onset region (includes its attack)
        const double dIn = maxAbsStep (sig, n0 - 2, n1);
        // steepest output step during the attack + first 80 ms of the note
        const double dOutOnset = maxAbsStep (r.out, n0 - 2, n0 + (size_t) (0.08 * sr));
        const double dOutSteady = maxAbsStep (r.out, (size_t) (0.50 * sr), n1);
        const double ref = std::max (dIn, dOutSteady);
        char line[192];
        std::snprintf (line, sizeof line, "    %-34s max|dIn| %.4f | onset max|dOut| %.4f | steady %.4f | ratio %.2fx",
                       name, dIn, dOutOnset, dOutSteady, dOutOnset / std::max (1e-9, ref));
        std::printf ("%s\n", line);
        check (allFinite (r.out), std::string (name) + ": finite");
        check (dOutOnset <= 1.35 * ref + 1e-4, std::string (name) + ": onset has no sample-jump click (<= 1.35x signal step)");
    };

    const double fA3 = 220.0;
    {
        Parameters p = defaultParams(); p.retuneMs = 5.0; p.humanize = 0.0;
        onsetCase ("sine A3 in-tune, retune 5 ms", fA3, false, p);
        onsetCase ("sine A3+40c -> A3, retune 5 ms", midiToHz (57.4), false, p);
        Parameters ph = p; ph.retuneMs = 0.0;
        onsetCase ("sine A3+40c hard tune (0 ms)", midiToHz (57.4), false, ph);
        Parameters p50 = p; p50.retuneMs = 50.0;
        onsetCase ("sine A3+40c retune 50 ms (default)", midiToHz (57.4), false, p50);
        onsetCase ("vocal burst A3+40c, retune 5 ms", midiToHz (57.4), true, p);
        Parameters p5 = p; p5.transposeSt = 5;
        onsetCase ("vocal burst A3 transpose +5 st", fA3, true, p5);
        onsetCase ("sine A3+40c, Low-Latency OFF", midiToHz (57.4), false, p, false);
        onsetCase ("vocal burst A3-35c -> A3", midiToHz (56.65), true, p);
    }

    // (b) re-onset after a short gap: tone -> 50 ms of silence (phase-continuous) -> tone
    {
        const size_t n = (size_t) (0.90 * sr);
        std::vector<float> sig = makeSine (fA3, sr, 0.90, 0.5);   // 220 Hz: 0.45 s = 99 whole periods
        for (size_t i = (size_t) (0.40 * sr); i < (size_t) (0.45 * sr); ++i) sig[i] = 0.0f;
        Parameters p = defaultParams(); p.retuneMs = 5.0;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p);
        const size_t gapEnd = (size_t) (0.45 * sr);
        const double dIn = maxAbsStep (sig, gapEnd - 2, gapEnd + (size_t) (0.08 * sr));
        const double dOut = maxAbsStep (r.out, gapEnd - 2, gapEnd + (size_t) (0.08 * sr));
        const double dSteady = maxAbsStep (r.out, (size_t) (0.65 * sr), n);
        const double ref = std::max (dIn, dSteady);
        std::printf ("    %-34s max|dIn| %.4f | re-onset max|dOut| %.4f | steady %.4f | ratio %.2fx\n",
                     "tone -> 50 ms gap -> tone", dIn, dOut, dSteady, dOut / std::max (1e-9, ref));
        check (dOut <= 1.35 * ref + 1e-4, "re-onset after a gap has no click (<= 1.35x signal step)");
    }

    // (c) bypass -> active switch mid-note (smooth cross-fade, no click)
    {
        const double f = midiToHz (57.4);
        std::vector<float> sig = makeSine (f, sr, 0.60, 0.5);
        Parameters p = defaultParams(); p.retuneMs = 5.0;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p);
        // second pass: same engine, bypass flips true -> false at 0.30 s
        PitchCorrectorDsp d; d.prepare (sr); d.configure (kAltoTenor, true);
        std::vector<float> out (sig.size(), 0.0f);
        const size_t flip = (size_t) (0.30 * sr);
        for (size_t off = 0; off < sig.size(); off += 64)
        {
            const int m = (int) std::min<size_t> (64, sig.size() - off);
            std::vector<float> L (64, 0.0f), R (64, 0.0f);
            for (int i = 0; i < m; ++i) L[(size_t) i] = sig[off + (size_t) i];
            Parameters q = p; q.bypass = (off + (size_t) m <= flip);
            float* ch[2] { L.data(), R.data() };
            d.processBlock (ch, 1, m, q);
            for (int i = 0; i < m; ++i) out[off + (size_t) i] = L[(size_t) i];
        }
        const double dIn = maxAbsStep (sig, flip - 2, flip + (size_t) (0.02 * sr));
        const double dOut = maxAbsStep (out, flip - 2, flip + (size_t) (0.02 * sr));
        const double dSteady = maxAbsStep (r.out, (size_t) (0.45 * sr), (size_t) (0.60 * sr));
        const double ref = std::max (dIn, dSteady);
        std::printf ("    %-34s max|dIn| %.4f | switch max|dOut| %.4f | steady %.4f | ratio %.2fx\n",
                     "bypass -> active mid-note", dIn, dOut, dSteady, dOut / std::max (1e-9, ref));
        check (dOut <= 1.35 * ref + 1e-4, "bypass -> active cross-fade has no click (<= 1.35x signal step)");
    }
}

//------------------------------------------------------------------------------
static void testUnityGain (double sr)
{
    std::printf ("[16] unity gain - output RMS / peak match the input (0 / +2 / -3 / +5 st; sine + complex)\n");
    const double f0 = 220.0;
    const size_t n = (size_t) (1.50 * sr);
    const std::vector<float> sine = makeSine (f0, sr, 1.50, 0.5);
    const std::vector<float> cplx = makeComplex (f0, sr, 1.50, 6, 0.4);

    const int shifts[] = { 0, 2, -3, 5 };
    double worstRmsDb = 0.0, worstPeakDb = 0.0;
    for (int st : shifts)
    {
        for (int kind = 0; kind < 2; ++kind)
        {
            Parameters p = defaultParams();
            p.retuneMs = 5.0; p.scale = kChromatic; p.transposeSt = st;
            Runner run; run.init (sr, kAltoTenor, true);
            RunResult r = run.run (kind == 0 ? sine : cplx, p);

            const size_t a = (size_t) (0.70 * sr), b = n;      // settled (adaptive meter + gain converged)
            const double ri = rmsOf (kind == 0 ? sine : cplx, a, b), ro = rmsOf (r.out, a, b);
            const double pi = peakOf (kind == 0 ? sine : cplx, a, b), po = peakOf (r.out, a, b);
            const double rmsDb = 20.0 * std::log10 (std::max (1e-12, ro / ri));
            const double peakDb = 20.0 * std::log10 (std::max (1e-12, po / pi));
            worstRmsDb = std::max (worstRmsDb, std::fabs (rmsDb));
            worstPeakDb = std::max (worstPeakDb, std::fabs (peakDb));
            std::printf ("    %-7s %+2d st: RMS %+.2f dB (in %.4f out %.4f) | peak %+.2f dB (in %.3f out %.3f)\n",
                         kind == 0 ? "sine" : "complex", st, rmsDb, ri, ro, peakDb, pi, po);
            char nm[128];
            std::snprintf (nm, sizeof nm, "%s %+d st: output RMS == input RMS within +-0.3 dB",
                           kind == 0 ? "sine" : "complex", st);
            check (std::fabs (rmsDb) <= 0.3, nm);
            std::snprintf (nm, sizeof nm, "%s %+d st: output peak within %.1f dB of input peak",
                           kind == 0 ? "sine" : "complex", st, kind == 0 ? 0.7 : 1.6);
            check (std::fabs (peakDb) <= (kind == 0 ? 0.7 : 1.6), nm);
            check (allFinite (r.out), std::string (kind == 0 ? "sine" : "complex") + " unity-gain output finite");
        }
    }
    std::printf ("    worst RMS error %.2f dB (limit 0.30) | worst peak error %.2f dB\n", worstRmsDb, worstPeakDb);
}

//------------------------------------------------------------------------------
static int makeLatency (int inputType, double sr, bool lowLat)
{
    PitchCorrectorDsp d; d.prepare (sr);
    return d.getLatencyFor (inputType, lowLat);
}

static void testCpuLoad (double sr)
{
    std::printf ("[14] 1-core CPU load estimate (stereo, 10 s @ 48 kHz, real-time factor)\n");
    const double sec = 10.0;
    const size_t n = (size_t) (sec * sr);
    std::vector<float> sig = makePitched ([&] (double t)
    {
        return 57.0 + 0.4 + 0.5 * std::sin (2.0 * kPi * 5.5 * t) / 12.0;
    }, sr, sec, 0.4);
    Parameters p = defaultParams();
    Runner run; run.init (sr, kAltoTenor, true);
    std::vector<float> bufL (512), bufR (512);
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t off = 0; off < n; off += 512)
    {
        const int m = (int) std::min<size_t> (512, n - off);
        for (int i = 0; i < m; ++i) { bufL[(size_t) i] = sig[off + (size_t) i]; bufR[(size_t) i] = sig[off + (size_t) i]; }
        float* ch[2] = { bufL.data(), bufR.data() };
        run.dsp.processBlock (ch, 2, m, p);
    }
    const double elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    const double cpuPct = 100.0 * elapsed / sec;
    std::printf ("    processed %.1f s of stereo audio in %.4f s  ->  %.1f%% of one CPU core (%.0fx real time)\n",
                 sec, elapsed, cpuPct, sec / std::max (elapsed, 1e-9));
    check (cpuPct < 50.0, "CPU load below 50 % of one core");
    check (allFinite (bufL) && allFinite (bufR), "CPU run output finite");
}

//==============================================================================
// [17] vocal quality — source-filter vowel synthesizer (glottal pulse train through
//      F1..F4 formant resonators, drift +-28 cents @ 0.35 Hz, vibrato +-18 cents @ 5.3 Hz,
//      breath noise, flat AGC envelope) = a realistic sung vowel.
//==============================================================================
struct TestResonator
{
    double b0 = 0, a1 = 0, a2 = 0, y1 = 0, y2 = 0;
    void set (double sr, double f, double bw)
    {
        const double r = std::exp (-kPi * bw / sr), th = 2.0 * kPi * f / sr;
        a1 = 2.0 * r * std::cos (th); a2 = -r * r;
        b0 = (1.0 - r) * std::sqrt (std::max (0.0, 1.0 - 2.0 * r * std::cos (2.0 * th) + r * r));
    }
    double process (double x) { const double y = b0 * x + a1 * y1 + a2 * y2; y2 = y1; y1 = y; return y; }
};

static std::vector<float> makeVowel (double midiBase, double sr, double sec, double breath,
                                     double flattenClockStart = -1.0, uint32_t seed = 4321u)
{
    const size_t n = (size_t) std::llround (sec * sr);
    std::vector<double> exc (n + 8, 0.0);
    double phase = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double cents = 28.0 * std::sin (2.0 * kPi * 0.35 * t + 0.5)
                           + 18.0 * std::sin (2.0 * kPi * 5.3 * t);
        const double f0 = midiToHz (midiBase + cents / 100.0);
        const double inc = f0 / sr;
        phase += inc;
        if (phase >= 1.0)
        {
            const double frac = (phase - 1.0) / inc;
            exc[i] += 1.0 - frac; exc[i + 1] += frac;
            phase -= 1.0;
        }
    }
    // F1..F4 of the "ah" vowel
    const double F[4] = { 730.0, 1090.0, 2440.0, 3400.0 }, BW[4] = { 80.0, 100.0, 140.0, 220.0 };
    TestResonator r[4];
    for (int k = 0; k < 4; ++k) r[k].set (sr, F[k], BW[k]);
    std::vector<float> out (n, 0.0f);
    double gl = 0.0; const double glA = 1.0 - std::exp (-2.0 * kPi * 1200.0 / sr);
    uint32_t s = seed; double lpN = 0.0; const double aN = std::exp (-2.0 * kPi * 900.0 / sr);
    for (size_t i = 0; i < n; ++i)
    {
        gl += ((double) exc[i] - gl) * glA;
        s = s * 1664525u + 1013904223u;
        const double wn = ((double) (s >> 8) / 16777216.0) * 2.0 - 1.0;
        lpN = aN * lpN + (1.0 - aN) * wn;
        const double noise = wn - 0.85 * lpN;
        double y = r[0].process (gl * 12.0 + noise * breath);
        y = r[1].process (y) * 0.8 + y * 0.25;
        y = r[2].process (y) * 0.6 + y * 0.7;
        y = r[3].process (y) * 0.35 + y * 0.85;
        out[i] = (float) y;
    }
    (void) flattenClockStart;
    // AGC: divide by the 50 Hz short-time RMS envelope so the natural formant-level movement
    // (which follows the pitch contour) does not mask the engine's own amplitude ripple
    int N = 1; while (N < (int) n) N <<= 1;
    std::vector<double> re ((size_t) N, 0.0), im ((size_t) N, 0.0);
    for (size_t i = 0; i < n; ++i) re[i] = (double) out[i] * (double) out[i];
    FftTable ft; ft.build (N); ft.forward (re.data(), im.data());
    const double binHz = sr / (double) N;
    for (int k = 0; k <= N / 2; ++k)
        if ((double) k * binHz > 50.0)
        {
            re[(size_t) k] = 0.0; im[(size_t) k] = 0.0;
            if (k > 0 && k < N) { re[(size_t) (N - k)] = 0.0; im[(size_t) (N - k)] = 0.0; }
        }
    ft.inverse (re.data(), im.data());
    double meanEnv = 0.0;
    for (size_t i = 0; i < n; ++i) meanEnv += std::sqrt (std::max (0.0, re[i]));
    meanEnv /= (double) n;
    for (size_t i = 0; i < n; ++i)
    {
        const double e = std::sqrt (std::max (0.0, re[i]));
        out[i] = (float) (out[i] * std::clamp (meanEnv / std::max (1e-9, e), 0.25, 4.0));
    }
    double pk = 0.0; for (float x : out) pk = std::max (pk, (double) std::fabs (x));
    const double g = 0.55 / std::max (1e-9, pk);
    for (float& x : out) x = (float) (x * g);
    return out;
}

/** AM envelope ripple: short-time RMS (x^2 low-passed at 50 Hz) modulation in 2..40 Hz,
    peak-to-peak in dB around the mean: 20 log10((1+dev)/(1-dev)). */
static double envelopeRippleDb (const std::vector<float>& x, size_t a, size_t b, double sr,
                                double fLo = 2.0, double fHi = 40.0, double lpHz = 50.0)
{
    const size_t len = b - a;
    int n = 1; while (n < (int) len) n <<= 1;
    std::vector<double> re ((size_t) n, 0.0), im ((size_t) n, 0.0);
    for (size_t i = 0; i < len; ++i) re[i] = (double) x[a + i] * (double) x[a + i];
    FftTable f; f.build (n); f.forward (re.data(), im.data());
    const double binHz = sr / (double) n;
    for (int k = 0; k <= n / 2; ++k)
        if ((double) k * binHz > lpHz)
        {
            re[(size_t) k] = 0.0; im[(size_t) k] = 0.0;
            if (k > 0 && k < n) { re[(size_t) (n - k)] = 0.0; im[(size_t) (n - k)] = 0.0; }
        }
    f.inverse (re.data(), im.data());
    const size_t edge = (size_t) (0.06 * sr);
    std::vector<double> env (len, 0.0);
    double mean = 0.0;
    for (size_t i = edge; i + edge < len; ++i) { env[i] = std::sqrt (std::max (0.0, re[i])); mean += env[i]; }
    mean /= (double) (len - 2 * edge);
    if (mean <= 1e-12) return 999.0;
    std::fill (re.begin(), re.end(), 0.0); std::fill (im.begin(), im.end(), 0.0);
    for (size_t i = 0; i < len; ++i) re[i] = (i >= edge && i + edge < len) ? (env[i] / mean - 1.0) : 0.0;
    f.forward (re.data(), im.data());
    for (int k = 0; k <= n / 2; ++k)
    {
        const double fk = (double) k * binHz;
        if (! (fk >= fLo && fk <= fHi))
        {
            re[(size_t) k] = 0.0; im[(size_t) k] = 0.0;
            if (k > 0 && k < n) { re[(size_t) (n - k)] = 0.0; im[(size_t) (n - k)] = 0.0; }
        }
    }
    f.inverse (re.data(), im.data());
    double dev = 0.0;
    const size_t e2 = edge + (size_t) (0.05 * sr);
    for (size_t i = e2; i + e2 < len; ++i) dev = std::max (dev, std::fabs (re[i]));
    dev = std::min (dev, 0.98);
    return 20.0 * std::log10 ((1.0 + dev) / (1.0 - dev));
}

/** Period-to-period phase slips of the fundamental band: phase residual vs an ideal
    constant-period ramp, sampled at every output period; a "slip" is a change of the
    residual > threshold cycles between two consecutive periods. */
static int phaseSlipCount (const std::vector<float>& x, size_t a, size_t b, double f0, double sr,
                           double& maxSlipDeg, double thresholdCycles = 0.10)
{
    const size_t len = b - a;
    int n = 1; while (n < (int) len) n <<= 1;
    std::vector<double> re ((size_t) n, 0.0), im ((size_t) n, 0.0);
    for (size_t i = 0; i < len; ++i) re[i] = x[a + i];
    FftTable f; f.build (n); f.forward (re.data(), im.data());
    const double binHz = sr / (double) n;
    for (int k = 0; k <= n / 2; ++k)
    {
        const double fk = (double) k * binHz;
        if (! (fk >= 0.45 * f0 && fk <= 1.55 * f0))
        {
            re[(size_t) k] = 0.0; im[(size_t) k] = 0.0;
            if (k > 0 && k < n) { re[(size_t) (n - k)] = 0.0; im[(size_t) (n - k)] = 0.0; }
        }
    }
    for (int k = 1; k < n / 2; ++k) { re[(size_t) k] *= 2.0; im[(size_t) k] *= 2.0; }
    for (int k = n / 2 + 1; k < n; ++k) { re[(size_t) k] = 0.0; im[(size_t) k] = 0.0; }
    f.inverse (re.data(), im.data());
    const size_t m0 = len * 8 / 100, m1 = len - len * 8 / 100;
    std::vector<double> ph (len, 0.0);
    double prev = 0.0, acc = 0.0;
    for (size_t i = 0; i < len; ++i)
    {
        const double p = std::atan2 (im[i], re[i]);
        if (i == 0) { prev = p; acc = 0.0; }
        else { double d = p - prev; while (d > kPi) d -= 2.0 * kPi; while (d < -kPi) d += 2.0 * kPi; acc += d; prev = p; }
        ph[i] = acc;
    }
    const double T = sr / f0;
    int slips = 0;
    double lastRes = 0.0; bool first = true;
    maxSlipDeg = 0.0;
    for (int k = 0; ; ++k)
    {
        const double tn = (double) m0 + (double) k * T;
        const size_t idx = (size_t) std::llround (tn);
        if (idx >= m1) break;
        const double res = ph[idx] / (2.0 * kPi) - tn / T;
        if (! first)
        {
            const double slip = std::fabs (res - lastRes);
            maxSlipDeg = std::max (maxSlipDeg, slip * 360.0);
            if (slip > thresholdCycles) ++slips;
        }
        lastRes = res; first = false;
    }
    return slips;
}

/** p10..p90 spread (cents) and mean offset (cents) of the output fundamental (frame FFT peak). */
static double pitchSpreadCents (const std::vector<float>& y, double sr, double fOut, double& meanCents)
{
    std::vector<double> f0s;
    const int N = 2048; FftTable f; f.build (N);
    for (size_t a = (size_t) (0.9 * sr); a + (size_t) N < y.size() - (size_t) (0.1 * sr); a += (size_t) (0.02 * sr))
    {
        std::vector<double> re ((size_t) N, 0.0), im ((size_t) N, 0.0);
        for (int i = 0; i < N; ++i) re[(size_t) i] = y[a + (size_t) i] * (0.5 - 0.5 * std::cos (2.0 * kPi * i / (N - 1)));
        f.forward (re.data(), im.data());
        int bestK = 0; double bestM = 0.0;
        const int k0 = (int) (fOut * 0.8 * N / sr), k1 = (int) (fOut * 1.25 * N / sr);
        for (int k = k0; k <= k1; ++k)
        {
            const double m = re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k];
            if (m > bestM) { bestM = m; bestK = k; }
        }
        if (bestK <= 1) continue;
        const double a0 = std::hypot (re[(size_t) bestK - 1], im[(size_t) bestK - 1]);
        const double a1 = std::hypot (re[(size_t) bestK], im[(size_t) bestK]);
        const double a2 = std::hypot (re[(size_t) bestK + 1], im[(size_t) bestK + 1]);
        const double den = a0 - 2.0 * a1 + a2;
        const double off = (std::fabs (den) > 1e-12) ? 0.5 * (a0 - a2) / den : 0.0;
        f0s.push_back (((double) bestK + off) * sr / N);
    }
    std::sort (f0s.begin(), f0s.end());
    if (f0s.empty()) { meanCents = 0.0; return 999.0; }
    const double p10 = f0s[f0s.size() / 10], p50 = f0s[f0s.size() / 2], p90 = f0s[f0s.size() * 9 / 10];
    meanCents = 1200.0 * std::log2 (p50 / fOut);
    return 1200.0 * std::log2 (p90 / p10);
}

static void testVocalQuality (double sr)
{
    std::printf ("[17] vocal quality - source-filter vowel (glottal pulse + F1..F4, drift +-28c@0.35Hz, vibrato +-18c@5.3Hz, breath, AGC)\n");
    struct Case { const char* name; double shiftSt; };
    const Case cases[] = { { "0 st", 0.0 }, { "+0.35 st", 0.35 }, { "-0.50 st", -0.50 }, { "+1.50 st", 1.50 }, { "+3.00 st", 3.00 } };
    const double targetMidi = 57.0;                        // A3 = 220 Hz; noteMask = A only -> snaps to A3
    double worstRipple = 0.0, worstSpread = 0.0, worstRms = 0.0;
    int totalSlips = 0, totalChatter = 0;
    for (const auto& c : cases)
    {
        const double midiIn = targetMidi - c.shiftSt;
        const std::vector<float> x = makeVowel (midiIn, sr, 3.0, 0.02);
        Parameters p = defaultParams(); p.retuneMs = 50.0; p.scale = kMajor; p.key = 0; p.noteMask = 1u << 9;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (x, p, 1, 64);

        const double fOut = midiToHz (targetMidi), fIn = midiToHz (midiIn);
        const size_t a = (size_t) (0.7 * sr), b = (size_t) (2.6 * sr);
        const double ripple = envelopeRippleDb (r.out, a, b, sr);
        double maxSlipDeg = 0.0;
        const int slips = phaseSlipCount (r.out, a, b, fOut, sr, maxSlipDeg);

        int openings = 0, voicedOn = 0, hops = 0; bool on = false;
        for (size_t h = 0; h < r.voiced.size(); ++h)
        {
            const bool in = h >= (size_t) (0.30 / (64.0 / sr));
            if (in) { ++hops; if (r.voiced[h]) ++voicedOn; }
            if (r.voiced[h]) { if (! on) { ++openings; on = true; } } else on = false;
        }
        const int chatter = std::max (0, openings - 1);

        double meanCents = 0.0;
        const double spread = pitchSpreadCents (r.out, sr, fOut, meanCents);
        double ei = 0.0, eo = 0.0, dc = 0.0;
        for (size_t i = a; i < b; ++i) { ei += (double) x[i] * x[i]; eo += (double) r.out[i] * r.out[i]; dc += r.out[i]; }
        const double rmsDb = 10.0 * std::log10 (eo / std::max (1e-30, ei));
        dc /= (double) (b - a);

        double dryDb = 0.0;
        const bool bigShift = std::fabs (c.shiftSt) >= 1.0;
        if (bigShift)
        {
            const size_t wa = (size_t) (0.8 * sr), wl = (size_t) (0.6 * sr);
            const double mIn = goertzelMag (r.out, wa, wl, fIn, sr), mOut = goertzelMag (r.out, wa, wl, fOut, sr);
            dryDb = 20.0 * std::log10 (std::max (1e-30, mIn) / std::max (1e-30, mOut));
        }
        char line[256];
        std::snprintf (line, sizeof line, "    %-9s AM ripple %5.2f dB | phase slips %2d (max %4.1f deg) | gate chatter %d (voiced %.3f) | pitch p10-90 %5.1f c (mean %+5.1f) | dry leak %s | RMS %+.2f dB | DC %.0e\n",
                       c.name, ripple, slips, maxSlipDeg, chatter, (double) voicedOn / (double) std::max (1, hops),
                       spread, meanCents, bigShift ? "  (see dB)  " : "    n/a    ", rmsDb, dc);
        std::printf ("%s", line);
        if (bigShift) std::printf ("              dry leak at input pitch: %.1f dB below the target fundamental\n", dryDb);

        const std::string tag = std::string ("vowel ") + c.name + ": ";
        check (ripple < 0.5, tag + "AM envelope ripple (2-40 Hz) < 0.5 dB");
        check (slips == 0, tag + "no period-to-period phase slip");
        check (chatter == 0 && voicedOn == hops, tag + "no dry/wet gate chatter in the sustained vowel");
        check (spread < 35.0, tag + "output pitch stable (p10..p90 < 35 cents)");
        check (std::fabs (rmsDb) < 0.3, tag + "RMS 1:1 within 0.3 dB");
        check (allFinite (r.out) && std::fabs (dc) < 1e-3, tag + "finite, no DC");
        if (bigShift) check (dryDb < -40.0, tag + "no dry (input pitch) leak in the output");
        worstRipple = std::max (worstRipple, ripple);
        worstSpread = std::max (worstSpread, spread);
        worstRms = std::max (worstRms, std::fabs (rmsDb));
        totalSlips += slips; totalChatter += chatter;
    }
    std::printf ("    SUMMARY: worst AM ripple %.2f dB (limit 0.50), total phase slips %d, total gate chatter %d, worst pitch spread %.1f c, worst RMS error %.2f dB\n",
                 worstRipple, totalSlips, totalChatter, worstSpread, worstRms);

    // (a2) other fundamentals across the sung range 150-450 Hz: D3 (146.8 Hz) and A4 (440 Hz)
    {
        struct BaseCase { const char* name; double targetMidi; double shiftSt; };
        const BaseCase bases[] = { { "D3 0 st", 50.0, 0.0 }, { "D3 +0.35", 50.0, 0.35 },
                                   { "A4 0 st", 69.0, 0.0 }, { "A4 +0.35", 69.0, 0.35 } };
        for (const auto& c : bases)
        {
            const int pc = ((int) std::llround (c.targetMidi) % 12 + 12) % 12;
            const std::vector<float> x = makeVowel (c.targetMidi - c.shiftSt, sr, 3.0, 0.02);
            Parameters p = defaultParams(); p.retuneMs = 50.0; p.scale = kMajor; p.key = 0; p.noteMask = 1u << pc;
            Runner run; run.init (sr, kAltoTenor, true);
            RunResult r = run.run (x, p, 1, 64);
            const double fOut = midiToHz (c.targetMidi);
            const size_t a = (size_t) (0.7 * sr), b = (size_t) (2.6 * sr);
            const double ripple = envelopeRippleDb (r.out, a, b, sr);
            double maxSlipDeg = 0.0;
            const int slips = phaseSlipCount (r.out, a, b, fOut, sr, maxSlipDeg);
            double meanCents = 0.0;
            const double spread = pitchSpreadCents (r.out, sr, fOut, meanCents);
            int openings = 0; bool on = false;
            for (size_t h = 0; h < r.voiced.size(); ++h) { if (r.voiced[h]) { if (! on) { ++openings; on = true; } } else on = false; }
            const int chatter = std::max (0, openings - 1);
            std::printf ("    %-10s (%.1f Hz) AM ripple %5.2f dB | phase slips %d (max %4.1f deg) | gate chatter %d | pitch p10-90 %5.1f c\n",
                         c.name, fOut, ripple, slips, maxSlipDeg, chatter, spread);
            check (ripple < 0.5 && slips == 0, std::string ("vocal range ") + c.name + ": AM ripple < 0.5 dB, no phase slip");
            check (spread < 35.0 && chatter == 0, std::string ("vocal range ") + c.name + ": stable pitch, no gate chatter");
        }
    }

    // (b) vowel with a 90 ms sibilant burst (4 kHz+ noise): the burst passes dry, the vowel stays locked
    {
        std::vector<float> sig = makeVowel (57.0 - 0.35, sr, 1.6, 0.02);
        const std::vector<float> sib = makeSibilant (sr, 0.09, 0.45);
        const size_t at = (size_t) (0.70 * sr);
        for (size_t i = 0; i < sib.size() && at + i < sig.size(); ++i) sig[at + i] = sib[i];
        Parameters p = defaultParams(); p.retuneMs = 50.0; p.scale = kMajor; p.key = 0; p.noteMask = 1u << 9;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p, 1, 64);
        const std::vector<float> ref = dryDelayedRef (sig, run.dsp.getLatencySamples(), sr);
        double maxDiff = 0.0;
        const size_t ba = at + (size_t) (0.025 * sr), bb = at + (size_t) (0.070 * sr);
        for (size_t i = ba; i < bb; ++i) maxDiff = std::max (maxDiff, (double) std::fabs (r.out[i] - ref[i]));
        const double fBefore = measureFundamental (r.out, (size_t) (0.45 * sr), 8192, 220.0, sr);
        const double fAfter  = measureFundamental (r.out, (size_t) (0.95 * sr), 8192, 220.0, sr);
        // gate must be open over the vowel after the burst (no chatter there)
        int onCount = 0, hopCount = 0; bool on = false; int rerOpens = 0;
        const double hs = 64.0 / sr;
        for (size_t h = 0; h < r.voiced.size(); ++h)
        {
            const double t = (double) h * hs;
            if (t > 0.85 && t < 1.55) { ++hopCount; if (r.voiced[h]) ++onCount; }
            if (r.voiced[h]) { if (! on && t > 0.85) ++rerOpens; on = true; } else on = false;
        }
        std::printf ("    sibilant-in-vowel: burst interior max |wet - dry| = %.3e | vowel %.2f -> %.2f Hz (target 220) | voiced after burst %.3f\n",
                     maxDiff, fBefore, fAfter, (double) onCount / std::max (1, hopCount));
        check (maxDiff < 1e-6, "vowel phrase: sibilant burst interior passes dry untouched");
        check (std::fabs (centsBetween (fBefore, 220.0)) < 8.0 && std::fabs (centsBetween (fAfter, 220.0)) < 8.0,
               "vowel phrase: vowel before and after the sibilant corrected to A3");
        check ((double) onCount / std::max (1, hopCount) > 0.99, "vowel phrase: gate stays open on the vowel after the burst");
        (void) rerOpens;
    }

    // (c) gate hysteresis: a 60 ms ambiguous (1-3 kHz noise) gap inside a vowel must NOT chatter
    //     the gate (80 ms hangover keeps it open; v1.1 closed on the first CMND > 0.45 frame)
    {
        std::vector<float> sig = makeVowel (57.0 - 0.35, sr, 1.6, 0.02);
        // band-limited noise 1-3 kHz via two RBJ bandpass poles (simple: highpass 1 kHz then lowpass 3 kHz)
        const size_t gn = (size_t) (0.06 * sr), at = (size_t) (0.70 * sr);
        const std::vector<float> wn = makeNoise (gn + 4, 0xBEEFu, 1.0);
        double hp = 0.0, lp = 0.0;
        const double aHp = std::exp (-2.0 * kPi * 1000.0 / sr), aLp = std::exp (-2.0 * kPi * 3000.0 / sr);
        for (size_t i = 0; i < gn && at + i < sig.size(); ++i)
        {
            hp += (wn[i] - hp) * (1.0 - aHp);            // highpass = wn - lowpass
            const double h = wn[i] - hp;
            lp += (h - lp) * (1.0 - aLp);
            const double n = lp * 0.9;
            sig[at + i] = (float) (0.75 * sig[at + i] + n);   // noise on top of the vowel (ambiguous frames)
        }
        Parameters p = defaultParams(); p.retuneMs = 50.0; p.scale = kMajor; p.key = 0; p.noteMask = 1u << 9;
        Runner run; run.init (sr, kAltoTenor, true);
        RunResult r = run.run (sig, p, 1, 64);
        int openings = 0; bool on = false;
        const double hs = 64.0 / sr;
        for (size_t h = 0; h < r.voiced.size(); ++h)
        {
            const double t = (double) h * hs;
            if (t < 0.30 || t > 1.5) continue;
            if (r.voiced[h]) { if (! on) { ++openings; on = true; } } else on = false;
        }
        // note: the 90 ms sibilant test above is separate; here the noise is in-band -> not sibilant
        int voicedOn = 0, hops = 0;
        for (size_t h = 0; h < r.voiced.size(); ++h)
        {
            const double t = (double) h * hs;
            if (t >= 0.30 && t <= 1.5) { ++hops; if (r.voiced[h]) ++voicedOn; }
        }
        std::printf ("    ambiguous 60 ms gap in vowel: gate openings after onset %d (chatter %d), voiced %.3f\n",
                     openings, std::max (0, openings - 1), (double) voicedOn / std::max (1, hops));
        check (openings == 1, "gate hysteresis: 60 ms ambiguous gap does not chatter the gate");
        check ((double) voicedOn / std::max (1, hops) > 0.99, "gate hysteresis: gate stays open through the ambiguous gap");
    }
}

//==============================================================================
int main()
{
    std::printf ("======================================================================\n");
    std::printf (" JasonPark Pitch-01 — DSP verification (64-bit double engine)\n");
    std::printf ("======================================================================\n");
    const double sr = 48000.0;

    testScaleMasks();
    testPitchDetection (sr);
    testScaleQuantisation (sr);
    testRetuneSpeed (sr);
    testHumanize (sr);
    testUnvoicedProtection (sr);
    testVibrato (sr);
    testFormantPreservation (sr);
    testTransposeRefMixBypass (sr);
    testLatencyAndTransparency (sr);
    testSafety (sr);
    testBlockSizeAndMonoStereo (sr);
    testRealPhrase (sr);
    testCpuLoad (sr);
    testAttackTransient (sr);
    testUnityGain (sr);
    testVocalQuality (sr);

    std::printf ("======================================================================\n");
    std::printf (" RESULT: %d checks passed, %d failed\n", gPass, gFail);
    std::printf ("======================================================================\n");
    return (gFail == 0) ? 0 : 1;
}
