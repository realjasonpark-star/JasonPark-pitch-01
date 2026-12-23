#include "PluginEditor.h"
#include "BinaryData.h"

#include <cmath>
#include <utility>

//==============================================================================
namespace
{
    inline float degToRad (float degrees) { return degrees * juce::MathConstants<float>::pi / 180.0f; }

    const juce::Colour kPointerBright  (0xffe8483a);
    const juce::Colour kPointerMain    (0xffc2201c);
    const juce::Colour kPointerDark    (0xff7c100e);
    const juce::Colour kLedGreen       (0xff5cf04e);

    const char* const kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    juce::String noteNameFromMidi (int midi)
    {
        const int pc = ((midi % 12) + 12) % 12;
        const int octave = (int) std::floor ((double) midi / 12.0) - 1;
        return juce::String (kNoteNames[pc]) + juce::String (octave);
    }

    void drawLeftText (juce::Graphics& g, float x, float y, const juce::String& s, const juce::Font& f,
                       juce::Colour c, float boxW = 400.0f)
    {
        g.setFont (f);
        g.setColour (c);
        const float h = f.getHeight();
        g.drawText (s, juce::Rectangle<float> (x - 2.0f, y - h * 0.62f, boxW, h * 1.24f), juce::Justification::centredLeft, false);
    }

    void drawCentredText (juce::Graphics& g, float cx, float y, const juce::String& s, const juce::Font& f,
                          juce::Colour c, float boxW = 300.0f)
    {
        g.setFont (f);
        g.setColour (c);
        const float h = f.getHeight();
        g.drawText (s, juce::Rectangle<float> (cx - boxW * 0.5f, y - h * 0.62f, boxW, h * 1.24f), juce::Justification::centred, false);
    }

    void drawRightText (juce::Graphics& g, float rx, float y, const juce::String& s, const juce::Font& f,
                        juce::Colour c, float boxW = 300.0f)
    {
        g.setFont (f);
        g.setColour (c);
        const float h = f.getHeight();
        g.drawText (s, juce::Rectangle<float> (rx - boxW, y - h * 0.62f, boxW, h * 1.24f), juce::Justification::centredRight, false);
    }
}

//==============================================================================
const juce::Colour JasonParkPitchAudioProcessorEditor::kOledAmber (0xffffbe5c);
const juce::Colour JasonParkPitchAudioProcessorEditor::kOledGreen (0xff96f078);
const juce::Colour JasonParkPitchAudioProcessorEditor::kOledDim   (0xff967642);
const juce::Colour JasonParkPitchAudioProcessorEditor::kKeyLitText (0xff261606);
const juce::Colour JasonParkPitchAudioProcessorEditor::kKeyDimText (0xff806a44);

//==============================================================================
// KnobSlider: red pointer on the photo knob at the value's exact dial angle
//==============================================================================
JasonParkPitchAudioProcessorEditor::KnobSlider::KnobSlider (float angleAtMinDeg, float angleAtMaxDeg)
    : juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox),
      angMin (angleAtMinDeg), angMax (angleAtMaxDeg)
{
    setRotaryParameters (degToRad (angMin + 90.0f), degToRad (angMax + 90.0f), true);
    setMouseDragSensitivity (220);
    setWantsKeyboardFocus (false);
}

void JasonParkPitchAudioProcessorEditor::KnobSlider::paint (juce::Graphics& g)
{
    const float k = (float) getWidth() / kKnobBox;
    const auto centre = getLocalBounds().toFloat().getCentre();

    const float t = juce::jlimit (0.0f, 1.0f, (float) valueToProportionOfLength (getValue()));
    const float ang = degToRad (angMin + (angMax - angMin) * t);
    const float dx = std::cos (ang), dy = std::sin (ang);
    const float nx = -dy, ny = dx;

    const auto pt = [&] (float radius, float side)
    {
        return juce::Point<float> (centre.x + (dx * radius + nx * side) * k,
                                   centre.y + (dy * radius + ny * side) * k);
    };

    const auto a = pt (kPointerR1,  kPointerHalfBase);
    const auto b = pt (kPointerR2,  kPointerHalfTip);
    const auto c = pt (kPointerR2, -kPointerHalfTip);
    const auto d = pt (kPointerR1, -kPointerHalfBase);

    const auto makePath = [&] (juce::Point<float> offset)
    {
        juce::Path p;
        p.startNewSubPath (a + offset);
        p.lineTo (b + offset);
        p.lineTo (c + offset);
        p.lineTo (d + offset);
        p.closeSubPath();
        p.addEllipse (juce::Rectangle<float> (2.0f * kPointerHalfTip * k, 2.0f * kPointerHalfTip * k).withCentre (b + offset));
        p.addEllipse (juce::Rectangle<float> (2.0f * kPointerHalfBase * k, 2.0f * kPointerHalfBase * k).withCentre (a + offset));
        return p;
    };

    g.setColour (juce::Colours::black.withAlpha (0.28f));
    g.fillPath (makePath ({ 1.1f * k, 1.3f * k }));

    {
        juce::ColourGradient grad (kPointerBright, a.x, a.y, kPointerDark, b.x, b.y, false);
        grad.addColour (0.30, kPointerMain);
        g.setGradientFill (grad);
        g.fillPath (makePath ({ 0.0f, 0.0f }));
    }

    g.setColour (juce::Colours::white.withAlpha (0.32f));
    g.drawLine ({ pt (kPointerR1 + 1.4f, kPointerHalfBase * 0.35f), pt (kPointerR2 - 1.4f, kPointerHalfTip * 0.30f) }, 0.5f * k);
}

