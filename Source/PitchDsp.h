#pragma once

//==============================================================================
//  JasonPark Pitch-01 — Feelghood Edition
//  PitchDsp.h : pure C++20, JUCE-free, 64-bit double DSP core.
//
//  100 % clean-room design built only from public-domain DSP literature:
//
//    * Pitch detection   : time-domain YIN / cumulative mean normalised
//                          difference (de Cheveigné & Kawahara, 2002). The
//                          difference function is evaluated with an exact
//                          double-precision FFT cross-correlation, the CMND
//                          normalisation, absolute/first-dip threshold and
//                          parabolic interpolation follow the YIN paper.
//                          The analysis band is chosen per Input Type.
//    * Pitch tracking    : YIN period -> 5-frame median filter + octave-jump guard
//                          + light 1-pole smoothing (removes the frame-to-frame
//                          period jitter that used to wobble the grain spacing).
//    * Pitch shifting    : low-latency TD-PSOLA style pitch-synchronous
//                          overlap-add on a ring buffer. Grains are COLAs Hann
//                          windows (w(u) + w(u - tg) = 1) 2 output periods wide,
//                          centred on input pitch marks (epochs) and laid down
//                          every output period. Each mark is locked to the
//                          waveform phase by normalised cross-correlation with
//                          the previous epoch (integer lag) and refined to the
//                          nearest waveform peak (parabolic sub-sample) — no
//                          peak-picking, which hopped between lobes of a
//                          formant vowel and caused the v1.1 flutter. Because
//                          the grain is a copy of the input waveform (read
//                          rate 1) the formant envelope stays in place (Formant
//                          Preservation ON); resampling the grain shifts the
//                          envelope (Formant Preservation OFF / FORMANT shift).
//    * Voiced / unvoiced gate: Schmitt trigger — opens on a voiced frame
//                          (CMND < 0.30), stays open on ambiguous frames for an
//                          80 ms hangover, and closes only on a confirmed sibilant
//                          (2 hops: > 45 % above 4 kHz, < 30 % below 1.2 kHz AND
//                          aperiodic), 20 ms of silence or 80 ms of ambiguity.
//                          No frame-by-frame dry/wet chatter on real vocals.
//                          ONLY unvoiced / sibilant sound passes dry (delayed).
//    * Always 100 % wet      : there is no dry/wet mix control. While the voiced
//                          gate is open the output is the pitch-corrected signal
//                          only; the delayed dry signal passes only while the
//                          gate is closed (unvoiced / sibilant) or BYPASS is ON.
//    * Click-free onset      : every dry->wet gate opening goes through a 6 ms
//                          cosine soft-engage ramp; the onset grains take their
//                          zero-mean DC estimate from the complete natural window
//                          (never from a truncated slice); bypass changes are
//                          smoothed over 5 ms. No sample-jump pop at the attack.
//    * Unity gain            : the wet overlap-add is normalised to a weighted
//                          average (acc / sum w) and a SLOW (0.25 s) RMS servo
//                          trims the wet RMS to the delayed input RMS (|error| <
//                          0.1 dB). 0.25 s is far below the 2-40 Hz warble band,
//                          so the servo cannot pump or tremble.
//    * Latency           : exactly one lowest-band period (Low-Latency ON) or
//                          two (Low-Latency OFF). The dry path is delayed by
//                          the same number of samples, reported to the DAW with
//                          getLatencySamples(); the test suite cross-correlates
//                          input / output to confirm the measured delay.
//    * Every arithmetic operation runs in double; only the final output sample
//      is narrowed to float.
//==============================================================================

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace jpitch
{

constexpr double kPi = 3.14159265358979323846;

enum InputTypeId
{
    kSoprano    = 0,
    kAltoTenor  = 1,
    kLowMale    = 2,
    kInstrument = 3,
    kNumInputTypes = 4
};

enum ScaleId
{
    kChromatic  = 0,
    kMajor      = 1,
    kMinor      = 2,
    kPentatonic = 3,
    kNumScales  = 4
};

//==============================================================================
/** All user-facing controls (mirrors the APVTS parameters one-to-one). */
struct Parameters
{
    bool     bypass          = false;
    int      inputType       = kAltoTenor;   // InputTypeId
    int      key             = 0;            // 0 = C ... 11 = B
    int      scale           = kMajor;       // ScaleId
    uint32_t noteMask        = 0xFFFu;       // bit n = pitch class n enabled (0 = C ... 11 = B)
    double   retuneMs        = 20.0;         // 0 .. 400 ms (0 = hard tune)
    double   humanize        = 35.0;         // 0 .. 100 %
    double   vibratoDb       = 0.0;          // -12 .. +12 dB (0 dB = natural vibrato kept 100 %)
    bool     formantPreserve = true;         // ON: PSOLA grain copy (formants stay), OFF: formants follow pitch
    double   formantShiftSt  = 0.0;          // -4 .. +4 semitones fine formant shift
    double   refPitchHz      = 440.0;        // A4 = 430 .. 450 Hz
    int      transposeSt     = 0;            // -12 .. +12 semitones
    bool     lowLatency      = true;         // true: 1 period latency, false: 2 periods (quality)
    // NOTE: there is no dry/wet mix any more — the engine is always 100 % wet (the dry signal
    // passes only while the voicing gate is closed for unvoiced / sibilant sounds, or on BYPASS).
};

//==============================================================================
/** Scale pitch-class masks (bit 0 = C ... bit 11 = B). */
inline uint32_t scaleIntervals (int scale)
{
    switch (scale)
    {
        case kMajor:      return (1u << 0) | (1u << 2) | (1u << 4) | (1u << 5) | (1u << 7) | (1u << 9) | (1u << 11);
        case kMinor:      return (1u << 0) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 7) | (1u << 8) | (1u << 10);
        case kPentatonic: return (1u << 0) | (1u << 2) | (1u << 4) | (1u << 7) | (1u << 9);
        case kChromatic:
        default:          return 0xFFFu;
    }
}

inline uint32_t scaleMask (int key, int scale)
{
    const uint32_t iv = scaleIntervals (scale);
    uint32_t m = 0;
    const int k = ((key % 12) + 12) % 12;
    for (int pc = 0; pc < 12; ++pc)
        if ((iv >> pc) & 1u)
            m |= 1u << ((pc + k) % 12);
    return m;
}

//==============================================================================
/** Small radix-2 double FFT with per-size precomputed twiddle / bit-reversal tables. */
struct FftTable
{
    int n = 0;
    std::vector<double> cosT, sinT;
    std::vector<int>    rev;

    void build (int size)
    {
        n = size;
        cosT.assign ((size_t) n, 0.0);
        sinT.assign ((size_t) n, 0.0);
        rev.assign ((size_t) n, 0);
        for (int k = 0; k < n; ++k)
        {
            const double a = 2.0 * kPi * (double) k / (double) n;
            cosT[(size_t) k] = std::cos (a);
            sinT[(size_t) k] = std::sin (a);
        }
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev[(size_t) i] = r;
        }
    }

    void forward (double* re, double* im) const
    {
        for (int i = 0; i < n; ++i)
        {
            const int j = rev[(size_t) i];
            if (i < j) { std::swap (re[i], re[j]); std::swap (im[i], im[j]); }
        }
        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len >> 1;
            const int step = n / len;
            for (int i = 0; i < n; i += len)
            {
                for (int k = 0; k < half; ++k)
                {
                    const double wr =  cosT[(size_t) (k * step)];
                    const double wi = -sinT[(size_t) (k * step)];
                    const int a = i + k, b = a + half;
                    const double tr = re[b] * wr - im[b] * wi;
                    const double ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti;
                    re[a] += tr;        im[a] += ti;
                }
            }
        }
    }

    void inverse (double* re, double* im) const
    {
        for (int i = 0; i < n; ++i) im[i] = -im[i];
        forward (re, im);
        const double s = 1.0 / (double) n;
        for (int i = 0; i < n; ++i) { re[i] *= s; im[i] = -im[i] * s; }
    }
};

