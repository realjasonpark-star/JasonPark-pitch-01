#pragma once

#include <array>
#include <atomic>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "PitchDsp.h"

//==============================================================================
/**
    JasonPark Pitch-01 — Feelghood Edition.

    Ultra-low-latency real-time vocal pitch corrector:

      * time-domain YIN / CMND pitch detection (FFT cross-correlation in double)
      * low-latency TD-PSOLA style ring-buffer pitch shifter (grain copy keeps the
        formants; grain resampling for large transposes / FORMANT control)
      * voiced / unvoiced protection gate: sibilants (ㅅ/ㅊ/ㅍ) and breath stay dry
      * 12-note key/scale quantiser with individual note Remove/Bypass switches
      * RETUNE SPEED (0-400 ms), HUMANIZE (sustained notes keep natural drift),
        FLEX / VIBRATO (-12..+12 dB), FORMANT (preserve + fine shift),
        A4 reference (430-450 Hz), TRANSPOSE (-12..+12 st), MIX, BYPASS and
        LOW-LATENCY (1.25 periods vs 2 periods of the band's lowest note)

    The complete DSP lives in PitchDsp.h (juce-free, 64-bit double, shared with
    the numeric verification harness). This class wires it to JUCE parameters
    (APVTS), reports the exact latency (setLatencySamples) to the DAW and
    publishes lock-free readings for the OLED editor.
*/
class JasonParkPitchAudioProcessor final : public juce::AudioProcessor
{
public:
    //==============================================================================
    JasonParkPitchAudioProcessor();
    ~JasonParkPitchAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    /** APVTS parameter identifiers (shared with the editor and saved state). */
    static constexpr const char* paramBypass         = "bypass";
    static constexpr const char* paramInputType      = "inputType";
    static constexpr const char* paramKey            = "key";
    static constexpr const char* paramScale          = "scale";
    static constexpr const char* paramRetuneSpeed    = "retuneSpeed";
    static constexpr const char* paramHumanize       = "humanize";
    static constexpr const char* paramVibrato        = "vibrato";
    static constexpr const char* paramFormantPreserve= "formantPreserve";
    static constexpr const char* paramFormantShift   = "formantShift";
    static constexpr const char* paramRefPitch       = "refPitch";
    static constexpr const char* paramTranspose      = "transpose";
    static constexpr const char* paramMix            = "mix";
    static constexpr const char* paramLowLatency     = "lowLatency";
    /** "note0" (C) .. "note11" (B): individual note Remove / Bypass switches. */
    static constexpr const char* paramNotePrefix     = "note";
    static int noteParamIndex (int pitchClass) noexcept { return pitchClass; }

    static constexpr int maxChannels = 2;
    static constexpr int numNotes    = 12;

    /** The value tree state holds every parameter, so DAWs can automate them and
        presets can be saved / restored in one go. */
    juce::AudioProcessorValueTreeState apvts;

    //==============================================================================
    // Lock-free readings for the editor (written on the audio thread)
    bool   isVoiced()            const noexcept;
    double getDetectedHz()       const noexcept;
    double getDetectedMidi()     const noexcept;
    int    getTargetMidi()       const noexcept;
    bool   hasTarget()           const noexcept;
    double getCents()            const noexcept;   // detected pitch − target note (cents)
    double getOutputCents()      const noexcept;   // corrected output − target note (cents)
    double getConfidence()       const noexcept;
    double getAppliedShiftSemis()const noexcept;
    int    getReportedLatencySamples() const noexcept;
    double getLatencyMs()        const noexcept;
    double getSampleRateHz()     const noexcept;
    /** Scale pitch-class mask (12 bits, bit 0 = C) for the current key & scale. */
    int    getScaleMask()        const noexcept;

    /** Copy the control-rate pitch trace history (chronological order, 1000 = invalid). */
    void copyPitchHistory (float* destIn, float* destOut, int& count) const noexcept;
    static constexpr int kHistLen = jpitch::PitchCorrectorDsp::kHistLen;

private:
    //==============================================================================
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    //==============================================================================
    std::atomic<float>* bypassParam          = nullptr;
    std::atomic<float>* inputTypeParam       = nullptr;
    std::atomic<float>* keyParam             = nullptr;
    std::atomic<float>* scaleParam           = nullptr;
    std::atomic<float>* retuneSpeedParam     = nullptr;
    std::atomic<float>* humanizeParam        = nullptr;
    std::atomic<float>* vibratoParam         = nullptr;
    std::atomic<float>* formantPreserveParam = nullptr;
    std::atomic<float>* formantShiftParam    = nullptr;
    std::atomic<float>* refPitchParam        = nullptr;
    std::atomic<float>* transposeParam       = nullptr;
    std::atomic<float>* mixParam             = nullptr;
    std::atomic<float>* lowLatencyParam      = nullptr;
    std::atomic<float>* noteParams[numNotes] {};

    double currentSampleRate = 48000.0;
    int    maxBlockSize      = 0;
    bool   prepared          = false;
    int    lastReportedLatency = -1;

    jpitch::PitchCorrectorDsp dsp;

    // published readings
    std::atomic<bool>   voicedAtomic       { false };
    std::atomic<double> detectedHzAtomic   { 0.0 };
    std::atomic<double> detectedMidiAtomic { 0.0 };
    std::atomic<int>    targetMidiAtomic   { 0 };
    std::atomic<bool>   hasTargetAtomic    { false };
    std::atomic<double> centsAtomic        { 0.0 };
    std::atomic<double> outputCentsAtomic  { 0.0 };
    std::atomic<double> confidenceAtomic   { 0.0 };
    std::atomic<double> shiftAtomic        { 0.0 };
    std::atomic<int>    latencySamplesAtomic { 0 };
    std::atomic<int>    scaleMaskAtomic    { 0 };

    // control-rate pitch trace snapshot for the UI thread (display only; a torn float is harmless)
    mutable std::array<float, kHistLen> histInSnapshot {}, histOutSnapshot {};
    mutable std::atomic<int> histSnapshotCount { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JasonParkPitchAudioProcessor)
};