//==============================================================================
// ToggleSwitch: photo lever up = active, down = off (click only)
//==============================================================================
JasonParkPitchAudioProcessorEditor::ToggleSwitch::ToggleSwitch (juce::Image leverSprite, float restAngleDeg,
                                                                 bool activeWhenToggleTrue)
    : juce::Button ("toggle"),
      lever (std::move (leverSprite)),
      restAngle (restAngleDeg),
      onWhenToggleTrue (activeWhenToggleTrue)
{
    setClickingTogglesState (true);
    setWantsKeyboardFocus (false);
}

void JasonParkPitchAudioProcessorEditor::ToggleSwitch::paintButton (juce::Graphics& g, bool, bool)
{
    if (lever.isNull())
        return;

    const float k = (float) getWidth() / kToggleBox;
    const auto centre = getLocalBounds().toFloat().getCentre();
    const bool active = onWhenToggleTrue ? getToggleState() : ! getToggleState();
    const float rot = degToRad (restAngle + (active ? 0.0f : 180.0f));

    const float side = kToggleSide * k;
    const auto transform = juce::AffineTransform::translation (-lever.getWidth() * 0.5f, -lever.getHeight() * 0.5f)
                               .scaled (side / (float) lever.getWidth())
                               .rotated (rot)
                               .translated (centre.x, centre.y);

    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImageTransformed (lever, transform, false);
}

//==============================================================================
// SelectorControl: amber LCD value inside a recessed selector plate
//==============================================================================
void JasonParkPitchAudioProcessorEditor::SelectorControl::paint (juce::Graphics& g)
{
    if (! getText)
        return;
    const float sc = (float) getHeight() / 48.0f;        // component = the 48-design-px plate
    const auto r = getLocalBounds().toFloat();
    g.setFont (monoBold (13.5f * sc));
    g.setColour (kOledAmber);
    g.drawText (getText(), r.translated (0.0f, 0.5f * sc), juce::Justification::centred, false);
}

void JasonParkPitchAudioProcessorEditor::SelectorControl::mouseDown (const juce::MouseEvent& e)
{
    if (cycle)
        cycle (e.mods.isRightButtonDown() || e.mods.isPopupMenu() ? -1 : 1);
}

void JasonParkPitchAudioProcessorEditor::SelectorControl::mouseWheelMove (const juce::MouseEvent&,
                                                                           const juce::MouseWheelDetails& wheel)
{
    if (cycle && std::abs (wheel.deltaY) > 1e-4f)
        cycle (wheel.deltaY > 0.0f ? 1 : -1);
}

//==============================================================================
// KeyToggle: one key of the 12-note keyboard (gold/amber lit = active target)
//==============================================================================
JasonParkPitchAudioProcessorEditor::KeyToggle::KeyToggle (int pitchClassIndex)
    : juce::Button ("noteKey"), pitchClass (pitchClassIndex)
{
    setClickingTogglesState (true);
    setWantsKeyboardFocus (false);
}

void JasonParkPitchAudioProcessorEditor::KeyToggle::paintButton (juce::Graphics& g, bool, bool)
{
    const float k = (float) getHeight() / 50.0f;        // 50 design px tall
    auto r = getLocalBounds().toFloat().reduced (0.5f * k);
    const bool active = getToggleState() && inScale;

    if (active)
    {
        juce::ColourGradient grad (juce::Colour (0xffffc868), 0.0f, r.getY(), juce::Colour (0xffbc7022), 0.0f, r.getBottom(), false);
        grad.addColour (0.45, juce::Colour (0xfff2a83e));
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 4.5f * k);
        g.setColour (juce::Colours::white.withAlpha (0.36f));
        g.fillRoundedRectangle (r.reduced (2.0f * k, 1.5f * k).withHeight (7.0f * k), 3.0f * k);
        g.setColour (juce::Colour (0xff5a360e));
        g.drawRoundedRectangle (r, 4.5f * k, 0.8f * k);
    }
    else
    {
        juce::ColourGradient grad (juce::Colour (0xff2e281a), 0.0f, r.getY(), juce::Colour (0xff1a160e), 0.0f, r.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 4.5f * k);
        g.setColour (juce::Colour (0xff786034).withAlpha (0.5f));
        g.drawRoundedRectangle (r, 4.5f * k, 0.7f * k);
    }

    const juce::String name (kNoteNames[pitchClass]);
    const float size = (name.length() == 1) ? 15.0f : 11.5f;
    g.setFont (monoBold (size * k));
    g.setColour (active ? kKeyLitText : kKeyDimText);
    g.drawText (name, r.translated (0.0f, 0.5f * k), juce::Justification::centred, false);
}

