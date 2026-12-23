#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <cstring>

//==============================================================================
namespace
{
    const juce::StringArray kInputTypeChoices { "Soprano", "Alto\u00b7Tenor", "Low Male", "Instrument" };
    const juce::StringArray kKeyChoices { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const juce::StringArray kScaleChoices { "Chromatic", "Major", "Minor", "Pentatonic" };
    const juce::StringArray kNoteNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
JasonParkPitchAudioProcessor::createParameterLayout()
{
    using namespace juce;

    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { paramBypass, 1 }, "Bypass", false));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { paramInputType, 1 }, "Input Type",
                                                         kInputTypeChoices, 1));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { paramKey, 1 }, "Key", kKeyChoices, 0));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { paramScale, 1 }, "Scale",
                                                         kScaleChoices, 1));

    // individual note Remove / Bypass switches (C .. B)
    // Default = the notes of the default Key/Scale (C Major: C D E F G A B on,
    // the five black keys off). The editor re-syncs this mask automatically
    // whenever KEY or SCALE changes; clicking a key still toggles it individually.
    const uint32_t defaultNoteMask = jpitch::scaleMask (0, jpitch::kMajor);
    for (int pc = 0; pc < numNotes; ++pc)
        layout.add (std::make_unique<AudioParameterBool> (ParameterID { String (paramNotePrefix) + String (pc), 1 },
                                                           "Note " + kNoteNames[pc],
                                                           ((defaultNoteMask >> pc) & 1u) != 0));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramRetuneSpeed, 1 }, "Retune Speed",
        NormalisableRange<float> (0.0f, 400.0f, 0.1f), 50.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return v < 0.05f ? String ("HARD TUNE") : String (roundToInt (v)) + " ms"; })
            .withLabel ("ms")));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramHumanize, 1 }, "Humanize",
        NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return String (roundToInt (v)) + " %"; }).withLabel ("%")));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramVibrato, 1 }, "Flex / Vibrato",
        NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return (v > 0.05f ? String ("+") : String()) + String (v, 1) + " dB"; })
            .withLabel ("dB")));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { paramFormantPreserve, 1 },
                                                      "Formant Preservation", true));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramFormantShift, 1 }, "Formant",
        NormalisableRange<float> (-4.0f, 4.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return (v > 0.05f ? String ("+") : String()) + String (v, 1) + " st"; })
            .withLabel ("st")));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramRefPitch, 1 }, "A4 Reference",
        NormalisableRange<float> (430.0f, 450.0f, 0.1f), 440.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return String (v, 1) + " Hz"; }).withLabel ("Hz")));

    layout.add (std::make_unique<AudioParameterInt> (
        ParameterID { paramTranspose, 1 }, "Transpose", -12, 12, 0,
        AudioParameterIntAttributes().withStringFromValueFunction (
            [] (int v, int) { return (v > 0 ? String ("+") : String()) + String (v) + " st"; })));

    // LEGACY parameter, kept only so old sessions / DAW state load cleanly: the engine is
    // always 100 % wet now and the MIX knob is gone from the panel (value is ignored).
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramMix, 1 }, "Mix (legacy, always 100%)",
        NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return String (roundToInt (v)) + " %"; }).withLabel ("%")));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { paramLowLatency, 1 }, "Low Latency", true));

    return layout;
}

//==============================================================================
JasonParkPitchAudioProcessor::JasonParkPitchAudioProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    bypassParam          = apvts.getRawParameterValue (paramBypass);
    inputTypeParam       = apvts.getRawParameterValue (paramInputType);
    keyParam             = apvts.getRawParameterValue (paramKey);
    scaleParam           = apvts.getRawParameterValue (paramScale);
    retuneSpeedParam     = apvts.getRawParameterValue (paramRetuneSpeed);
    humanizeParam        = apvts.getRawParameterValue (paramHumanize);
    vibratoParam         = apvts.getRawParameterValue (paramVibrato);
    formantPreserveParam = apvts.getRawParameterValue (paramFormantPreserve);
    formantShiftParam    = apvts.getRawParameterValue (paramFormantShift);
    refPitchParam        = apvts.getRawParameterValue (paramRefPitch);
    transposeParam       = apvts.getRawParameterValue (paramTranspose);
    lowLatencyParam      = apvts.getRawParameterValue (paramLowLatency);

    for (int pc = 0; pc < numNotes; ++pc)
        noteParams[pc] = apvts.getRawParameterValue (juce::String (paramNotePrefix) + juce::String (pc));
}

JasonParkPitchAudioProcessor::~JasonParkPitchAudioProcessor() = default;

//==============================================================================
const juce::String JasonParkPitchAudioProcessor::getName() const
{
    return "JasonPark Pitch-01";
}

