#pragma once

#include <array>
#include <functional>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

//==============================================================================
/**
    The editor: "JasonPark Pitch-01 — Feelghood Edition" (antique brushed gold).

    The faceplate is a brushed antique-gold panel (Resources/panel_bg.png,
    2048 x 960 source pixels = 1280 x 600 design grid), tone-matched to the
    JasonPark EQ-01 / Peak-01 Gold Edition plates (same gold ramp, median
    RGB (176, 151, 97); black hex-socket screws, dark recessed bezels).

    Live layers drawn by this editor on top of the plate:

      * the 4 selector plates (INPUT TYPE / KEY / SCALE / A4): amber LCD text,
        click = next value, right-click / wheel = previous value
      * the big recessed OLED pitch display:
          - detected note (e.g. A4) + cents read-out + cents needle bar
            (-50 .. +50 cents)
          - TARGET note + IN TUNE pill (green when the corrected pitch is in tune)
          - scrolling pitch trace: amber = detected cents, green = corrected cents
          - SHIFT / LATENCY / DETECT read-outs (reported latency in samples & ms)
          - CONF bar and VOICED lamp
      * the 12-note keyboard toggle (C .. B): active = gold/amber lit, inactive =
        dark. Clicking a key removes / re-enables that pitch class (the
        AudioParameterBool note0..note11 parameters)
      * the five rotary knobs (RETUNE SPEED, HUMANIZE, FLEX / VIBRATO, FORMANT,
        MIX): red pointers at the exact dial angle (135 deg .. 405 deg)
      * the two silver chrome toggle levers (BYPASS, LOW-LATENCY), the red jewel
        pilot lamp and the green LOW-LATENCY LED
      * the Jasonpark script autograph (Resources/signature_dark.png)

    The editor is resizable with a locked aspect ratio (1280 : 600).
*/
class JasonParkPitchAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                 private juce::Timer
{
public:
    explicit JasonParkPitchAudioProcessorEditor (JasonParkPitchAudioProcessor&);
    ~JasonParkPitchAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    //==============================================================================
    /** Rotary knob: the photo knob is in the background image; this component only
        draws the red pointer at the angle that matches the current value. */
    class KnobSlider final : public juce::Slider
    {
    public:
        KnobSlider (float angleAtMinDeg, float angleAtMaxDeg);
        void paint (juce::Graphics&) override;