//==============================================================================
// Editor
//==============================================================================
JasonParkPitchAudioProcessorEditor::JasonParkPitchAudioProcessorEditor (JasonParkPitchAudioProcessor& p)
    : juce::AudioProcessorEditor (&p),
      processorRef (p)
{
    backgroundImage  = juce::ImageCache::getFromMemory (BinaryData::panel_bg_png,       BinaryData::panel_bg_pngSize);
    toggleLeverImage = juce::ImageCache::getFromMemory (BinaryData::toggle_lever_png,   BinaryData::toggle_lever_pngSize);
    signatureImage   = juce::ImageCache::getFromMemory (BinaryData::signature_dark_png, BinaryData::signature_dark_pngSize);

    // ---- five rotary knobs ---------------------------------------------------------------
    retuneKnob  = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    humanizeKnob= std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    vibratoKnob = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    formantKnob = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    mixKnob     = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    retuneKnob  ->setDoubleClickReturnValue (true,  20.0);
    humanizeKnob->setDoubleClickReturnValue (true,  35.0);
    vibratoKnob ->setDoubleClickReturnValue (true,   0.0);
    formantKnob ->setDoubleClickReturnValue (true,   0.0);
    mixKnob     ->setDoubleClickReturnValue (true, 100.0);
    for (auto* knob : { retuneKnob.get(), humanizeKnob.get(), vibratoKnob.get(), formantKnob.get(), mixKnob.get() })
        addAndMakeVisible (*knob);

    // ---- toggles --------------------------------------------------------------------------
    bypassSwitch     = std::make_unique<ToggleSwitch> (toggleLeverImage, kToggleRestDeg, false);   // up while bypass == false
    lowLatencySwitch = std::make_unique<ToggleSwitch> (toggleLeverImage, kToggleRestDeg, true);    // up while lowLatency == true
    addAndMakeVisible (*bypassSwitch);
    addAndMakeVisible (*lowLatencySwitch);

    // ---- parameter attachments ------------------------------------------------------------
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    retuneAttachment  = std::make_unique<SliderAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramRetuneSpeed, *retuneKnob);
    humanizeAttachment= std::make_unique<SliderAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramHumanize,    *humanizeKnob);
    vibratoAttachment = std::make_unique<SliderAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramVibrato,     *vibratoKnob);
    formantAttachment = std::make_unique<SliderAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramFormantShift,*formantKnob);
    mixAttachment     = std::make_unique<SliderAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramMix,         *mixKnob);
    bypassAttachment  = std::make_unique<ButtonAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramBypass,      *bypassSwitch);
    lowLatencyAttachment = std::make_unique<ButtonAttachment> (processorRef.apvts, JasonParkPitchAudioProcessor::paramLowLatency, *lowLatencySwitch);

    if (auto* v = processorRef.apvts.getRawParameterValue (JasonParkPitchAudioProcessor::paramBypass))
        lastBypassState = v->load() > 0.5f;
    if (auto* v = processorRef.apvts.getRawParameterValue (JasonParkPitchAudioProcessor::paramLowLatency))
        lastLowLatState = v->load() > 0.5f;

    // ---- selector plates ------------------------------------------------------------------
    auto makeChoiceSelector = [this] (const char* paramId, int count)
    {
        auto sel = std::make_unique<SelectorControl>();
        auto* param = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (paramId));
        SelectorControl* raw = sel.get();
        sel->getText = [param]() { return param != nullptr ? param->getCurrentValueAsText() : juce::String ("-"); };
        sel->cycle = [param, count, raw] (int dir)
        {
            if (param == nullptr) return;
            const int cur = param->getIndex();
            const int next = ((cur + dir) % count + count) % count;
            param->setValueNotifyingHost (param->convertTo0to1 ((float) next));
            raw->repaint();
        };
        addAndMakeVisible (*raw);
        return sel;
    };

    inputTypeSel = makeChoiceSelector (JasonParkPitchAudioProcessor::paramInputType, 4);
    keySel       = makeChoiceSelector (JasonParkPitchAudioProcessor::paramKey, 12);
    scaleSel     = makeChoiceSelector (JasonParkPitchAudioProcessor::paramScale, 4);

    refPitchSel = std::make_unique<SelectorControl>();
    if (auto* pRef = processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramRefPitch))
    {
        SelectorControl* raw = refPitchSel.get();
        refPitchSel->getText = [pRef]() { return pRef->getCurrentValueAsText(); };
        refPitchSel->cycle = [pRef, raw] (int dir)
        {
            const float cur = pRef->convertFrom0to1 (pRef->getValue());
            float next = std::round (cur) + (float) dir;               // 1 Hz steps
            if (next < 430.0f) next = 450.0f;
            if (next > 450.0f) next = 430.0f;
            pRef->setValueNotifyingHost (pRef->convertTo0to1 (next));
            raw->repaint();
        };
    }
    addAndMakeVisible (*refPitchSel);

    // ---- 12-note keyboard toggle ----------------------------------------------------------
    for (int pc = 0; pc < kNumKeys; ++pc)
    {
        keyToggles[(size_t) pc] = std::make_unique<KeyToggle> (pc);
        addAndMakeVisible (*keyToggles[(size_t) pc]);
        const juce::String id = juce::String (JasonParkPitchAudioProcessor::paramNotePrefix) + juce::String (pc);
        keyAttachments[(size_t) pc] = std::make_unique<ButtonAttachment> (processorRef.apvts, id, *keyToggles[(size_t) pc]);
    }

    // ---- resizable with locked 1280 : 600 aspect -------------------------------------------
    aspectConstrainer = std::make_unique<juce::ComponentBoundsConstrainer>();
    aspectConstrainer->setFixedAspectRatio ((double) kDesignWidth / (double) kDesignHeight);
    setConstrainer (aspectConstrainer.get());
    setResizable (true, true);
    setResizeLimits (768, 360, 2560, 1200);

    setOpaque (true);
    setSize (kDesignWidth, kDesignHeight);

    startTimerHz (30);
}