bool JasonParkPitchAudioProcessor::acceptsMidi() const        { return false; }
bool JasonParkPitchAudioProcessor::producesMidi() const       { return false; }
bool JasonParkPitchAudioProcessor::isMidiEffect() const       { return false; }
double JasonParkPitchAudioProcessor::getTailLengthSeconds() const { return 0.0; }

int JasonParkPitchAudioProcessor::getNumPrograms()
{
    return 1;   // no factory presets: the DAW handles presets through the state
}

int JasonParkPitchAudioProcessor::getCurrentProgram() { return 0; }
void JasonParkPitchAudioProcessor::setCurrentProgram (int) {}
const juce::String JasonParkPitchAudioProcessor::getProgramName (int) { return {}; }
void JasonParkPitchAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void JasonParkPitchAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = (sampleRate > 1000.0) ? sampleRate : 48000.0;
    maxBlockSize      = juce::jmax (1, samplesPerBlock);

    dsp.prepare (currentSampleRate);

    const int inputType = juce::jlimit (0, 3, (int) inputTypeParam->load (std::memory_order_relaxed));
    const bool lowLat   = lowLatencyParam->load (std::memory_order_relaxed) > 0.5f;
    dsp.configure (inputType, lowLat);

    lastReportedLatency = dsp.getLatencySamples();
    setLatencySamples (lastReportedLatency);
    latencySamplesAtomic.store (lastReportedLatency, std::memory_order_relaxed);

    voicedAtomic      .store (false, std::memory_order_relaxed);
    detectedHzAtomic  .store (0.0,   std::memory_order_relaxed);
    detectedMidiAtomic.store (0.0,   std::memory_order_relaxed);
    targetMidiAtomic  .store (0,     std::memory_order_relaxed);
    hasTargetAtomic   .store (false, std::memory_order_relaxed);
    centsAtomic       .store (0.0,   std::memory_order_relaxed);
    outputCentsAtomic .store (0.0,   std::memory_order_relaxed);
    confidenceAtomic  .store (0.0,   std::memory_order_relaxed);
    shiftAtomic       .store (0.0,   std::memory_order_relaxed);

    prepared = true;
}

void JasonParkPitchAudioProcessor::releaseResources()
{
    prepared = false;
}

bool JasonParkPitchAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainInput  = layouts.getMainInputChannelSet();
    const auto& mainOutput = layouts.getMainOutputChannelSet();

    if (mainInput != mainOutput)
        return false;

    return mainOutput == juce::AudioChannelSet::mono()
        || mainOutput == juce::AudioChannelSet::stereo();
}

//==============================================================================
void JasonParkPitchAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const int numSamples  = buffer.getNumSamples();
    const int numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    if (numSamples <= 0 || numChannels <= 0 || ! prepared)
        return;

    jpitch::Parameters p;
    p.bypass          = bypassParam     ->load (std::memory_order_relaxed) > 0.5f;
    p.inputType       = juce::jlimit (0, 3, (int) inputTypeParam->load (std::memory_order_relaxed));
    p.key             = juce::jlimit (0, 11, (int) keyParam->load (std::memory_order_relaxed));
    p.scale           = juce::jlimit (0, 3, (int) scaleParam->load (std::memory_order_relaxed));
    uint32_t mask = 0;
    for (int pc = 0; pc < numNotes; ++pc)
        if (noteParams[pc] != nullptr && noteParams[pc]->load (std::memory_order_relaxed) > 0.5f)
            mask |= 1u << pc;
    p.noteMask        = mask;
    p.retuneMs        = retuneSpeedParam->load (std::memory_order_relaxed);
    p.humanize        = humanizeParam    ->load (std::memory_order_relaxed);
    p.vibratoDb       = vibratoParam     ->load (std::memory_order_relaxed);
    p.formantPreserve = formantPreserveParam->load (std::memory_order_relaxed) > 0.5f;
    p.formantShiftSt  = formantShiftParam->load (std::memory_order_relaxed);
    p.refPitchHz      = refPitchParam    ->load (std::memory_order_relaxed);
    p.transposeSt     = (int) std::lround (transposeParam->load (std::memory_order_relaxed));
    // (no dry/wet mix: the engine is always 100 % wet; the legacy "mix" parameter is ignored)
    p.lowLatency      = lowLatencyParam  ->load (std::memory_order_relaxed) > 0.5f;

    float* channelData[maxChannels] { nullptr, nullptr };
    for (int ch = 0; ch < numChannels; ++ch)
        channelData[ch] = buffer.getWritePointer (ch);

    dsp.processBlock (channelData, numChannels, numSamples, p);

    // Report the exact latency of the active band / Low-Latency mode to the DAW.
    const int lat = dsp.getLatencySamples();
    if (lat != lastReportedLatency)
    {
        lastReportedLatency = lat;
        setLatencySamples (lat);
        latencySamplesAtomic.store (lat, std::memory_order_relaxed);
    }

    // publish lock-free readings for the OLED editor
    voicedAtomic      .store (dsp.isVoiced(),           std::memory_order_relaxed);
    detectedHzAtomic  .store (dsp.getDetectedHz(),      std::memory_order_relaxed);
    detectedMidiAtomic.store (dsp.getDetectedMidi(),    std::memory_order_relaxed);
    targetMidiAtomic  .store (dsp.getTargetMidi(),      std::memory_order_relaxed);
    hasTargetAtomic   .store (dsp.hasTarget(),          std::memory_order_relaxed);
    centsAtomic       .store (dsp.getCents(),           std::memory_order_relaxed);
    outputCentsAtomic .store (dsp.getOutputCents(),     std::memory_order_relaxed);
    confidenceAtomic  .store (dsp.getConfidence(),      std::memory_order_relaxed);
    shiftAtomic       .store (dsp.getAppliedShiftSemis(), std::memory_order_relaxed);
    scaleMaskAtomic   .store ((int) jpitch::scaleMask (p.key, p.scale), std::memory_order_relaxed);

    // pitch trace snapshot (copied in chronological order; 1000 = no target / unvoiced)
    histInSnapshot  = dsp.getHistoryIn();
    histOutSnapshot = dsp.getHistoryOut();
    histSnapshotCount.store (dsp.getHistoryHead() | (dsp.getHistoryCount() << 16), std::memory_order_release);
}