//==============================================================================
/** First-order TPT high-pass (DC blocker). */
struct DcBlocker
{
    double g = 0.0, G = 0.0, s = 0.0;
    void prepare (double sr, double fc)
    {
        g = std::tan (kPi * fc / sr);
        G = g / (1.0 + g);
        s = 0.0;
    }
    void reset() { s = 0.0; }
    inline double process (double x) noexcept
    {
        const double v  = (x - s) * G;
        const double lp = v + s;
        s = lp + v;
        return x - lp;
    }
};

//==============================================================================
class PitchCorrectorDsp
{
public:
    static constexpr int    kHistLen           = 384;      // control-rate curve history (≈1.0 s)
    static constexpr int    kHistDivide        = 2;        // push one history point every 2 hops
    static constexpr double kSilenceDbfs       = -65.0;
    static constexpr double kYinFirstDip       = 0.15;     // YIN absolute threshold
    static constexpr double kVoicingThreshold  = 0.30;     // CMND below this (energetic frame) = voiced: gate OPENS
    static constexpr double kSibilantRatio     = 0.45;     // > 4 kHz energy share ...
    static constexpr double kSibilantCmnd      = 0.55;     // ... + aperiodic (CMND > this) ...
    static constexpr double kSibilantLowShare  = 0.30;     // ... + little energy below 1.2 kHz = sibilant
    static constexpr double kHangoverSec       = 0.080;    // voicing hangover on ambiguous frames
    static constexpr int    kSibilantCloseHops = 2;        // confirmed sibilant closes the gate after 2 hops
    static constexpr double kSilenceCloseSec   = 0.020;    // silence closes the gate after 20 ms
    static constexpr double kHumanizeOnsetSec  = 0.10;     // full-speed region right after a note starts
    static constexpr double kHumanizeRampSec   = 0.30;     // then the slow-down eases in over this time
    static constexpr double kHumanizeSlowFactor= 3.0;      // time constant up to 4x at 100 %
    static constexpr double kHumanizeDepth     = 0.35;     // up to 26 % of the drift is left un-corrected
    static constexpr double kVibratoSplitSec   = 0.053;    // ~3 Hz split between pitch centre and vibrato
    static constexpr double kEngageSec         = 0.006;    // 6 ms soft-engage cosine ramp (click-free note onset)
    static constexpr double kMixSmoothSec      = 0.005;    // 5 ms bypass cross-fade smoothing
    static constexpr double kPowerSmoothSec    = 0.250;    // slow unity-gain RMS meter (no pumping: 2-40 Hz ripple untouched)
    static constexpr double kGainSmoothSec     = 0.250;    // slow unity-gain correction smoothing
    static constexpr int    kPeriodHistLen     = 5;        // YIN period median filter length (frames)
    static constexpr double kPeriodSmoothSec   = 0.0025;   // light 1-pole smoothing after the median
    static constexpr double kOctaveGuardRatio  = 1.45;     // period jump vs median > this = suspected octave error
    static constexpr int    kOctaveGuardHold   = 4;        // consecutive outliers before the guard re-anchors
    static constexpr double kEpochWinFrac      = 0.45;     // epoch correlation template length (x period)
    static constexpr double kEpochSearchFrac   = 0.22;     // epoch search radius around the predicted period
    static constexpr double kEpochMinCorr      = 0.35;     // correlation below this -> period prediction is used

    //==========================================================================
    struct Config
    {
        double fmin = 100.0, fmax = 800.0, winSec = 0.011;
        int tauMin = 60, tauMax = 480;          // lag search range (samples)
        int win = 528;                          // YIN integration window (samples)
        int frameLen = 1008;                    // win + tauMax + 1
        int fftN = 1024;                        // >= frameLen
        int hop = 64;                           // control period (samples)
        int latency = 480;                      // reported latency (samples)
        double maxPeriod = 400.0;               // largest output period T_g (samples)
        int ringSize = 4096;                    // input ring (power of two)
        int accSize = 2048;                     // output accumulator ring (power of two)
        int fftIndex = 1;                       // index into fftTables
    };

    struct BandSpec { double fmin, fmax, winSec; };

    static BandSpec bandSpec (int inputType)
    {
        switch (inputType)
        {
            case kSoprano:    return { 196.0, 1100.0, 0.008 };
            case kLowMale:    return {  82.0,  500.0, 0.014 };
            case kInstrument: return {  55.0, 1500.0, 0.014 };
            case kAltoTenor:
            default:          return { 110.0,  800.0, 0.011 };
        }
    }

    // Low-Latency ON  : latency = 1.25 periods of the band's lowest note (trapezoid grains)
    // Low-Latency OFF : latency = 2 periods (full Hann grains, more overlap, higher quality)
    static constexpr double kLowLatFactor   = 1.25;

    // latency = 1.25 (Low-Latency ON) or 2 (OFF) periods of the band's lowest note.
    // The output period T_g is limited to latency - 4 samples so the grain ramp never vanishes.
    Config makeConfig (int inputType, bool lowLatency) const
    {
        Config c;
        const BandSpec b = bandSpec (inputType);
        c.fmin = b.fmin; c.fmax = b.fmax; c.winSec = b.winSec;
        c.tauMax = (int) std::ceil (sr / c.fmin);
        c.tauMin = (int) std::floor (sr / c.fmax);
        if (c.tauMin < 2) c.tauMin = 2;
        c.win = (int) std::ceil (c.winSec * sr);
        c.frameLen = c.win + c.tauMax + 1;                 // +1 lag for parabolic interpolation
        int n = 256;
        while (n < c.frameLen) n <<= 1;
        c.fftN = n;
        c.hop = kHopSamples;
        c.latency = lowLatency ? (int) std::ceil (kLowLatFactor * (double) c.tauMax) : 2 * c.tauMax;
        c.maxPeriod = (double) (c.latency - 4);
        int ring = c.latency + 2 * c.tauMax + std::max (c.frameLen, 256) + 512;
        int rp = 1024; while (rp < ring) rp <<= 1;
        c.ringSize = rp;
        int acc = 2 * c.latency + 2 * c.tauMax + 128;
        int ap = 1024; while (ap < acc) ap <<= 1;
        c.accSize = ap;
        int lg = 8; while ((1 << lg) < n) ++lg;
        c.fftIndex = lg - 8;                                // table index (256 -> 0)
        return c;
    }