JasonParkPitchAudioProcessorEditor::~JasonParkPitchAudioProcessorEditor()
{
    stopTimer();
    setConstrainer (nullptr);
}

//==============================================================================
void JasonParkPitchAudioProcessorEditor::repaintDesign (float x, float y, float w, float h)
{
    const float sc = designScale();
    repaint (juce::Rectangle<int> (juce::roundToInt (x * sc), juce::roundToInt (y * sc),
                                   juce::roundToInt (w * sc), juce::roundToInt (h * sc)).expanded (2));
}

void JasonParkPitchAudioProcessorEditor::timerCallback()
{
    // ---- live OLED readings ----
    voicedCached        = processorRef.isVoiced();
    detectedHzCached    = processorRef.getDetectedHz();
    detectedMidiCached  = processorRef.getDetectedMidi();
    targetMidiCached    = processorRef.getTargetMidi();
    hasTargetCached     = processorRef.hasTarget();
    centsCached         = processorRef.getCents();
    outputCentsCached   = processorRef.getOutputCents();
    confidenceCached    = processorRef.getConfidence();
    shiftCached         = processorRef.getAppliedShiftSemis();
    latencySamplesCached = processorRef.getReportedLatencySamples();
    latencyMsCached     = processorRef.getLatencyMs();
    processorRef.copyPitchHistory (histIn.data(), histOut.data(), histCount);

    repaintDesign (86.0f, 96.0f, 1108.0f, 254.0f);       // OLED bezel + glass

    // ---- keyboard: which pitch classes are in the current scale ----
    const int mask = processorRef.getScaleMask();
    if (mask != 0 && mask != scaleMaskCached)
    {
        scaleMaskCached = mask;
        for (int pc = 0; pc < kNumKeys; ++pc)
        {
            auto& key = *keyToggles[(size_t) pc];
            const bool in = ((mask >> pc) & 1) != 0;
            if (key.inScale != in) { key.inScale = in; key.repaint(); }
        }
    }

    // ---- bypass jewel lamp + lever ----
    bool bypassed = lastBypassState;
    if (auto* v = processorRef.apvts.getRawParameterValue (JasonParkPitchAudioProcessor::paramBypass))
        bypassed = v->load() > 0.5f;
    if (bypassed != lastBypassState)
    {
        lastBypassState = bypassed;
        repaintDesign (kBypassLampX - 40.0f, kBypassLampY - 40.0f, 80.0f, 80.0f);
        if (bypassSwitch != nullptr) bypassSwitch->repaint();
    }

    // ---- LOW-LATENCY LED + lever ----
    bool lowLat = lastLowLatState;
    if (auto* v = processorRef.apvts.getRawParameterValue (JasonParkPitchAudioProcessor::paramLowLatency))
        lowLat = v->load() > 0.5f;
    if (lowLat != lastLowLatState)
    {
        lastLowLatState = lowLat;
        repaintDesign (kLowLatLedX - 28.0f, kLowLatLedY - 28.0f, 56.0f, 56.0f);
        if (lowLatencySwitch != nullptr) lowLatencySwitch->repaint();
    }
}