//==============================================================================
bool   JasonParkPitchAudioProcessor::isVoiced()          const noexcept { return voicedAtomic.load (std::memory_order_relaxed); }
double JasonParkPitchAudioProcessor::getDetectedHz()     const noexcept { return detectedHzAtomic.load (std::memory_order_relaxed); }
double JasonParkPitchAudioProcessor::getDetectedMidi()   const noexcept { return detectedMidiAtomic.load (std::memory_order_relaxed); }
int    JasonParkPitchAudioProcessor::getTargetMidi()     const noexcept { return targetMidiAtomic.load (std::memory_order_relaxed); }
bool   JasonParkPitchAudioProcessor::hasTarget()         const noexcept { return hasTargetAtomic.load (std::memory_order_relaxed); }
double JasonParkPitchAudioProcessor::getCents()          const noexcept { return centsAtomic.load (std::memory_order_relaxed); }
double JasonParkPitchAudioProcessor::getOutputCents()    const noexcept { return outputCentsAtomic.load (std::memory_order_relaxed); }
double JasonParkPitchAudioProcessor::getConfidence()     const noexcept { return confidenceAtomic.load (std::memory_order_relaxed); }
double JasonParkPitchAudioProcessor::getAppliedShiftSemis() const noexcept { return shiftAtomic.load (std::memory_order_relaxed); }
int    JasonParkPitchAudioProcessor::getReportedLatencySamples() const noexcept { return latencySamplesAtomic.load (std::memory_order_relaxed); }

double JasonParkPitchAudioProcessor::getLatencyMs() const noexcept
{
    const double sr = (currentSampleRate > 1000.0) ? currentSampleRate : 48000.0;
    return 1000.0 * (double) latencySamplesAtomic.load (std::memory_order_relaxed) / sr;
}

double JasonParkPitchAudioProcessor::getSampleRateHz() const noexcept { return currentSampleRate; }

int JasonParkPitchAudioProcessor::getScaleMask() const noexcept
{
    return scaleMaskAtomic.load (std::memory_order_relaxed);
}

void JasonParkPitchAudioProcessor::copyPitchHistory (float* destIn, float* destOut, int& count) const noexcept
{
    const int packed = histSnapshotCount.load (std::memory_order_acquire);
    const int head   = packed & 0xFFFF;
    const int filled = (packed >> 16) & 0xFFFF;
    if (destIn == nullptr || destOut == nullptr)
        return;

    // chronological order: oldest .. newest
    for (int i = 0; i < kHistLen; ++i)
    {
        const int idx = (head - kHistLen + i + 2 * kHistLen) % kHistLen;
        const bool valid = (i >= kHistLen - filled);
        destIn[i]  = valid ? histInSnapshot[(size_t) idx]  : 1000.0f;
        destOut[i] = valid ? histOutSnapshot[(size_t) idx] : 1000.0f;
    }
    count = filled;
}

//==============================================================================
juce::AudioProcessorEditor* JasonParkPitchAudioProcessor::createEditor()
{
    return new JasonParkPitchAudioProcessorEditor (*this);
}

bool JasonParkPitchAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
void JasonParkPitchAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void JasonParkPitchAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);

    if (tree.isValid())
        apvts.replaceState (tree);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new JasonParkPitchAudioProcessor();
}
