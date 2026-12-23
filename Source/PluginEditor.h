#pragma once

#include <array>
#include <functional>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

//==============================================================================
/**
    The editor: "JasonPark Pitch-01 — Feelghood Edition" v1.1 (antique brushed gold).

    The faceplate is a brushed antique-gold panel (Resources/panel_bg.png,
    2048 x 960 source pixels = 1280 x 600 design grid). All gold-panel text is
    dark-engraved bold sans (#16120c with a pale lower highlight).

    Live layers drawn by this editor on top of the plate:

      * the 4 selector plates (INPUT TYPE / KEY / SCALE / A4): amber LCD text,
        click = next value, right-click / wheel = previous value.
        Changing KEY or SCALE immediately rewrites the 12 note switches
        (note0..note11) to that key+scale; clicking a key then toggles it alone.
      * the big recessed OLED pitch display (detected note, cents, needle bar,
        target, IN TUNE pill, pitch trace, SHIFT / LATENCY / DETECT, CONF, VOICED)
      * the real 1-octave PIANO keyboard: 7 white keys (C D E F G A B) with the
        5 black keys (C# D# F# G# A#) overlapping on top (black keys hit-test
        first). Lit white = ivory/gold glow, lit black = amber/gold indicator;
        unlit = dark slate / matte black. Click toggles note0..note11.
      * the four WA-2A style knobs (black bakelite pointer skirt + white line +
        brushed silver centre cap + fine black tick ring printed on the plate):
        RETUNE SPEED, HUMANIZE, FLEX / VIBRATO, FORMANT, evenly spaced and
        symmetric around the panel centre (there is NO mix knob: the engine is
        always 100 % wet).
        Ctrl/Cmd + left click snaps the knob to 0 (formal parameter gesture),
        double click resets to the printed default (50 / 0 / 0 / 0).
      * the two black bakelite rotary OFF/ON switches (BYPASS, LOW-LATENCY)
        with a rotating ridge bar + white indicator line, OFF and ON engraved
        on the plate; the red jewel pilot lamp and the green LOW-LATENCY LED.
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
    /** WA-2A style knob: black bakelite pointer knob with a brushed silver centre
        cap and a white indicator line, rotated to the exact dial angle.
        Ctrl/Cmd + left click -> value 0 (with a formal parameter gesture).
        Double click -> the knob's default value. */
    class KnobSlider final : public juce::Slider
    {
    public:
        KnobSlider (float angleAtMinDeg, float angleAtMaxDeg);
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent& e) override;
        std::function<void()> onCtrlZero;

    private:
        float angMin, angMax;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KnobSlider)
    };

    /** Black bakelite rotary OFF/ON switch: a round knob with a raised ridge bar
        and white indicator line that rotates between OFF (up-left, 225 deg) and
        ON (up-right, 315 deg) — exactly the rays of the engraved OFF / ON labels
        on the plate (which sit at radius 52 on those same 225 / 315 deg rays).
        Click toggles; the rotation is animated by the editor timer.
          BYPASS      : OFF (225 deg, red jewel lit = corrector active) / ON (315 deg, dry)
          LOW-LATENCY : ON  (315 deg, green LED lit)                   / OFF (225 deg) */
    class ToggleSwitch final : public juce::Button
    {
    public:
        explicit ToggleSwitch (bool activeWhenToggleTrue);
        void paintButton (juce::Graphics&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
        void mouseEnter (const juce::MouseEvent&) override {}
        void mouseExit  (const juce::MouseEvent&) override {}
        void mouseMove  (const juce::MouseEvent&) override {}
        /** Advances the rotation animation; returns true when the image changed. */
        bool tickAnimation (float dtSeconds);

    private:
        bool onWhenToggleTrue;
        bool angleInit = false;
        float angleDeg = 225.0f;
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

    /** One key of the piano keyboard (drives note0..note11).
        White keys: C D E F G A B; black keys: C# D# F# G# A# (overlap on top). */
    class KeyToggle final : public juce::Button
    {
    public:
        KeyToggle (int pitchClassIndex, bool isBlackKey);
        void paintButton (juce::Graphics&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
        int pitchClass = 0;
        bool black = false;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyToggle)
    };

    //==============================================================================
    void timerCallback() override;
    void paintDisplay (juce::Graphics&) const;
    void paintLamp (juce::Graphics&, juce::Point<float> centre, float radius, bool lit) const;
    void paintLed (juce::Graphics&, juce::Point<float> centre, float radius, juce::Colour glow, bool lit) const;
    void repaintDesign (float x, float y, float w, float h);
    void applyScaleToNotes();
    void syncKeyScaleNotes();

    float designScale() const noexcept { return (float) getWidth() / (float) kDesignWidth; }

    static juce::Font monoBold (float height) { return juce::Font (juce::FontOptions ("Courier New", height, juce::Font::bold)); }
    static juce::Font sansBold (float height) { return juce::Font (juce::FontOptions ("Arial", height, juce::Font::bold)); }
    static juce::Font sansPlain (float height) { return juce::Font (juce::FontOptions ("Arial", height, juce::Font::plain)); }

    //==============================================================================
    static constexpr int   kDesignWidth  = 1280;
    static constexpr int   kDesignHeight = 600;
    static constexpr float kSrcScale     = (float) kDesignWidth / 2048.0f;   // 0.625 design px per source px

    // Knobs — design-grid pixels (identical to tools/build_faceplate.py + tools/make_preview.py)
    static constexpr float kKnobBox          = 104.0f;
    static constexpr float kKnobBodyR        = 34.0f;      // black bakelite skirt radius
    static constexpr float kKnobNoseTipR     = 43.5f;      // pointer nose tip radius
    static constexpr float kKnobNoseBaseR    = 22.0f;
    static constexpr float kKnobNoseHalfDeg  = 10.5f;      // nose half angle (deg)
    static constexpr float kKnobCapR         = 12.0f;      // brushed silver centre cap radius
    static constexpr float kKnobLineR0       = 13.5f;      // white indicator line start radius
    static constexpr float kKnobLineR1       = 41.0f;      // white indicator line end radius
    static constexpr float kKnobLineHalfW    = 1.25f;      // white indicator line half width
    static constexpr float kKnobTickR0       = 36.5f;      // fine tick ring inner radius (printed on plate)
    static constexpr float kKnobTickR1       = 42.0f;      // fine tick ring outer radius
    static constexpr float kKnobMajorR0      = 35.5f;      // major tick inner radius
    static constexpr float kKnobMajorR1      = 45.0f;      // major tick outer radius
    static constexpr float kKnobNumR         = 60.0f;      // tick numeral centre radius
    static constexpr float kDialMinDeg       = 135.0f;
    static constexpr float kDialMaxDeg       = 405.0f;
    static constexpr float kKnobY            = 480.0f;
    // four knobs evenly spaced (220 px) and symmetric about the panel centre x = 640
    static constexpr float kRetuneX          = 310.0f;
    static constexpr float kHumanizeX        = 530.0f;
    static constexpr float kVibratoX         = 750.0f;
    static constexpr float kFormantX         = 970.0f;

    // Rotary switches / lamps (black bakelite OFF/ON)
    static constexpr float kToggleBox        = 96.0f;
    static constexpr float kSwitchBodyR      = 28.0f;
    static constexpr float kSwitchBarHalfLen = 23.0f;
    static constexpr float kSwitchBarHalfTh  = 6.0f;
    static constexpr float kSwitchLineHalfW  = 1.15f;
    static constexpr float kSwitchOffDeg     = 225.0f;     // up-left  = OFF
    static constexpr float kSwitchOnDeg      = 315.0f;     // up-right = ON
    static constexpr float kBypassToggleX    = 104.0f;
    static constexpr float kBypassToggleY    = 512.0f;
    static constexpr float kLowLatToggleX    = 1172.0f;
    static constexpr float kLowLatToggleY    = 512.0f;
    static constexpr float kBypassLampX      = 148.0f;
    static constexpr float kBypassLampY      = 534.0f;
    static constexpr float kBypassLampR      = 8.6f;                 // jewel radius
    static constexpr float kLowLatLedX       = 1124.0f;
    static constexpr float kLowLatLedY       = 534.0f;
    static constexpr float kLowLatLedR       = 6.4f;

    // Autograph
    static constexpr float kSigX = 428.0f;
    static constexpr float kSigY = 10.0f;
    static constexpr float kSigW = 118.0f;
    static constexpr float kSigH = 118.0f * 301.0f / 512.0f;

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

    // Piano keyboard (design px) — 1 octave: 7 white keys + 5 black keys on top
    static constexpr float kKeyX0 = 104.0f, kKeyX1 = 1176.0f, kKeyY0 = 283.0f, kKeyY1 = 339.0f;
    static constexpr float kWhiteGap = 2.5f;
    static constexpr int   kNumKeys = 12;
    static constexpr int   kNumWhite = 7;
    static constexpr int   kNumBlack = 5;
    static constexpr float kWhiteW = (kKeyX1 - kKeyX0 - kWhiteGap * (float) (kNumWhite - 1)) / (float) kNumWhite;
    static constexpr float kBlackW = 0.58f * kWhiteW;
    static constexpr float kBlackH = 0.62f * (kKeyY1 - kKeyY0);

    // Colours
    static const juce::Colour kOledAmber;
    static const juce::Colour kOledGreen;
    static const juce::Colour kOledDim;
    static const juce::Colour kEngraveDark;

    //==============================================================================
    JasonParkPitchAudioProcessor& processorRef;

    juce::Image backgroundImage, signatureImage;

    std::unique_ptr<KnobSlider> retuneKnob, humanizeKnob, vibratoKnob, formantKnob;
    std::unique_ptr<ToggleSwitch> bypassSwitch, lowLatencySwitch;
    std::array<std::unique_ptr<KeyToggle>, kNumKeys> keyToggles;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, kNumKeys> keyAttachments;
    std::unique_ptr<SelectorControl> inputTypeSel, keySel, scaleSel, refPitchSel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> retuneAttachment, humanizeAttachment,
                                                                           vibratoAttachment, formantAttachment;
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
    int    lastKeyIdxCached = -1;
    int    lastScaleIdxCached = -1;
    bool   lastBypassState  = false;
    bool   lastLowLatState  = true;
    std::array<float, JasonParkPitchAudioProcessor::kHistLen> histIn {}, histOut {};
    int    histCount = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JasonParkPitchAudioProcessorEditor)
};