    private:
        float angMin, angMax;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KnobSlider)
    };

    /** Silver chrome photo toggle lever: flips up (active) / down (off) on click only. */
    class ToggleSwitch final : public juce::Button
    {
    public:
        ToggleSwitch (juce::Image leverSprite, float restAngleDeg, bool activeWhenToggleTrue);
        void paintButton (juce::Graphics&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
        void mouseEnter (const juce::MouseEvent&) override {}
        void mouseExit  (const juce::MouseEvent&) override {}
        void mouseMove  (const juce::MouseEvent&) override {}

    private:
        juce::Image lever;
        float restAngle;
        bool onWhenToggleTrue;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ToggleSwitch)
    };

    /** Amber LCD value plate: click cycles to the next value, right-click / wheel back. */
    class SelectorControl final : public juce::Component
    {
    public:
        SelectorControl() = default;
        std::function<juce::String()> getText;
        std::function<void (int direction)> cycle;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent& e) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;
        void mouseEnter (const juce::MouseEvent&) override { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SelectorControl)
    };

    /** One key of the 12-note keyboard toggle (drives note0..note11). */
    class KeyToggle final : public juce::Button
    {
    public:
        explicit KeyToggle (int pitchClassIndex);
        void paintButton (juce::Graphics&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
        int pitchClass = 0;
        bool inScale = true;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyToggle)
    };

    //==============================================================================
    void timerCallback() override;
    void paintDisplay (juce::Graphics&) const;
    void paintLamp (juce::Graphics&, juce::Point<float> centre, float radius, bool lit) const;
    void paintLed (juce::Graphics&, juce::Point<float> centre, float radius, juce::Colour glow, bool lit) const;
    void repaintDesign (float x, float y, float w, float h);

    float designScale() const noexcept { return (float) getWidth() / (float) kDesignWidth; }

    static juce::Font monoBold (float height) { return juce::Font (juce::FontOptions ("Courier New", height, juce::Font::bold)); }
    static juce::Font sansSemi (float height) { return juce::Font (juce::FontOptions ("Arial", height, juce::Font::bold)); }
    static juce::Font sansPlain (float height) { return juce::Font (juce::FontOptions ("Arial", height, juce::Font::plain)); }

    //==============================================================================
    static constexpr int   kDesignWidth  = 1280;
    static constexpr int   kDesignHeight = 600;
    static constexpr float kSrcScale     = (float) kDesignWidth / 2048.0f;   // 0.625 design px per source px

    // Knobs — design-grid pixels (identical to tools/make_preview.py)
    static constexpr float kKnobBox          = 104.0f;
    static constexpr float kPointerR1        = 15.8f;
    static constexpr float kPointerR2        = 41.0f;
    static constexpr float kPointerHalfBase  = 1.75f;
    static constexpr float kPointerHalfTip   = 1.0f;
    static constexpr float kDialMinDeg       = 135.0f;
    static constexpr float kDialMaxDeg       = 405.0f;
    static constexpr float kKnobY            = 480.0f;
    static constexpr float kRetuneX          = 236.0f;
    static constexpr float kHumanizeX        = 436.0f;
    static constexpr float kVibratoX         = 636.0f;
    static constexpr float kFormantX         = 836.0f;
    static constexpr float kMixX             = 1036.0f;

    // Toggles / lamps
    static constexpr float kToggleBox        = 100.0f;
    static constexpr float kToggleSide       = 152.0f * kSrcScale;   // 95.0 design px sprite
    static constexpr float kToggleRestDeg    = -18.0f;
    static constexpr float kBypassToggleX    = 96.0f;
    static constexpr float kBypassToggleY    = 512.0f;
    static constexpr float kLowLatToggleX    = 1184.0f;
    static constexpr float kLowLatToggleY    = 512.0f;
    static constexpr float kBypassLampX      = 141.0f;
    static constexpr float kBypassLampY      = 530.0f;
    static constexpr float kBypassLampR      = 8.6f;                 // jewel radius
    static constexpr float kLowLatLedX       = 1139.0f;
    static constexpr float kLowLatLedY       = 530.0f;
    static constexpr float kLowLatLedR       = 6.4f;

    // Autograph
    static constexpr float kSigX = 300.0f;
    static constexpr float kSigY = 14.0f;
    static constexpr float kSigW = 112.0f;
    static constexpr float kSigH = 112.0f * 301.0f / 512.0f;

    // Selector plates (design px)
    static constexpr float kSelY0 = 34.0f, kSelY1 = 82.0f;
    static constexpr float kSelInputX0 = 610.0f, kSelInputX1 = 742.0f;
    static constexpr float kSelKeyX0   = 752.0f, kSelKeyX1   = 826.0f;
    static constexpr float kSelScaleX0 = 836.0f, kSelScaleX1 = 980.0f;
    static constexpr float kSelRefX0   = 990.0f, kSelRefX1   = 1106.0f;

    // OLED display (design px)
    static constexpr float kGlassX0 = 91.5f,  kGlassY0 = 101.5f;
    static constexpr float kGlassX1 = 1188.5f, kGlassY1 = 344.5f;
    static constexpr float kTraceX0 = 352.0f, kTraceY0 = 118.0f, kTraceX1 = 886.0f, kTraceY1 = 274.0f;
    static constexpr float kTraceMidY = 200.0f, kTraceHalf = 52.0f;
    static constexpr float kTracePlotX0 = 378.0f, kTracePlotX1 = 878.0f;
    static constexpr float kCentsBarX0 = 110.0f, kCentsBarX1 = 336.0f, kCentsBarY = 214.0f, kCentsBarH = 9.0f;

    // 12-note keyboard
    static constexpr float kKeyX0 = 104.0f, kKeyX1 = 1176.0f, kKeyY0 = 282.0f, kKeyY1 = 332.0f;
    static constexpr float kKeyGap = 6.0f;
    static constexpr int   kNumKeys = 12;

    // Colours
    static const juce::Colour kOledAmber;
    static const juce::Colour kOledGreen;
    static const juce::Colour kOledDim;
    static const juce::Colour kKeyLitText;
    static const juce::Colour kKeyDimText;

    //==============================================================================
    JasonParkPitchAudioProcessor& processorRef;

    juce::Image backgroundImage, toggleLeverImage, signatureImage;

    std::unique_ptr<KnobSlider> retuneKnob, humanizeKnob, vibratoKnob, formantKnob, mixKnob;
    std::unique_ptr<ToggleSwitch> bypassSwitch, lowLatencySwitch;
    std::array<std::unique_ptr<KeyToggle>, kNumKeys> keyToggles;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, kNumKeys> keyAttachments;
    std::array<std::unique_ptr<SelectorControl>, 4> selectors;
    std::unique_ptr<SelectorControl> inputTypeSel, keySel, scaleSel, refPitchSel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> retuneAttachment, humanizeAttachment,
                                                                           vibratoAttachment, formantAttachment, mixAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment, lowLatencyAttachment;
    std::unique_ptr<juce::ComponentBoundsConstrainer> aspectConstrainer;

    // Cached live state (30 Hz)
    bool   voicedCached     = false;
    double detectedMidiCached = 0.0;
    double detectedHzCached = 0.0;
    int    targetMidiCached = 0;
    bool   hasTargetCached  = false;
    double centsCached      = 0.0;
    double outputCentsCached = 0.0;
    double confidenceCached = 0.0;
    double shiftCached      = 0.0;
    int    latencySamplesCached = 0;
    double latencyMsCached  = 0.0;
    int    scaleMaskCached  = -1;
    bool   lastBypassState  = false;
    bool   lastLowLatState  = true;
    std::array<float, JasonParkPitchAudioProcessor::kHistLen> histIn {}, histOut {};
    int    histCount = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JasonParkPitchAudioProcessorEditor)
};