//==============================================================================
void JasonParkPitchAudioProcessorEditor::resized()
{
    const float sc = designScale();

    auto placeBox = [sc] (juce::Component& comp, float centreX, float centreY, float designW, float designH)
    {
        comp.setBounds (juce::roundToInt ((centreX - designW * 0.5f) * sc),
                        juce::roundToInt ((centreY - designH * 0.5f) * sc),
                        juce::roundToInt (designW * sc),
                        juce::roundToInt (designH * sc));
    };
    auto placeRect = [sc] (juce::Component& comp, float x, float y, float w, float h)
    {
        comp.setBounds (juce::roundToInt (x * sc), juce::roundToInt (y * sc),
                        juce::roundToInt (w * sc), juce::roundToInt (h * sc));
    };

    placeBox (*retuneKnob,   kRetuneX,   kKnobY, kKnobBox, kKnobBox);
    placeBox (*humanizeKnob, kHumanizeX, kKnobY, kKnobBox, kKnobBox);
    placeBox (*vibratoKnob,  kVibratoX,  kKnobY, kKnobBox, kKnobBox);
    placeBox (*formantKnob,  kFormantX,  kKnobY, kKnobBox, kKnobBox);
    placeBox (*mixKnob,      kMixX,      kKnobY, kKnobBox, kKnobBox);

    placeBox (*bypassSwitch,     kBypassToggleX, kBypassToggleY, kToggleBox, kToggleBox);
    placeBox (*lowLatencySwitch, kLowLatToggleX, kLowLatToggleY, kToggleBox, kToggleBox);

    placeRect (*inputTypeSel, kSelInputX0, kSelY0, kSelInputX1 - kSelInputX0, kSelY1 - kSelY0);
    placeRect (*keySel,       kSelKeyX0,   kSelY0, kSelKeyX1   - kSelKeyX0,   kSelY1 - kSelY0);
    placeRect (*scaleSel,     kSelScaleX0, kSelY0, kSelScaleX1 - kSelScaleX0, kSelY1 - kSelY0);
    placeRect (*refPitchSel,  kSelRefX0,   kSelY0, kSelRefX1   - kSelRefX0,   kSelY1 - kSelY0);

    // 12-note keyboard
    const float kw = (kKeyX1 - kKeyX0 - kKeyGap * (float) (kNumKeys - 1)) / (float) kNumKeys;
    for (int pc = 0; pc < kNumKeys; ++pc)
    {
        const float kx = kKeyX0 + (float) pc * (kw + kKeyGap);
        placeRect (*keyToggles[(size_t) pc], kx, kKeyY0, kw, kKeyY1 - kKeyY0);
    }
}

//==============================================================================
// Lamps / LEDs (design coordinates; called inside the scaled paint transform)
//==============================================================================
void JasonParkPitchAudioProcessorEditor::paintLamp (juce::Graphics& g, juce::Point<float> centre, float rj, bool lit) const
{
    const float R = rj * 1.42f;
    if (lit)
    {
        const float gr = R * 2.6f;
        juce::ColourGradient glow (juce::Colour (0xffff6034).withAlpha (0.62f), centre.x, centre.y,
                                   juce::Colour (0xffff6034).withAlpha (0.0f), centre.x + gr, centre.y, true);
        glow.addColour (0.30, juce::Colour (0xffff6034).withAlpha (0.38f));
        glow.addColour (0.62, juce::Colour (0xffff6034).withAlpha (0.14f));
        g.setGradientFill (glow);
        g.fillEllipse (juce::Rectangle<float> (gr * 2.0f, gr * 2.0f).withCentre (centre));
    }
    // chrome bezel
    {
        juce::ColourGradient bez (juce::Colour (0xfff4efe4), centre.x - R * 0.7f, centre.y - R * 0.8f,
                                  juce::Colour (0xff4f483f), centre.x + R * 0.7f, centre.y + R * 0.8f, false);
        bez.addColour (0.45, juce::Colour (0xffa69d8d));
        g.setGradientFill (bez);
        g.fillEllipse (juce::Rectangle<float> (R * 2.0f, R * 2.0f).withCentre (centre));
    }
    // jewel lens
    {
        juce::ColourGradient jewel (lit ? juce::Colour (0xffffe4d0) : juce::Colour (0xff7c423d),
                                    centre.x - rj * 0.35f, centre.y - rj * 0.40f,
                                    lit ? juce::Colour (0xff8a0706) : juce::Colour (0xff100404),
                                    centre.x + rj * 0.7f, centre.y + rj * 0.8f, true);
        if (lit)
        {
            jewel.addColour (0.16, juce::Colour (0xffff7e58));
            jewel.addColour (0.42, juce::Colour (0xffe3271d));
            jewel.addColour (0.78, juce::Colour (0xff8c0f0c));
        }
        else
        {
            jewel.addColour (0.30, juce::Colour (0xff4a1c1a));
            jewel.addColour (0.68, juce::Colour (0xff280c0c));
        }
        g.setGradientFill (jewel);
        g.fillEllipse (juce::Rectangle<float> (rj * 2.0f, rj * 2.0f).withCentre (centre));
    }
    // highlight
    g.setColour (juce::Colours::white.withAlpha (lit ? 0.70f : 0.26f));
    g.fillEllipse (juce::Rectangle<float> (rj * 0.78f, rj * 0.46f)
                       .withCentre ({ centre.x - rj * 0.30f, centre.y - rj * 0.36f }));
}