    //==========================================================================
    void prepare (double sampleRate)
    {
        sr = (sampleRate > 1000.0) ? sampleRate : 48000.0;

        // FFT tables for every power-of-two size up to the largest frame
        int maxFft = 256;
        for (int t = 0; t < kNumInputTypes; ++t)
            for (int m = 0; m < 2; ++m)
                maxFft = std::max (maxFft, makeConfig (t, m != 0).fftN);
        fftTables.clear();
        for (int n = 256; n <= maxFft; n <<= 1)
        {
            FftTable tb;
            tb.build (n);
            fftTables.push_back (std::move (tb));
        }

        // buffers for the largest possible configuration
        Config big = makeConfig (kInstrument, false);
        for (int t = 0; t < kNumInputTypes; ++t)
        {
            for (int m = 0; m < 2; ++m)
            {
                const Config c = makeConfig (t, m != 0);
                big.ringSize = std::max (big.ringSize, c.ringSize);
                big.accSize  = std::max (big.accSize,  c.accSize);
                big.frameLen = std::max (big.frameLen, c.frameLen);
                big.fftN     = std::max (big.fftN,     c.fftN);
                big.tauMax   = std::max (big.tauMax,   c.tauMax);
                big.latency  = std::max (big.latency,  c.latency);
                big.maxPeriod = std::max (big.maxPeriod, c.maxPeriod);
            }
        }
        maxFrame.assign ((size_t) big.fftN, 0.0);
        fRe.assign ((size_t) big.fftN, 0.0); fIm.assign ((size_t) big.fftN, 0.0);
        tRe.assign ((size_t) big.fftN, 0.0); tIm.assign ((size_t) big.fftN, 0.0);
        cRe.assign ((size_t) big.fftN, 0.0); cIm.assign ((size_t) big.fftN, 0.0);
        pref.assign ((size_t) big.frameLen + 4, 0.0);
        cmndBuf.assign ((size_t) big.tauMax + 4, 1.0);

        for (int ch = 0; ch < 2; ++ch)
        {
            rawRing[ch].assign ((size_t) big.ringSize, 0.0);
            dcRing[ch].assign  ((size_t) big.ringSize, 0.0);
            accRing[ch].assign ((size_t) big.accSize, 0.0);
        }
        anaRing.assign ((size_t) big.ringSize, 0.0);
        wsumRing.assign ((size_t) big.accSize, 0.0);

        // 4 kHz high-band + 1.2 kHz low-band energy meters for the sibilant check
        prepareHighBand (std::min (4000.0, 0.42 * sr));
        prepareLowBand  (std::min (1200.0, 0.42 * sr));
        dcBlock[0].prepare (sr, 25.0);
        dcBlock[1].prepare (sr, 25.0);

        prepared = true;
        configure (curInputType, curLowLatency);
    }

    /** Selects the analysis band and latency mode and resets all streaming state. */
    void configure (int inputType, bool lowLatency)
    {
        if (inputType < 0 || inputType >= kNumInputTypes) inputType = kAltoTenor;
        curInputType = inputType;
        curLowLatency = lowLatency;
        cfg = makeConfig (inputType, lowLatency);
        reset();
    }

    void reset()
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            std::fill (rawRing[ch].begin(), rawRing[ch].end(), 0.0);
            std::fill (dcRing[ch].begin(),  dcRing[ch].end(),  0.0);
            std::fill (accRing[ch].begin(), accRing[ch].end(), 0.0);
        }
        std::fill (anaRing.begin(), anaRing.end(), 0.0);
        std::fill (wsumRing.begin(), wsumRing.end(), 0.0);
        dcBlock[0].reset(); dcBlock[1].reset();
        hpX1 = hpX2 = hpY1 = hpY2 = 0.0;
        hfEnergy = 0.0; lfEnergy = 0.0; allEnergy = 0.0;
        lpX1 = lpX2 = lpY1 = lpY2 = 0.0;
        writeCount = 0; lastAnaCount = 0; hopCounter = 0;

        detVoiced = false; detSibilant = false; detHz = 0.0; detConf = 0.0; detCmnd = 1.0; detRmsDb = -120.0;
        voicedActive = false; wasVoicedActive = false; lastHz = 0.0;
        hangoverHops = 0; sibilantRun = 0; silenceHops = 0;
        for (int i = 0; i < kPeriodHistLen; ++i) periodHist[(size_t) i] = 0.0;
        periodHistHead = 0; periodHistCount = 0; outlierRun = 0; periodSm = 0.0; periodSmValid = false;
        mSlow = 0.0; mSlowValid = false; vibFade = 0.0;
        prevTarget = 0; prevTargetValid = false; sustainSec = 0.0;
        tuneTarget = 0.0; tuneApplied = 0.0; appliedShiftSemis = 0.0;
        tgSamples = 480.0; tinSamples = 480.0; rho = 1.0; outMidiSm = 69.0;
        markActive = false; onsetPending = false; firstGrainOfNote = false; nextMark = 0.0; lastEpoch = 0.0;
        engageLin = 0.0; bypassSm = 0.0; firstBlock = true;
        wetGain = 1.0; eDry = 0.0; eWet = 0.0;
        pubVoiced = false; pubHz = 0.0; pubDetectedMidi = 0.0; pubTargetMidi = 0;
        pubCents = 0.0; pubOutputCents = 0.0; pubConf = 0.0; pubShift = 0.0;
        pubHasTarget = false;
        std::fill (histIn.begin(),  histIn.end(),  1000.0f);
        std::fill (histOut.begin(), histOut.end(), 1000.0f);
        histHead = 0; histFilled = 0;
    }

    int getLatencySamples() const noexcept { return cfg.latency; }
    int getLatencyFor (int inputType, bool lowLatency) const noexcept { return makeConfig (inputType, lowLatency).latency; }
    int getInputType() const noexcept { return curInputType; }
    bool isLowLatency() const noexcept { return curLowLatency; }
    const Config& getConfig() const noexcept { return cfg; }
    double getSampleRate() const noexcept { return sr; }

    //==========================================================================
    void processBlock (float* const* channels, int numChannels, int numSamples, const Parameters& p)
    {
        if (! prepared || numSamples <= 0) return;
        if (numChannels > 2) numChannels = 2;
        if (numChannels <= 0) return;

        // parameters that alter the latency configuration take effect immediately
        if (p.inputType != curInputType || p.lowLatency != curLowLatency)
            configure (p.inputType, p.lowLatency);

        const long long ringMask = (long long) cfg.ringSize - 1;
        const long long accMask  = (long long) cfg.accSize - 1;
        const int D = cfg.latency;
        const bool bypass = p.bypass;
        activeChannels = numChannels;

        // first block after prepare / configure: start the bypass cross-fade at its target
        if (firstBlock) { bypassSm = bypass ? 1.0 : 0.0; firstBlock = false; }
        const double bypassCoeff = 1.0 - std::exp (-1.0 / (kMixSmoothSec * sr));
        const double engageStep  = 1.0 / std::max (1.0, kEngageSec * sr);
        const double powerCoeff  = 1.0 - std::exp (-1.0 / (kPowerSmoothSec * sr));
        const double gainCoeff   = 1.0 - std::exp (-1.0 / (kGainSmoothSec * sr));

        for (int i = 0; i < numSamples; ++i)
        {
            const long long n = writeCount;            // index of the sample written now
            const long long idx = n & ringMask;

            // ---- input: sanitise, raw ring (bit-exact bypass), DC-blocked ring ----
            double mono = 0.0;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                double x = (double) channels[ch][i];
                if (! std::isfinite (x)) x = 0.0;      // NaN / Inf never enter the engine
                rawRing[ch][(size_t) idx] = x;
                const double xd = dcBlock[ch].process (x);
                dcRing[ch][(size_t) idx] = xd;
                mono += (ch == 0) ? xd : 0.0;
                if (ch == 1) mono = 0.5 * (mono + xd);
            }
            anaRing[(size_t) idx] = mono;

            // ---- 4 kHz high-band + 1.2 kHz low-band energy shares (sibilant / unvoiced protection) ----
            {
                const double y = hpB0 * mono + hpB1 * hpX1 + hpB2 * hpX2 - hpA1 * hpY1 - hpA2 * hpY2;
                hpX2 = hpX1; hpX1 = mono; hpY2 = hpY1; hpY1 = y;
                const double a = hfAlpha;
                hfEnergy  += (y * y - hfEnergy) * a;                 // EMA of high-band energy
                const double ly = lpB0 * mono + lpB1 * lpX1 + lpB2 * lpX2 - lpA1 * lpY1 - lpA2 * lpY2;
                lpX2 = lpX1; lpX1 = mono; lpY2 = lpY1; lpY1 = ly;
                lfEnergy  += (ly * ly - lfEnergy) * a;               // EMA of low-band energy
                allEnergy += (mono * mono - allEnergy) * a;
                if (allEnergy < 1e-20) { hfEnergy = 0.0; lfEnergy = 0.0; allEnergy = 0.0; }
            }

            ++writeCount;

            // ---- control rate: YIN analysis + parameter / note logic every hop ----
            if (writeCount - lastAnaCount >= (long long) cfg.hop)
            {
                lastAnaCount = writeCount;
                analyze (n);
                controlUpdate (p);
            }

            // ---- grain scheduler ----
            if (onsetPending)
            {
                // latest waveform epoch at or before (n - D): the first grain then plays the
                // input exactly D samples late, and for an in-tune note every following grain
                // lands on the same grid, keeping the delay rock steady at D.
                // (wait until the latency buffer is full: for long bands the detector can
                //  fire before n reaches D)
                const double centre = (double) n - (double) D;
                if (centre >= std::max (tinSamples, 0.04 * sr))
                {
                    // nearest waveform epoch to (n - D): every grain is then laid down at
                    // p + D, so the delay of the wet signal is exactly D from the first grain on
                    const double p0 = epochNear (centre, 0.5 * tinSamples, tinSamples, n);
                    lastEpoch = p0;
                    nextMark  = lastEpoch + (double) D;
                    markActive = true;
                    firstGrainOfNote = true;
                    onsetPending = false;
                }
            }
            if (markActive && ! voicedActive)
                markActive = false;

            if (markActive)
            {
                const double tg = tgSamples, tin = tinSamples, rh = rho;
                const double support = std::min (2.0 * tg, (double) D - 4.0);    // grain width S (<= latency)
                const double dEff = (double) D + std::max (0.0, rh - 1.0) * support * 0.5;
                for (int guard = 0; guard < 16; ++guard)
                {
                    const double o = nextMark;
                    const double q = o - dEff;
                    // cheap pre-check: nothing can be scheduled until the latest possible read
                    // end (pMark <= q + 0.6) is inside the ring (no correlation work per sample)
                    const double need = q + 0.6 + rh * support * 0.5 + 3.0;
                    if ((double) n < need) break;
                    double pMark;
                    if (firstGrainOfNote)
                    {
                        pMark = lastEpoch;
                    }
                    else
                    {
                        // latest input pitch mark at or before q (+0.6): repeat the previous epoch
                        // while q has not passed the next one (pitch up), otherwise advance by whole
                        // input periods and lock the mark to the waveform phase by cross-correlation
                        // (no peak-picking: the highest lobe of a formant vowel hops between periods).
                        const double cycles = std::floor ((q - lastEpoch) / tin + 1e-6);
                        if (cycles <= 0.0) pMark = lastEpoch;
                        else               pMark = trackEpoch (lastEpoch, tin, cycles, q + 0.6, n);
                        if (pMark > q + 0.6) pMark = lastEpoch;
                    }
                    const double readEnd = pMark + rh * support * 0.5 + 3.0;
                    if ((double) n < readEnd) break;                 // wait until the source samples exist
                    scheduleGrain (o, pMark, tg, support, rh, n);
                    lastEpoch = pMark;
                    firstGrainOfNote = false;
                    nextMark += tg;
                }
            }

            // ---- soft engage: cosine ramp (~6 ms) on every dry->wet gate opening ----
            {
                const double engageTarget = (markActive || voicedActive) ? 1.0 : 0.0;
                if (engageLin < engageTarget) engageLin = std::min (engageTarget, engageLin + engageStep);
                else if (engageLin > engageTarget) engageLin = std::max (engageTarget, engageLin - engageStep);
            }
            const double engage = 0.5 - 0.5 * std::cos (kPi * engageLin);
            bypassSm += ((bypass ? 1.0 : 0.0) - bypassSm) * bypassCoeff;

            // ---- output at time n: dry delay (n - D) / wet overlap-add at accumulator index n ----
            // Always 100 % wet while the voiced gate is open; the delayed dry signal passes
            // only while the gate is closed (unvoiced / sibilant) or the BYPASS switch is ON.
            {
                const long long aidx = n & accMask;
                const double wsRaw = wsumRing[(size_t) aidx];
                const double ws = std::clamp (wsRaw, 0.0, 1.0);
                const double invWs = (wsRaw > 1e-9) ? (1.0 / wsRaw) : 0.0;
                const long long dryIdx = (long long) ((n - (long long) D) & ringMask);
                const bool hasDry = (n >= (long long) D);
                double powDry = 0.0, powWet = 0.0;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const double raw = hasDry ? rawRing[ch][(size_t) dryIdx] : 0.0;
                    const double dryDc = hasDry ? dcRing[ch][(size_t) dryIdx] : 0.0;
                    const double wetAvg = accRing[ch][(size_t) aidx] * invWs;   // overlap-add weighted average
                    const double wet = wetGain * wetAvg;                        // slow unity-gain matched wet
                    const double a = engage * ws;
                    const double proc = dryDc + a * (wet - dryDc);
                    const double out = (bypassSm >= 1.0) ? raw
                                     : (bypassSm <= 0.0) ? proc
                                     : proc * (1.0 - bypassSm) + raw * bypassSm;
                    channels[ch][i] = (float) out;
                    accRing[ch][(size_t) aidx] = 0.0;
                    powDry += dryDc * dryDc;
                    powWet += wetAvg * wetAvg;
                }
                wsumRing[(size_t) aidx] = 0.0;

                // ---- slow unity-gain servo (0.25 s) ----
                // The Hann crossfade between two de-correlated periods costs a little wet RMS
                // for larger shifts; this trims it back to 1:1.  At 0.25 s the loop is far
                // below the 2-40 Hz warble band, so it cannot pump or tremble.
                if (ws > 0.985 && engage > 0.98 && voicedActive)
                {
                    const double invCh = 1.0 / (double) numChannels;
                    eDry += (powDry * invCh - eDry) * powerCoeff;
                    eWet += (powWet * invCh - eWet) * powerCoeff;
                    if (eDry > 1e-7 && eWet > 1e-7)
                    {
                        const double g = std::clamp (std::sqrt (eDry / eWet), 0.5, 2.0);
                        wetGain += (g - wetGain) * gainCoeff;
                    }
                }
            }
        }
    }

    //==========================================================================
    // Live readings for the editor (all updated on the audio thread, read lock-free by the UI)
    bool   isVoiced()          const noexcept { return pubVoiced; }
    double getDetectedHz()     const noexcept { return pubHz; }
    double getDetectedMidi()   const noexcept { return pubDetectedMidi; }
    int    getTargetMidi()     const noexcept { return pubTargetMidi; }
    bool   hasTarget()         const noexcept { return pubHasTarget; }
    double getCents()          const noexcept { return pubCents; }          // detected pitch − target note (cents)
    double getOutputCents()    const noexcept { return pubOutputCents; }    // corrected output − target note (cents)
    double getConfidence()     const noexcept { return pubConf; }
    double getAppliedShiftSemis() const noexcept { return pubShift; }
    double getHighBandRatio()  const noexcept { return (allEnergy > 1e-20) ? hfEnergy / allEnergy : 0.0; }

    const std::array<float, kHistLen>& getHistoryIn()  const noexcept { return histIn; }
    const std::array<float, kHistLen>& getHistoryOut() const noexcept { return histOut; }
    int getHistoryHead() const noexcept { return histHead; }
    int getHistoryCount() const noexcept { return histFilled; }

    //==========================================================================