void JasonParkPitchAudioProcessorEditor::paintLed (juce::Graphics& g, juce::Point<float> centre, float R,
                                                   juce::Colour glow, bool lit) const
{
    if (lit)
    {
        const float gr = R * 3.4f;
        juce::ColourGradient halo (glow.withAlpha (0.58f), centre.x, centre.y,
                                   glow.withAlpha (0.0f), centre.x + gr, centre.y, true);
        halo.addColour (0.32, glow.withAlpha (0.27f));
        halo.addColour (0.64, glow.withAlpha (0.08f));
        g.setGradientFill (halo);
        g.fillEllipse (juce::Rectangle<float> (gr * 2.0f, gr * 2.0f).withCentre (centre));
    }
    // chrome bezel
    {
        const float rb = R + 1.5f;
        juce::ColourGradient bez (juce::Colour (0xfff0eadf), centre.x - rb * 0.7f, centre.y - rb * 0.8f,
                                  juce::Colour (0xff4a433a), centre.x + rb * 0.7f, centre.y + rb * 0.8f, false);
        bez.addColour (0.45, juce::Colour (0xffa49b8b));
        g.setGradientFill (bez);
        g.fillEllipse (juce::Rectangle<float> (rb * 2.0f, rb * 2.0f).withCentre (centre));
    }
    // lens
    {
        const juce::Colour bright (0xffffff00 | 0xffe6);
        const juce::Colour lighter ((juce::uint8) juce::jmin (255.0f, glow.getRed() * 1.3f + 30.0f),
                                    (juce::uint8) juce::jmin (255.0f, glow.getGreen() * 1.3f + 30.0f),
                                    (juce::uint8) juce::jmin (255.0f, glow.getBlue() * 1.3f + 30.0f));
        juce::ColourGradient lens (lit ? bright : glow.withMultipliedBrightness (0.16f),
                                   centre.x - R * 0.35f, centre.y - R * 0.40f,
                                   lit ? glow.withMultipliedBrightness (0.30f) : juce::Colour (0xff0c0a08),
                                   centre.x + R * 0.70f, centre.y + R * 0.75f, true);
        if (lit) lens.addColour (0.35, lighter);
        g.setGradientFill (lens);
        g.fillEllipse (juce::Rectangle<float> (R * 2.0f, R * 2.0f).withCentre (centre));
    }
    g.setColour (juce::Colours::white.withAlpha (lit ? 0.55f : 0.18f));
    g.fillEllipse (juce::Rectangle<float> (R * 0.86f, R * 0.50f).withCentre ({ centre.x - R * 0.32f, centre.y - R * 0.36f }));
}

//==============================================================================
// OLED pitch display (design coordinates, after the scale transform)
//==============================================================================
void JasonParkPitchAudioProcessorEditor::paintDisplay (juce::Graphics& g) const
{
    // ---- dark phosphor panel over the glass ----
    {
        const juce::Rectangle<float> panel (kGlassX0 + 4.0f, kGlassY0 + 4.0f,
                                            kGlassX1 - kGlassX0 - 8.0f, kGlassY1 - kGlassY0 - 8.0f);
        juce::ColourGradient bg (juce::Colour (0xff1a1e14), 0.0f, panel.getY(),
                                 juce::Colour (0xff0a0d09), 0.0f, panel.getBottom(), false);
        bg.addColour (0.5, juce::Colour (0xff12160f));
        g.setGradientFill (bg);
        g.fillRoundedRectangle (panel, 8.0f);
    }

    const bool live = voicedCached && hasTargetCached;

    // ---- left block: DETECTED note + cents ----
    drawLeftText (g, 110.0f, 124.0f, "DETECTED", sansSemi (8.0f), kOledDim, 120.0f);
    drawLeftText (g, 108.0f, 170.0f, live ? noteNameFromMidi ((int) std::lround (detectedMidiCached)) : juce::String ("-"),
                  monoBold (52.0f), kOledAmber, 150.0f);
    if (live)
    {
        const int centsInt = (int) std::lround (centsCached);
        drawLeftText (g, 250.0f, 168.0f, (centsInt > 0 ? "+" : "") + juce::String (centsInt), monoBold (25.0f), kOledAmber, 90.0f);
        drawLeftText (g, 330.0f, 172.0f, juce::String::fromUTF8 ("\xc2\xa2"), sansSemi (15.0f), kOledAmber, 30.0f);
    }

    // ---- cents needle bar (-50 .. +50 cents) ----
    {
        const juce::Rectangle<float> bar (kCentsBarX0, kCentsBarY, kCentsBarX1 - kCentsBarX0, kCentsBarH);
        g.setColour (juce::Colour (0xff2c2616));
        g.fillRoundedRectangle (bar, 4.0f);
        g.setColour (juce::Colour (0xff786034).withAlpha (0.55f));
        g.drawRoundedRectangle (bar, 4.0f, 0.7f);

        const float cxBar = 0.5f * (kCentsBarX0 + kCentsBarX1);
        for (float frac : { 0.0f, 0.5f, 1.0f })
        {
            const float tx = kCentsBarX0 + frac * (kCentsBarX1 - kCentsBarX0);
            g.setColour (kOledDim.withAlpha (0.8f));
            g.fillRect (tx - 0.5f, kCentsBarY - 2.0f, 1.0f, kCentsBarH + 4.0f);
        }
        drawLeftText (g, kCentsBarX0, kCentsBarY + kCentsBarH + 9.5f, "-50", sansPlain (6.4f), kOledDim, 40.0f);
        drawCentredText (g, cxBar, kCentsBarY + kCentsBarH + 9.5f, "0", sansPlain (6.4f), kOledDim, 40.0f);
        drawRightText (g, kCentsBarX1 + 4.0f, kCentsBarY + kCentsBarH + 9.5f, "+50", sansPlain (6.4f), kOledDim, 40.0f);

        if (live)
        {
            const float c = juce::jlimit (-50.0f, 50.0f, (float) centsCached);
            const float nx = cxBar + (c / 50.0f) * (kCentsBarX1 - kCentsBarX0) * 0.5f * 0.96f;
            g.setColour (juce::Colour (0xffffd678));
            juce::Path up, down;
            up.addTriangle (nx, kCentsBarY - 7.0f, nx - 3.2f, kCentsBarY + 1.5f, nx + 3.2f, kCentsBarY + 1.5f);
            down.addTriangle (nx, kCentsBarY + kCentsBarH + 7.0f, nx - 3.2f, kCentsBarY + kCentsBarH - 1.5f,
                              nx + 3.2f, kCentsBarY + kCentsBarH - 1.5f);
            g.fillPath (up);
            g.fillPath (down);
        }
    }

    // ---- TARGET note + IN TUNE pill ----
    drawLeftText (g, 110.0f, 250.0f, "TARGET", sansSemi (8.0f), kOledDim, 120.0f);
    drawLeftText (g, 108.0f, 272.0f, hasTargetCached ? noteNameFromMidi (targetMidiCached) : juce::String ("-"),
                  monoBold (24.0f), kOledGreen, 90.0f);
    {
        const juce::Rectangle<float> pill (196.0f, 258.0f, 78.0f, 18.0f);
        const bool inTune = live && std::fabs (outputCentsCached) < 5.0;
        juce::ColourGradient pg (inTune ? juce::Colour (0xff284a1e) : juce::Colour (0xff2a2a1c),
                                 0.0f, pill.getY(), inTune ? juce::Colour (0xff182e12) : juce::Colour (0xff1a1a12),
                                 0.0f, pill.getBottom(), false);
        g.setGradientFill (pg);
        g.fillRoundedRectangle (pill, 9.0f);
        g.setColour (kOledGreen.withAlpha (inTune ? 0.75f : 0.22f));
        g.drawRoundedRectangle (pill, 9.0f, 0.8f);
        paintLed (g, { pill.getX() + 12.0f, pill.getCentreY() }, 2.6f, kLedGreen, inTune);
        drawCentredText (g, pill.getCentreX() + 6.0f, pill.getCentreY() + 0.4f, "IN TUNE", sansSemi (7.4f),
                         inTune ? kOledGreen : kOledDim.withAlpha (0.6f), 60.0f);
    }

    // ---- pitch trace panel ----
    {
        const juce::Rectangle<float> panel (kTraceX0, kTraceY0, kTraceX1 - kTraceX0, kTraceY1 - kTraceY0);
        juce::ColourGradient bg (juce::Colour (0xff10140d), 0.0f, panel.getY(),
                                 juce::Colour (0xff090c08), 0.0f, panel.getBottom(), false);
        g.setGradientFill (bg);
        g.fillRoundedRectangle (panel, 6.0f);
        g.setColour (juce::Colour (0xff96783e).withAlpha (0.45f));
        g.drawRoundedRectangle (panel, 6.0f, 0.7f);

        // grid
        const float plotX0 = kTracePlotX0, plotX1 = kTracePlotX1;
        for (int cval : { 50, 25, 0, -25, -50 })
        {
            const float gy = kTraceMidY - (float) cval / 50.0f * kTraceHalf;
            g.setColour (juce::Colour (0xffaa8c50).withAlpha (cval == 0 ? 0.55f : 0.22f));
            g.fillRect (plotX0 - 4.0f, gy - 0.35f, plotX1 - plotX0 + 8.0f, 0.7f);
            if (cval == 50)  drawLeftText (g, kTraceX0 + 6.0f, gy, "+50", sansPlain (6.4f), kOledDim, 30.0f);
            if (cval == 0)   drawLeftText (g, kTraceX0 + 6.0f, gy, "0", sansPlain (6.4f), kOledDim, 30.0f);
            if (cval == -50) drawLeftText (g, kTraceX0 + 6.0f, gy, "-50", sansPlain (6.4f), kOledDim, 30.0f);
        }
        for (int k = 1; k < 8; ++k)
        {
            const float gx = plotX0 + (float) k * (plotX1 - plotX0) / 8.0f;
            g.setColour (juce::Colour (0xffaa8c50).withAlpha (0.14f));
            g.fillRect (gx - 0.3f, kTraceY0 + 8.0f, 0.6f, kTraceY1 - kTraceY0 - 16.0f);
        }
        drawLeftText (g, kTraceX0 + 30.0f, kTraceY0 + 11.0f, "PITCH TRACE", sansSemi (7.2f), kOledDim, 100.0f);
        paintLed (g, { kTraceX1 - 74.0f, kTraceY0 + 11.0f }, 2.2f, kOledAmber, true);
        paintLed (g, { kTraceX1 - 34.0f, kTraceY0 + 11.0f }, 2.2f, kOledGreen, true);
        drawLeftText (g, kTraceX1 - 68.0f, kTraceY0 + 11.5f, "in", sansPlain (6.8f), kOledDim, 24.0f);
        drawLeftText (g, kTraceX1 - 28.0f, kTraceY0 + 11.5f, "out", sansPlain (6.8f), kOledDim, 28.0f);

        // traces (history is chronological; 1000 = no target / unvoiced)
        auto drawTrace = [&] (const std::array<float, JasonParkPitchAudioProcessor::kHistLen>& data, juce::Colour colour)
        {
            juce::Path path;
            bool open = false;
            float lastX = plotX0, lastY = kTraceMidY;
            for (int i = 0; i < JasonParkPitchAudioProcessor::kHistLen; ++i)
            {
                const float v = data[(size_t) i];
                if (v > 900.0f) { open = false; continue; }
                const float x = plotX0 + (plotX1 - plotX0) * (float) i / (float) (JasonParkPitchAudioProcessor::kHistLen - 1);
                const float y = kTraceMidY - juce::jlimit (-50.0f, 50.0f, v) / 50.0f * kTraceHalf;
                if (! open) { path.startNewSubPath (x, y); open = true; }
                else path.lineTo (x, y);
                lastX = x; lastY = y;
            }
            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (open)
            {
                g.setColour (colour.brighter (0.35f));
                g.fillEllipse (lastX - 2.2f, lastY - 2.2f, 4.4f, 4.4f);
            }
        };
        drawTrace (histIn,  kOledAmber);
        drawTrace (histOut, kOledGreen);
    }

    // ---- right block: target, shift / latency / detect read-outs, confidence ----
    const float rx = 902.0f;
    drawLeftText (g, rx, 124.0f, "TARGET NOTE", sansSemi (8.0f), kOledDim, 120.0f);
    drawLeftText (g, rx - 2.0f, 168.0f, hasTargetCached ? noteNameFromMidi (targetMidiCached) : juce::String ("-"),
                  monoBold (40.0f), kOledGreen, 130.0f);

    {
        const float shiftCents = (float) (shiftCached * 100.0);
        const juce::String shiftStr = juce::String ("SHIFT  ") + (shiftCents > 0.05f ? "+" : "") + juce::String (shiftCents, 1) + juce::String::fromUTF8 (" \xc2\xa2");
        drawLeftText (g, rx, 202.0f, shiftStr, monoBold (11.5f), kOledAmber, 270.0f);

        const juce::String latStr = "LATENCY  " + juce::String (latencyMsCached, 1) + " ms / " + juce::String (latencySamplesCached);
        drawLeftText (g, rx, 220.0f, latStr, monoBold (11.5f), kOledAmber, 270.0f);

        const juce::String hzStr = live ? "DETECT " + juce::String (detectedHzCached, 1) + " Hz"
                                        : juce::String ("DETECT   ---   Hz");
        drawLeftText (g, rx, 238.0f, hzStr, monoBold (11.5f), kOledAmber, 270.0f);
    }

    // confidence bar
    {
        const juce::Rectangle<float> cb (rx + 44.0f, 254.0f, 226.0f, 9.0f);
        g.setColour (juce::Colour (0xff2c2616));
        g.fillRoundedRectangle (cb, 4.0f);
        const float conf = juce::jlimit (0.0f, 1.0f, (float) confidenceCached);
        if (conf > 0.01f)
        {
            juce::ColourGradient fg (juce::Colour (0xffffd678), cb.getX(), 0.0f,
                                     juce::Colour (0xffd28c32), cb.getRight(), 0.0f, false);
            g.setGradientFill (fg);
            g.fillRoundedRectangle (cb.withWidth (juce::jmax (4.0f, cb.getWidth() * conf)).reduced (1.0f), 3.5f);
        }
        drawLeftText (g, rx, 258.5f, "CONF", sansSemi (7.2f), kOledDim, 40.0f);
    }

    // VOICED lamp
    paintLed (g, { 1156.0f, 126.0f }, 3.4f, kLedGreen, voicedCached);
    drawRightText (g, 1146.0f, 126.5f, "VOICED", sansSemi (7.2f), kOledDim, 60.0f);
}

//==============================================================================
void JasonParkPitchAudioProcessorEditor::paint (juce::Graphics& g)
{
    const float sc = designScale();

    juce::Graphics::ScopedSaveState saved (g);
    g.addTransform (juce::AffineTransform::scale (sc));

    // brushed antique-gold faceplate (2048 x 960 -> 1280 x 600 design grid)
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (backgroundImage, 0, 0, kDesignWidth, kDesignHeight,
                 0, 0, backgroundImage.getWidth(), backgroundImage.getHeight());

    // Jasonpark script autograph
    g.drawImage (signatureImage, kSigX, kSigY, kSigW, kSigH, 0, 0, signatureImage.getWidth(), signatureImage.getHeight());

    // recessed OLED pitch display
    paintDisplay (g);

    // pilot lamp (red jewel, lit while BYPASS is OFF = active) and LOW-LATENCY LED
    paintLamp (g, { kBypassLampX, kBypassLampY }, kBypassLampR, ! lastBypassState);
    paintLed  (g, { kLowLatLedX, kLowLatLedY }, kLowLatLedR, kLedGreen, lastLowLatState);
}