private:
    static constexpr int kHopSamples = 64;

    bool prepared = false;
    double sr = 48000.0;
    int curInputType = kAltoTenor;
    bool curLowLatency = true;
    Config cfg;
    int activeChannels = 1;

    // FFT + analysis buffers
    std::vector<FftTable> fftTables;
    std::vector<double> maxFrame, fRe, fIm, tRe, tIm, cRe, cIm, pref, cmndBuf;

    // rings
    std::array<std::vector<double>, 2> rawRing, dcRing, accRing;
    std::vector<double> anaRing, wsumRing;

    // DC blocker + high / low band energy meters
    DcBlocker dcBlock[2];
    double hpB0 = 0.0, hpB1 = 0.0, hpB2 = 0.0, hpA1 = 0.0, hpA2 = 0.0;
    double hpX1 = 0.0, hpX2 = 0.0, hpY1 = 0.0, hpY2 = 0.0;
    double lpB0 = 0.0, lpB1 = 0.0, lpB2 = 0.0, lpA1 = 0.0, lpA2 = 0.0;
    double lpX1 = 0.0, lpX2 = 0.0, lpY1 = 0.0, lpY2 = 0.0;
    double hfAlpha = 0.0, hfEnergy = 0.0, lfEnergy = 0.0, allEnergy = 0.0;

    // counters
    long long writeCount = 0, lastAnaCount = 0;
    int hopCounter = 0;

    // detector result
    bool detVoiced = false;
    bool detSibilant = false;
    double detHz = 0.0, detConf = 0.0, detCmnd = 1.0, detRmsDb = -120.0;

    // voicing state (Schmitt trigger + hangover)
    bool voicedActive = false, wasVoicedActive = false;
    int hangoverHops = 0, sibilantRun = 0, silenceHops = 0;
    double lastHz = 0.0;

    // YIN period median filter + octave guard
    double periodHist[kPeriodHistLen] {};
    int periodHistHead = 0, periodHistCount = 0, outlierRun = 0;
    double periodSm = 0.0;
    bool periodSmValid = false;

    // pitch control state
    double mSlow = 0.0; bool mSlowValid = false; double vibFade = 0.0;
    int prevTarget = 0; bool prevTargetValid = false; double sustainSec = 0.0;
    double tuneTarget = 0.0, tuneApplied = 0.0, appliedShiftSemis = 0.0;

    // scheduler inputs (per hop)
    double tgSamples = 480.0, tinSamples = 480.0, rho = 1.0, outMidiSm = 69.0;
    bool markActive = false, onsetPending = false, firstGrainOfNote = false;
    double nextMark = 0.0, lastEpoch = 0.0;

    // click-free dry/wet engagement + bypass cross-fade + slow unity-gain trim
    double engageLin = 0.0, bypassSm = 0.0;
    bool   firstBlock = true;
    double wetGain = 1.0, eDry = 0.0, eWet = 0.0;

    // published readings
    bool pubVoiced = false, pubHasTarget = false;
    double pubHz = 0.0, pubDetectedMidi = 0.0, pubCents = 0.0, pubOutputCents = 0.0, pubConf = 0.0, pubShift = 0.0;
    int pubTargetMidi = 0;
    std::array<float, kHistLen> histIn {}, histOut {};
    int histHead = 0, histFilled = 0;

    //==========================================================================
    void prepareHighBand (double fc)
    {
        const double w0 = 2.0 * kPi * fc / sr;
        const double cw = std::cos (w0), sw = std::sin (w0);
        const double alpha = sw / (2.0 * 0.7071067811865476);
        const double a0 = 1.0 + alpha;
        hpB0 = ((1.0 + cw) * 0.5) / a0;
        hpB1 = (-(1.0 + cw)) / a0;
        hpB2 = ((1.0 + cw) * 0.5) / a0;
        hpA1 = (-2.0 * cw) / a0;
        hpA2 = (1.0 - alpha) / a0;
        hfAlpha = 1.0 - std::exp (-1.0 / (sr * 0.005));
    }

    void prepareLowBand (double fc)
    {
        const double w0 = 2.0 * kPi * fc / sr;
        const double cw = std::cos (w0), sw = std::sin (w0);
        const double alpha = sw / (2.0 * 0.7071067811865476);
        const double a0 = 1.0 + alpha;
        lpB0 = ((1.0 - cw) * 0.5) / a0;
        lpB1 = (1.0 - cw) / a0;
        lpB2 = ((1.0 - cw) * 0.5) / a0;
        lpA1 = (-2.0 * cw) / a0;
        lpA2 = (1.0 - alpha) / a0;
    }

    inline double monoAt (long long j) const noexcept
    {
        return anaRing[(size_t) (j & ((long long) cfg.ringSize - 1))];
    }

    inline double monoAtF (double pos) const noexcept
    {
        const long long mask = (long long) cfg.ringSize - 1;
        const long long i = (long long) std::floor (pos);
        const double f = pos - (double) i;
        const double a = anaRing[(size_t) (i & mask)];
        const double b = anaRing[(size_t) ((i + 1) & mask)];
        return a + (b - a) * f;
    }

    inline double monoSmoothed (long long j) const noexcept
    {
        const long long m = (long long) cfg.ringSize - 1;
        const double a = anaRing[(size_t) ((j - 1) & m)];
        const double b = anaRing[(size_t) (j & m)];
        const double c = anaRing[(size_t) ((j + 1) & m)];
        return 0.25 * a + 0.5 * b + 0.25 * c;
    }

    inline double readHermite (const std::vector<double>& ring, double pos) const noexcept
    {
        const long long mask = (long long) cfg.ringSize - 1;
        const long long i = (long long) std::floor (pos);
        const double f = pos - (double) i;
        const double xm = ring[(size_t) ((i - 1) & mask)];
        const double x0 = ring[(size_t) (i & mask)];
        const double x1 = ring[(size_t) ((i + 1) & mask)];
        const double x2 = ring[(size_t) ((i + 2) & mask)];
        const double c1 = 0.5 * (x1 - xm);
        const double c2 = xm - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
        const double c3 = 0.5 * (x2 - xm) + 1.5 * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }

    //==========================================================================
    //  Pitch mark (epoch) search: the highest point of the smoothed waveform in
    //  [centre - halfWidth, centre + halfWidth]; if that lands on a window edge the
    //  walk continues along the rising slope so a peak sitting on the boundary is
    //  still found exactly.
    //==========================================================================
    double epochNear (double centre, double halfWidth, double tin, long long n) const
    {
        int a = (int) std::llround (centre - halfWidth);
        int b = (int) std::llround (centre + halfWidth);
        a = std::max (a, 1);
        b = (int) std::min<long long> (b, n - 1);
        if (b < a) return centre;
        int best = a;
        double bestV = -1.0e300;
        for (int j = a; j <= b; ++j)
        {
            const double v = monoSmoothed (j);
            if (v > bestV) { bestV = v; best = j; }
        }
        int dir = 0;
        if (best == b) dir = +1;
        else if (best == a) dir = -1;
        int walked = 0;
        const int cap = (int) std::max (2.0, tin);
        while (dir != 0 && walked < cap)
        {
            const int nx = best + dir;
            if (nx < 1 || nx > n - 1) break;
            const double v = monoSmoothed (nx);
            if (v >= bestV) { best = nx; bestV = v; ++walked; }
            else break;
        }
        // sub-sample peak refinement (parabolic interpolation) keeps the delay
        // rock steady instead of rounding the mark to the nearest sample
        if (best > 1 && best < n - 1)
        {
            const double s0 = monoSmoothed (best - 1);
            const double s1 = monoSmoothed (best);
            const double s2 = monoSmoothed (best + 1);
            const double den = s0 - 2.0 * s1 + s2;
            if (std::fabs (den) > 1e-12)
            {
                const double off = 0.5 * (s0 - s2) / den;
                if (std::fabs (off) <= 0.6) return (double) best + off;
            }
        }
        return (double) best;
    }

    //==========================================================================
    //  YIN / CMND pitch detector
    //==========================================================================
    void analyze (long long n)
    {
        const int L = cfg.frameLen, W = cfg.win, tauMax = cfg.tauMax, tauMin = cfg.tauMin, N = cfg.fftN;
        const long long rmask = (long long) cfg.ringSize - 1;

        double* fr = maxFrame.data();
        for (int i = 0; i < L; ++i) fr[i] = anaRing[(size_t) ((n - (long long) i) & rmask)];
        for (int i = L; i < N; ++i) fr[i] = 0.0;

        // template = newest W samples; lags look backwards in time
        for (int i = 0; i < N; ++i) { fRe[i] = fr[i]; fIm[i] = 0.0; }
        for (int i = 0; i < W; ++i) { tRe[i] = fr[i]; tIm[i] = 0.0; }
        for (int i = W; i < N; ++i) { tRe[i] = 0.0; tIm[i] = 0.0; }

        double et = 0.0;
        pref[0] = 0.0;
        for (int i = 0; i < L; ++i)
        {
            const double e = fr[i] * fr[i];
            pref[i + 1] = pref[i] + e;
        }
        et = pref[W];

        const FftTable& tb = fftTables[(size_t) cfg.fftIndex];
        tb.forward (fRe.data(), fIm.data());
        tb.forward (tRe.data(), tIm.data());
        for (int k = 0; k < N; ++k)
        {
            cRe[k] = tRe[k] * fRe[k] + tIm[k] * fIm[k];       // conj(T) * F
            cIm[k] = tRe[k] * fIm[k] - tIm[k] * fRe[k];
        }
        tb.inverse (cRe.data(), cIm.data());                 // cRe[tau] = r(tau)

        // difference function + cumulative mean normalised difference
        double running = 0.0;
        for (int tau = 1; tau <= tauMax + 1; ++tau)
        {
            const double ef = pref[tau + W] - pref[tau];
            double d = et + ef - 2.0 * cRe[tau];
            if (d < 0.0) d = 0.0;
            running += d;
            cmndBuf[(size_t) tau] = (running > 1e-30) ? d * (double) tau / running : 1.0;
        }

        const double rmsDb = 10.0 * std::log10 (et / (double) W + 1e-30);
        detRmsDb = rmsDb;
        const bool energetic = (rmsDb > kSilenceDbfs);

        // first dip below the YIN absolute threshold (from tauMin), else global minimum
        int tauEst = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
        {
            if (cmndBuf[(size_t) tau] < kYinFirstDip)
            {
                while (tau + 1 <= tauMax + 1 && cmndBuf[(size_t) (tau + 1)] < cmndBuf[(size_t) tau])
                    ++tau;
                tauEst = std::min (tau, tauMax);
                break;
            }
        }
        double minVal = 1.0;
        if (tauEst < 0)
        {
            double bestV = 2.0;
            int bestT = tauMin;
            for (int tau = tauMin; tau <= tauMax; ++tau)
                if (cmndBuf[(size_t) tau] < bestV) { bestV = cmndBuf[(size_t) tau]; bestT = tau; }
            tauEst = bestT;
            minVal = bestV;
        }
        else
        {
            minVal = cmndBuf[(size_t) tauEst];
        }

        // parabolic interpolation around the minimum
        double refined = (double) tauEst;
        if (tauEst > 1 && tauEst < tauMax + 1)
        {
            const double a = cmndBuf[(size_t) (tauEst - 1)];
            const double b = cmndBuf[(size_t) tauEst];
            const double c = cmndBuf[(size_t) (tauEst + 1)];
            const double den = a - 2.0 * b + c;
            if (std::fabs (den) > 1e-14)
            {
                const double off = 0.5 * (a - c) / den;
                if (std::fabs (off) < 1.0) refined = (double) tauEst + off;
            }
        }
        if (refined < 1.0) refined = 1.0;

        const double hfRatio = (allEnergy > 1e-20) ? hfEnergy / allEnergy : 0.0;
        const double lfShare = (allEnergy > 1e-20) ? lfEnergy / allEnergy : 0.0;
        // a real sibilant is almost all above 4 kHz, has almost nothing below 1.2 kHz and is
        // aperiodic: a breathy voiced vowel (high band present, strong low band, voiced CMND)
        // is never mistaken for one.
        detSibilant = (hfRatio > kSibilantRatio) && (lfShare < kSibilantLowShare) && (minVal > kSibilantCmnd);
        const bool sibilant = detSibilant;

        // The lagged half of the frame must also carry signal: right after a
        // syllable starts (the older part of the frame is silence) the YIN
        // minimum would be biased, so wait until the whole frame is filled.
        const double eOld = pref[L] - pref[W];
        const bool frameSettled = (eOld / (double) (L - W)) > 0.20 * (et / (double) W);

        detCmnd = minVal;
        detConf = std::clamp (1.0 - minVal, 0.0, 1.0);
        detHz = sr / refined;
        detVoiced = energetic && frameSettled && (minVal < kVoicingThreshold) && ! sibilant
                    && (tauEst >= tauMin) && (tauEst <= tauMax) && (detHz >= cfg.fmin * 0.98) && (detHz <= cfg.fmax * 1.02);
    }

    //==========================================================================
    int snapToAllowed (double m, uint32_t allowed, int current) const
    {
        int best = 0;
        double bestD = 1.0e9;
        const int base = (int) std::floor (m);
        for (int nt = base - 7; nt <= base + 8; ++nt)
        {
            const int pc = ((nt % 12) + 12) % 12;
            if ((allowed >> pc) & 1u)
            {
                const double d = std::fabs (m - (double) nt);
                if (d < bestD - 1e-12) { bestD = d; best = nt; }
            }
        }
        if (current != INT_MIN)
        {
            const int pc = ((current % 12) + 12) % 12;
            if ((allowed >> pc) & 1u)
            {
                const double dc = std::fabs (m - (double) current);
                if (dc <= bestD + 0.12) best = current;      // 12-cent stickiness
            }
        }
        return best;
    }

    void pushHistory (float inCents, float outCents)
    {
        if (++hopCounter % kHistDivide != 0) return;
        histIn[(size_t) histHead]  = inCents;
        histOut[(size_t) histHead] = outCents;
        histHead = (histHead + 1) % kHistLen;
        if (histFilled < kHistLen) ++histFilled;
    }

    //==========================================================================
    //  control loop (once per hop)
    //==========================================================================
    /** 5-frame median of the YIN period + octave-jump guard + light 1-pole smoothing. */
    double filterPeriod (double raw, double hopSec)
    {
        if (periodHistCount >= 2)
        {
            double tmp[kPeriodHistLen];
            for (int i = 0; i < periodHistCount; ++i) tmp[i] = periodHist[(size_t) i];
            std::sort (tmp, tmp + periodHistCount);
            const double med = tmp[periodHistCount / 2];
            if (raw > med * kOctaveGuardRatio || raw < med / kOctaveGuardRatio)
            {
                if (++outlierRun < kOctaveGuardHold)
                    return periodSmValid ? periodSm : med;      // reject the octave spike, hold
                periodHistCount = 0; outlierRun = 0;             // persistent = real note change: re-anchor
            }
            else outlierRun = 0;
        }
        periodHist[(size_t) periodHistHead] = raw;
        periodHistHead = (periodHistHead + 1) % kPeriodHistLen;
        if (periodHistCount < kPeriodHistLen) ++periodHistCount;
        double tmp[kPeriodHistLen];
        for (int i = 0; i < periodHistCount; ++i) tmp[i] = periodHist[(size_t) i];
        std::sort (tmp, tmp + periodHistCount);
        const double med = tmp[periodHistCount / 2];
        if (! periodSmValid) { periodSm = med; periodSmValid = true; }
        else periodSm += (med - periodSm) * (1.0 - std::exp (-hopSec / kPeriodSmoothSec));
        return periodSm;
    }

    void controlUpdate (const Parameters& p)
    {
        const double hopSec = (double) cfg.hop / sr;
        const double refP = (p.refPitchHz > 100.0) ? p.refPitchHz : 440.0;

        // ---- YIN period filter: median + octave guard + light smoothing ----
        double f0Det = detHz;
        if (detVoiced && detHz > 1.0)
        {
            f0Det = sr / filterPeriod (sr / detHz, hopSec);
            lastHz = f0Det;
        }

        // ---- voicing gate: Schmitt trigger + hangover ----
        //  open  : voiced frame (CMND < 0.30, energetic, settled)
        //  stay  : ambiguous / aperiodic frames (CMND >= 0.30) coast on the last pitch for
        //          up to 80 ms before the gate can close — the Schmitt hold band
        //  close : confirmed sibilant (2 hops: > 45 % above 4 kHz, < 30 % below 1.2 kHz and
        //          CMND >= 0.55), 20 ms of silence, or 80 ms of ambiguous frames.
        //  No more frame-by-frame dry/wet chatter on real vocals.
        if (voicedActive)
        {
            if (detVoiced)
            {
                hangoverHops = 0; sibilantRun = 0; silenceHops = 0;
            }
            else
            {
                if (detRmsDb < kSilenceDbfs) ++silenceHops; else silenceHops = 0;
                const bool confirmedSibilant = detSibilant && (detCmnd >= kSibilantCmnd);
                if (confirmedSibilant) ++sibilantRun; else sibilantRun = 0;
                ++hangoverHops;
                const bool closeBySibilant = sibilantRun >= kSibilantCloseHops;
                const bool closeBySilence  = silenceHops * (double) cfg.hop >= kSilenceCloseSec * sr;
                const bool closeByHangover = hangoverHops * (double) cfg.hop >= kHangoverSec * sr;
                if (closeBySibilant || closeBySilence || closeByHangover)
                {
                    voicedActive = false;
                    hangoverHops = 0; sibilantRun = 0; silenceHops = 0;
                    periodHistCount = 0; outlierRun = 0; periodSmValid = false;
                }
            }
        }
        else if (detVoiced)
        {
            voicedActive = true;
            hangoverHops = 0; sibilantRun = 0; silenceHops = 0;
            lastHz = f0Det;
        }

        if (voicedActive && ! wasVoicedActive)
        {
            onsetPending = true;
            mSlowValid = false; vibFade = 0.0; prevTargetValid = false; sustainSec = 0.0;
            tuneApplied = 0.0; tuneTarget = 0.0;
            eDry = 0.0; eWet = 0.0;                       // fresh unity-gain meter for the new note
        }
        wasVoicedActive = voicedActive;

        if (! voicedActive)
        {
            pubVoiced = false; pubHz = 0.0; pubCents = 0.0; pubOutputCents = 0.0;
            pubTargetMidi = 0; pubConf = detConf; pubShift = 0.0; pubHasTarget = false;
            mSlowValid = false; prevTargetValid = false; sustainSec = 0.0;
            tuneApplied = 0.0; tuneTarget = 0.0; appliedShiftSemis = 0.0;
            tgSamples = tinSamples = sr / 440.0; rho = 1.0; outMidiSm = 69.0;
            pushHistory (1000.0f, 1000.0f);
            return;
        }

        const double f0 = detVoiced ? f0Det : lastHz;
        if (f0 <= 1.0) return;
        const double m = 69.0 + 12.0 * std::log (f0 / refP) / std::log (2.0);

        const uint32_t allowed = scaleMask (p.key, p.scale) & (p.noteMask & 0xFFFu);

        // ---- vibrato split: one-pole ~3 Hz pitch centre + fast vibrato component ----
        // (|HP(5.5 Hz)| = 1.00 -> natural vibrato passes untouched; slow drift is corrected)
        if (! mSlowValid) { mSlow = m; mSlowValid = true; vibFade = 0.0; }
        const double err = m - mSlow;
        if (std::fabs (err) > 1.2) { mSlow = m; vibFade = 0.0; }          // note jump: re-anchor
        else mSlow += err * (1.0 - std::exp (-hopSec / kVibratoSplitSec));
        const double pVib = std::clamp (m - mSlow, -0.8, 0.8);
        vibFade += (1.0 - vibFade) * (1.0 - std::exp (-hopSec / 0.030));

        int targetNote = 0;
        const bool haveTarget = (allowed != 0u);
        if (haveTarget)
        {
            targetNote = snapToAllowed (m, allowed, prevTargetValid ? prevTarget : INT_MIN);
            if (! prevTargetValid || targetNote != prevTarget) sustainSec = 0.0;
            prevTarget = targetNote; prevTargetValid = true;
            sustainSec += hopSec;
            tuneTarget = (double) (targetNote + p.transposeSt) - mSlow;
        }
        else
        {
            prevTargetValid = false; sustainSec = 0.0; tuneTarget = 0.0;
        }

        // ---- Humanize: on a sustained note the correction slows down and keeps some drift ----
        const double hum = std::clamp (p.humanize, 0.0, 100.0) * 0.01;
        const double ramp = std::clamp ((sustainSec - kHumanizeOnsetSec) / kHumanizeRampSec, 0.0, 1.0);
        const double h = hum * ramp;
        const double depth = 1.0 / (1.0 + kHumanizeDepth * h);
        const double baseTau = (p.retuneMs <= 0.05) ? 0.0005 : (p.retuneMs * 0.001);
        const double tauEff = baseTau * (1.0 + kHumanizeSlowFactor * h);
        const double alpha = 1.0 - std::exp (-hopSec / tauEff);
        tuneApplied += (tuneTarget * depth - tuneApplied) * alpha;

        // ---- vibrato gain (0 dB -> x1 natural, +12 dB -> x2, -12 dB -> x0.5) ----
        const double gv = std::pow (2.0, std::clamp (p.vibratoDb, -12.0, 12.0) / 12.0);
        const double vibSemis = haveTarget ? (gv - 1.0) * pVib * vibFade : 0.0;

        double shift = tuneApplied + vibSemis;
        appliedShiftSemis = shift;

        // ---- period floor: the output period can never exceed the latency buffer allows ----
        const double minOutHz = sr / cfg.maxPeriod;
        double outF = f0 * std::pow (2.0, shift / 12.0);
        if (outF < minOutHz) { shift += 12.0 * std::log (minOutHz / outF) / std::log (2.0); outF = minOutHz; }
        appliedShiftSemis = shift;

        tinSamples = sr / f0;
        outMidiSm = mSlow + shift;
        double outF2 = refP * std::pow (2.0, (outMidiSm - 69.0) / 12.0);
        if (outF2 < minOutHz) outF2 = minOutHz;
        tgSamples = sr / outF2;

        // ---- grain read rate rho (formant control) ----
        //   Formant Preservation ON : the first +-2 semitones (the pitch-correction range) are
        //       pure PSOLA grain copy (rho = 1, formants stay put).  Any Transpose amount beyond
        //       +-2 st is taken by resampling the grain (rho != 1): grain copy PSOLA cannot create
        //       harmonics that are absent in the source, so large transposes need it.
        //   Formant Preservation OFF: the whole shift is resampled (rho = r), formants follow pitch.
        //   FORMANT (fine shift) multiplies rho by 2^(st/12) in either mode.
        static constexpr double kPsolaRangeSt = 2.0;
        double rhoCore;
        if (p.formantPreserve)
            rhoCore = std::pow (2.0, (shift - std::clamp (shift, -kPsolaRangeSt, kPsolaRangeSt)) / 12.0);
        else
            rhoCore = std::pow (2.0, shift / 12.0);
        rho = rhoCore * std::pow (2.0, std::clamp (p.formantShiftSt, -4.0, 4.0) / 12.0);

        // ---- publish ----
        pubVoiced = true; pubHz = f0; pubConf = detConf;
        pubDetectedMidi = m;
        pubHasTarget = haveTarget;
        pubTargetMidi = haveTarget ? (targetNote + p.transposeSt) : 0;
        pubCents = haveTarget ? (m - (double) targetNote) * 100.0 : 0.0;
        pubOutputCents = haveTarget ? (m + shift - (double) (targetNote + p.transposeSt)) * 100.0 : 0.0;
        pubShift = shift;
        pushHistory (haveTarget ? (float) pubCents : 1000.0f,
                     haveTarget ? (float) pubOutputCents : 1000.0f);
    }

    //==========================================================================
    //  Epoch tracker: the input pitch mark one whole number of periods after `lastEpoch`,
    //  locked to the waveform phase by normalised cross-correlation with the previous
    //  epoch's template (search +-kEpochSearchFrac around cycles * tin, never past q+0.6),
    //  then refined to the nearest smoothed waveform peak (parabolic sub-sample).
    //  Returns the predicted position when the correlation is too weak or the ring has
    //  not yet received the searched samples.
    //==========================================================================
    double trackEpoch (double e0, double tin, double cycles, double qLimitPos, long long n) const
    {
        const double pred = e0 + (double) cycles * tin;
        const int W = std::clamp ((int) std::floor (kEpochWinFrac * tin), 16, 192);
        int lo = (int) std::floor (cycles * tin - kEpochSearchFrac * tin);
        int hi = (int) std::ceil  (cycles * tin + kEpochSearchFrac * tin);
        if (lo < 1) lo = 1;
        const int qLimit = (int) std::floor (qLimitPos - e0);
        const int avail  = (int) ((n - 2) - (long long) W - (long long) std::llround (e0));
        hi = std::min (hi, std::min (qLimit, avail));
        if (hi < lo) return pred;

        double t[192];
        double eT = 0.0;
        for (int j = 0; j < W; ++j) { const double v = monoAtF (e0 + (double) j); t[j] = v; eT += v * v; }
        if (eT < 1e-12) return pred;

        auto corrAt = [&] (int lag)
        {
            double cc = 0.0, eC = 0.0;
            for (int j = 0; j < W; ++j)
            {
                const double c = monoAtF (e0 + (double) (lag + j));
                cc += t[j] * c; eC += c * c;
            }
            return cc / std::sqrt (eT * eC + 1e-30);
        };

        double bestR = -2.0;
        int bestLag = lo;
        for (int lag = lo; lag <= hi; ++lag)
        {
            const double r = corrAt (lag);
            if (r > bestR) { bestR = r; bestLag = lag; }
        }
        if (bestR < kEpochMinCorr) return pred;

        // integer correlation lock -> refine to the waveform peak nearest the candidate.
        // (Parabolic interpolation on the waveform gives exact sub-sample epochs; the raw
        //  correlation peak of a short template is biased for near-sinusoidal signals.)
        const double c = e0 + (double) bestLag;
        const double half = std::max (2.0, 0.15 * tin);
        int a = (int) std::ceil (c - half);
        int b = (int) std::floor (std::min (c + half, qLimitPos));
        a = std::max (a, 2);
        if (b < a) return pred;
        int best = a;
        double bestV = monoSmoothed (best);
        for (int j = a + 1; j <= b; ++j)
        {
            const double v = monoSmoothed (j);
            if (v > bestV) { bestV = v; best = j; }
        }
        const double s0 = monoSmoothed (best - 1);
        const double s1 = monoSmoothed (best);
        const double s2 = monoSmoothed (best + 1);
        const double den = s0 - 2.0 * s1 + s2;
        double off = 0.0;
        if (std::fabs (den) > 1e-12) off = std::clamp (0.5 * (s0 - s2) / den, -0.5, 0.5);
        const double pk = (double) best + off;
        if (pk > qLimitPos) return pred;
        return pk;
    }

    //==========================================================================
    //  One overlap-add grain: raised-cosine trapezoid, 2*tg wide full Hann when the
    //  support allows it, narrower (trapezoid with ramp length S - tg) when tg > L/2.
    //  pMark is the input epoch the grain is centred on (already chosen by the caller).
    //==========================================================================
    void scheduleGrain (double o, double pMark, double tg, double support, double rh, long long n)
    {
        // ---- window: flat top with raised-cosine ramps (Hann when support == 2*tg) ----
        const double halfS = support * 0.5;
        const double ramp = std::max (support - tg, 1.0);        // ramp length (>= 1 sample)
        const double flat = std::max (halfS - ramp, 0.0);        // plateau half-width

        const int j0nat = (int) std::ceil (o - halfS);
        const int j1 = (int) std::floor (o + halfS);
        int j0 = j0nat;
        if (n > j0) j0 = (int) n;                                // nothing already emitted
        if (j0 > j1) return;

        const long long amask = (long long) cfg.accSize - 1;

        // ---- zero-mean grain: subtract the grain's own weighted mean so the overlap-add
        //      carries no DC leakage when the hop differs from the input period (r != 1).
        //      The mean is always taken over the complete natural grain window (j0nat..j1),
        //      even when the first samples were already in the past (onset clamp): a mean
        //      over a truncated slice would be a large false DC step = audible pop.
        double sumW = 0.0;
        double sumX[2] { 0.0, 0.0 };
        for (int j = j0nat; j <= j1; ++j)
        {
            const double u = (double) j - o;
            const double au = std::fabs (u);
            double w = 1.0;
            if (au > flat)
            {
                const double t = std::min (1.0, (au - flat) / ramp);
                w = 0.5 + 0.5 * std::cos (kPi * t);
            }
            if (w <= 0.0) continue;
            const double rp = pMark + rh * u;
            for (int ch = 0; ch < activeChannels; ++ch) sumX[ch] += w * readHermite (dcRing[ch], rp);
            sumW += w;
        }
        const double invW = (sumW > 1e-12) ? (1.0 / sumW) : 0.0;
        double grainDc[2] { 0.0, 0.0 };
        for (int ch = 0; ch < activeChannels; ++ch) grainDc[ch] = sumX[ch] * invW;

        for (int j = j0; j <= j1; ++j)
        {
            const double u = (double) j - o;
            const double au = std::fabs (u);
            double w = 1.0;
            if (au > flat)
            {
                const double t = std::min (1.0, (au - flat) / ramp);
                w = 0.5 + 0.5 * std::cos (kPi * t);
            }
            if (w <= 0.0) continue;
            const double rp = pMark + rh * u;
            const long long idx = (long long) j & amask;
            for (int ch = 0; ch < activeChannels; ++ch)
                accRing[ch][(size_t) idx] += w * (readHermite (dcRing[ch], rp) - grainDc[ch]);
            wsumRing[(size_t) idx] += w;
        }
    }
};

} // namespace jpitch
