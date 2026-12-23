#include "PluginEditor.h"
#include "BinaryData.h"

#include <cmath>
#include <utility>

//==============================================================================
namespace
{
    inline float degToRad (float degrees) { return degrees * juce::MathConstants<float>::pi / 180.0f; }

    const juce::Colour kLedGreen       (0xff5cf04e);

    const char* const kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    // piano key layout: pitch classes (white keys are placed left to right,
    // the black keys sit on the boundaries and are created last so they hit-test first)
    const int kWhitePC[7] = { 0, 2, 4, 5, 7, 9, 11 };
    const int kBlackPC[5] = { 1, 3, 6, 8, 10 };
    const int kBlackAfterWhite[5] = { 0, 1, 3, 4, 5 };            // C# after C, D# after D, F# after F ...
    const float kBlackOffset[5] = { -0.10f, 0.10f, -0.10f, 0.0f, 0.10f };   // fraction of the white key width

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

    // (knob / switch / piano shapes are drawn directly in the paint methods below)
}

//==============================================================================
const juce::Colour JasonParkPitchAudioProcessorEditor::kOledAmber (0xffffbe5c);
const juce::Colour JasonParkPitchAudioProcessorEditor::kOledGreen (0xff96f078);
const juce::Colour JasonParkPitchAudioProcessorEditor::kOledDim   (0xffa28450);
const juce::Colour JasonParkPitchAudioProcessorEditor::kEngraveDark (0xff16120c);

//==============================================================================
// KnobSlider: WA-2A style black bakelite pointer knob + brushed silver cap
//==============================================================================
JasonParkPitchAudioProcessorEditor::KnobSlider::KnobSlider (float angleAtMinDeg, float angleAtMaxDeg)
    : juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox),
      angMin (angleAtMinDeg), angMax (angleAtMaxDeg)
{
    setRotaryParameters (degToRad (angMin + 90.0f), degToRad (angMax + 90.0f), true);
    setMouseDragSensitivity (220);
    setWantsKeyboardFocus (false);
}

void JasonParkPitchAudioProcessorEditor::KnobSlider::mouseDown (const juce::MouseEvent& e)
{
    // Ctrl + left click (Cmd + click on macOS): snap the knob to 0.0
    if ((e.mods.isCtrlDown() || e.mods.isCommandDown()) && ! e.mods.isRightButtonDown() && ! e.mods.isPopupMenu())
    {
        if (onCtrlZero != nullptr)
            onCtrlZero();
        return;
    }
    juce::Slider::mouseDown (e);
}

void JasonParkPitchAudioProcessorEditor::KnobSlider::paint (juce::Graphics& g)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    const float k = (float) getWidth() / kKnobBox;
    const auto centre = getLocalBounds().toFloat().getCentre();

    const float t = juce::jlimit (0.0f, 1.0f, (float) valueToProportionOfLength (getValue()));
    const float ang = degToRad (angMin + (angMax - angMin) * t);
    const float dx = std::cos (ang), dy = std::sin (ang);
    const float nx = -dy, ny = dx;

    const auto P = [&] (float radius, float side) -> juce::Point<float>
    {
        return { centre.x + (dx * radius + nx * side) * k, centre.y + (dy * radius + ny * side) * k };
    };

    // ---- soft drop shadow under the skirt ----
    {
        const float r = (kKnobBodyR + 4.0f) * k;
        const juce::Point<float> sc { centre.x + 1.6f * k, centre.y + 2.4f * k };
        juce::ColourGradient sh (juce::Colours::black.withAlpha (0.42f), sc.x, sc.y,
                                 juce::Colours::black.withAlpha (0.0f), sc.x + r, sc.y, true);
        sh.addColour (0.72, juce::Colours::black.withAlpha (0.22f));
        g.setGradientFill (sh);
        g.fillEllipse (juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (sc));
    }

    // ---- dark recessed seat ring ----
    {
        const float rr = (kKnobBodyR + 2.4f) * k;
        g.setColour (juce::Colour (0xff0f0d0b).withAlpha (0.88f));
        g.fillEllipse (juce::Rectangle<float> (2.0f * rr, 2.0f * rr).withCentre (centre));
    }

    // ---- black bakelite conical skirt ----
    {
        const float R = kKnobBodyR * k;
        juce::ColourGradient skirt (juce::Colour (0xff5c5c62), centre.x - R * 0.38f, centre.y - R * 0.42f,
                                    juce::Colour (0xff060607), centre.x + R * 0.44f, centre.y + R * 0.56f, true);
        skirt.addColour (0.26, juce::Colour (0xff3d3d42));
        skirt.addColour (0.55, juce::Colour (0xff1e1e21));
        skirt.addColour (0.82, juce::Colour (0xff111113));
        g.setGradientFill (skirt);
        g.fillEllipse (juce::Rectangle<float> (2.0f * R, 2.0f * R).withCentre (centre));

        // rim light (upper-left) + faint lower-right edge
        g.setColour (juce::Colours::white.withAlpha (0.16f));
        g.drawEllipse (juce::Rectangle<float> (2.0f * R - 1.4f * k, 2.0f * R - 1.4f * k).withCentre (centre), 0.9f * k);
        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, R - 1.6f * k, R - 1.6f * k, 0.0f, degToRad (190.0f), degToRad (275.0f), true);
        g.setColour (juce::Colours::white.withAlpha (0.30f));
        g.strokePath (arc, juce::PathStrokeType (1.3f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // ---- rotating pointer nose (protrudes past the skirt toward the value) ----
    {
        const float bx = kKnobNoseBaseR * k, hb = 9.2f * k;
        const float sx = 38.6f * k, ht = 4.6f * k;
        const float tx = kKnobNoseTipR * k;
        juce::Path nose;
        nose.startNewSubPath (bx, -hb);
        nose.lineTo (sx, -ht);
        nose.quadraticTo (tx, -ht, tx, 0.0f);
        nose.quadraticTo (tx, ht, sx, ht);
        nose.lineTo (bx, hb);
        nose.closeSubPath();
        const auto xf = juce::AffineTransform::rotation (ang, 0.0f, 0.0f).translated (centre.x, centre.y);

        juce::Path noseShadow = nose;
        noseShadow.applyTransform (xf.followedBy (juce::AffineTransform::translation (1.1f * k, 1.4f * k)));
        g.setColour (juce::Colours::black.withAlpha (0.34f));
        g.fillPath (noseShadow);

        juce::Path noseDrawn = nose;
        noseDrawn.applyTransform (xf);
        // shaded from the light side (top-left generally) to the far edge
        juce::ColourGradient ng (juce::Colour (0xff44444a), P (kKnobNoseBaseR, -7.5f).x, P (kKnobNoseBaseR, -7.5f).y,
                                 juce::Colour (0xff0a0a0b), P (kKnobNoseTipR, 6.5f).x, P (kKnobNoseTipR, 6.5f).y, false);
        ng.addColour (0.42, juce::Colour (0xff242428));
        g.setGradientFill (ng);
        g.fillPath (noseDrawn);

        // lit edge along the pointer
        g.setColour (juce::Colours::white.withAlpha (0.20f));
        g.drawLine ({ P (kKnobNoseBaseR + 2.0f, -6.2f), P (kKnobNoseTipR - 5.0f, -3.2f) }, 0.8f * k);
    }

    // ---- white indicator line (shadow first, then the crisp line) ----
    {
        const float hw = kKnobLineHalfW * k;
        const auto linePath = [&] (juce::Point<float> off)
        {
            juce::Path p;
            const auto a = P (kKnobLineR0, -kKnobLineHalfW) + off;
            const auto b = P (kKnobLineR1, -kKnobLineHalfW) + off;
            p.startNewSubPath (a);
            p.lineTo (b);
            p.lineTo (b + juce::Point<float> (nx * 2.0f * hw, ny * 2.0f * hw));
            p.lineTo (a + juce::Point<float> (nx * 2.0f * hw, ny * 2.0f * hw));
            p.closeSubPath();
            p.addEllipse (juce::Rectangle<float> (2.0f * hw, 2.0f * hw).withCentre (a + juce::Point<float> (nx * hw, ny * hw)));
            p.addEllipse (juce::Rectangle<float> (2.0f * hw, 2.0f * hw).withCentre (b + juce::Point<float> (nx * hw, ny * hw)));
            return p;
        };

        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillPath (linePath ({ 0.6f * k, 0.9f * k }));
        g.setColour (juce::Colour (0xfff4f1e6));
        g.fillPath (linePath ({ 0.0f, 0.0f }));
    }

    // ---- brushed silver centre cap (spin cap) ----
    {
        const float R = kKnobCapR * k;
        const juce::Rectangle<float> er (2.0f * R, 2.0f * R);
        const auto cap = er.withCentre (centre);
        juce::Path capPath;
        capPath.addEllipse (cap);

        // dark ring around the cap
        g.setColour (juce::Colour (0xff08080a));
        g.fillEllipse (cap.expanded (1.1f * k));

        {
            juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (capPath);
            juce::ColourGradient chrome (juce::Colour (0xfffbfbf8), centre.x - R * 0.42f, centre.y - R * 0.46f,
                                         juce::Colour (0xff62625f), centre.x + R * 0.50f, centre.y + R * 0.56f, false);
            chrome.addColour (0.30, juce::Colour (0xffd6d6d1));
            chrome.addColour (0.55, juce::Colour (0xffababa6));
            chrome.addColour (0.80, juce::Colour (0xff7c7c78));
            g.setGradientFill (chrome);
            g.fillRect (cap.expanded (1.0f));

            // brushed-metal streaks (diagonal), clipped to the cap
            for (int i = -7; i <= 7; ++i)
            {
                const float off = (float) i * 0.19f * R;
                const bool  light = (i % 2) == 0;
                g.setColour ((light ? juce::Colours::white : juce::Colours::black)
                                 .withAlpha (light ? 0.10f : 0.08f));
                const juce::Point<float> a { centre.x - R * 1.2f, centre.y + off - R * 0.85f };
                const juce::Point<float> b { centre.x + R * 1.2f, centre.y + off + R * 0.85f };
                g.drawLine ({ a, b }, 0.55f * k);
            }

            // specular sweep band
            juce::Path band;
            band.addRoundedRectangle (-R * 0.55f, -R * 0.16f, R * 1.10f, R * 0.32f, R * 0.16f);
            band.applyTransform (juce::AffineTransform::rotation (degToRad (-38.0f)).translated (centre.x - R * 0.15f, centre.y - R * 0.15f));
            g.setColour (juce::Colours::white.withAlpha (0.32f));
            g.fillPath (band);
        }

        // cap rim highlight + inner shadow line
        g.setColour (juce::Colours::black.withAlpha (0.72f));
        g.drawEllipse (cap.reduced (0.3f * k), 0.9f * k);
        juce::Path capArc;
        capArc.addCentredArc (centre.x, centre.y, R - 1.5f * k, R - 1.5f * k, 0.0f, degToRad (185.0f), degToRad (280.0f), true);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.strokePath (capArc, juce::PathStrokeType (1.0f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

//==============================================================================
// ToggleSwitch: black bakelite rotary OFF / ON switch with rotating ridge bar
//==============================================================================
JasonParkPitchAudioProcessorEditor::ToggleSwitch::ToggleSwitch (bool activeWhenToggleTrue)
    : juce::Button ("toggle"), onWhenToggleTrue (activeWhenToggleTrue)
{
    setClickingTogglesState (true);
    setWantsKeyboardFocus (false);
}

bool JasonParkPitchAudioProcessorEditor::ToggleSwitch::tickAnimation (float dtSeconds)
{
    const bool active = onWhenToggleTrue ? getToggleState() : ! getToggleState();
    const float target = active ? kSwitchOnDeg : kSwitchOffDeg;
    if (! angleInit) { angleDeg = target; angleInit = true; return true; }
    const float step = 300.0f * dtSeconds;                       // 90 deg in 0.3 s
    const float delta = target - angleDeg;
    if (std::fabs (delta) <= step)
    {
        if (angleDeg == target) return false;
        angleDeg = target;
        return true;
    }
    angleDeg += (delta > 0.0f ? step : -step);
    return true;
}

void JasonParkPitchAudioProcessorEditor::ToggleSwitch::paintButton (juce::Graphics& g, bool, bool)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    const float k = (float) getWidth() / kToggleBox;
    const auto centre = getLocalBounds().toFloat().getCentre();
    const float ang = degToRad (angleDeg);
    const float dx = std::cos (ang), dy = std::sin (ang);
    const float nx = -dy, ny = dx;
    const float R = kSwitchBodyR * k;

    const auto P = [&] (float radius, float side) -> juce::Point<float>
    {
        return { centre.x + (dx * radius + nx * side) * k, centre.y + (dy * radius + ny * side) * k };
    };

    // ---- shadow + dark seat ----
    {
        const float r = (kSwitchBodyR + 4.0f) * k;
        const juce::Point<float> sc { centre.x + 1.5f * k, centre.y + 2.2f * k };
        juce::ColourGradient sh (juce::Colours::black.withAlpha (0.40f), sc.x, sc.y,
                                 juce::Colours::black.withAlpha (0.0f), sc.x + r, sc.y, true);
        sh.addColour (0.72, juce::Colours::black.withAlpha (0.20f));
        g.setGradientFill (sh);
        g.fillEllipse (juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (sc));

        const float rr = (kSwitchBodyR + 2.4f) * k;
        g.setColour (juce::Colour (0xff0e0c0a).withAlpha (0.88f));
        g.fillEllipse (juce::Rectangle<float> (2.0f * rr, 2.0f * rr).withCentre (centre));
    }

    // ---- black bakelite round body ----
    {
        juce::ColourGradient body (juce::Colour (0xff56565b), centre.x - R * 0.38f, centre.y - R * 0.42f,
                                   juce::Colour (0xff060607), centre.x + R * 0.44f, centre.y + R * 0.56f, true);
        body.addColour (0.26, juce::Colour (0xff39393e));
        body.addColour (0.58, juce::Colour (0xff1c1c1f));
        body.addColour (0.84, juce::Colour (0xff101012));
        g.setGradientFill (body);
        g.fillEllipse (juce::Rectangle<float> (2.0f * R, 2.0f * R).withCentre (centre));
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.drawEllipse (juce::Rectangle<float> (2.0f * R - 1.2f * k, 2.0f * R - 1.2f * k).withCentre (centre), 0.8f * k);
    }

    // ---- raised ridge bar (rotates with the switch) ----
    {
        const float hl = kSwitchBarHalfLen * k, ht = kSwitchBarHalfTh * k;
        juce::Path bar;
        bar.addRoundedRectangle (-hl, -ht, 2.0f * hl, 2.0f * ht, ht);
        const auto xf = juce::AffineTransform::rotation (ang, 0.0f, 0.0f).translated (centre.x, centre.y);

        juce::Path barShadow = bar;
        barShadow.applyTransform (xf.followedBy (juce::AffineTransform::translation (1.0f * k, 1.6f * k)));
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillPath (barShadow);

        juce::Path barDrawn = bar;
        barDrawn.applyTransform (xf);

        juce::ColourGradient bg (juce::Colour (0xff4a4a50), P (kSwitchBarHalfLen, -kSwitchBarHalfTh).x, P (kSwitchBarHalfLen, -kSwitchBarHalfTh).y,
                                 juce::Colour (0xff0b0b0c), P (kSwitchBarHalfLen, kSwitchBarHalfTh).x, P (kSwitchBarHalfLen, kSwitchBarHalfTh).y, false);
        bg.addColour (0.35, juce::Colour (0xff2a2a2e));
        bg.addColour (0.70, juce::Colour (0xff131315));
        g.setGradientFill (bg);
        g.fillPath (barDrawn);

        // top-edge highlight of the bar
        g.setColour (juce::Colours::white.withAlpha (0.22f));
        g.drawLine ({ P (kSwitchBarHalfLen - 4.0f, -kSwitchBarHalfTh + 1.1f), P (-kSwitchBarHalfLen + 4.0f, -kSwitchBarHalfTh + 1.1f) }, 0.7f * k);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawLine ({ P (kSwitchBarHalfLen - 4.0f, kSwitchBarHalfTh - 0.8f), P (-kSwitchBarHalfLen + 4.0f, kSwitchBarHalfTh - 0.8f) }, 0.8f * k);
    }

    // ---- crisp white indicator line on the bar (points to OFF / ON) ----
    {
        const float hw = kSwitchLineHalfW * k;
        const auto linePath = [&] (juce::Point<float> off)
        {
            juce::Path p;
            const auto a = P (2.0f, -kSwitchLineHalfW) + off;
            const auto b = P (kSwitchBarHalfLen - 4.0f, -kSwitchLineHalfW) + off;
            p.startNewSubPath (a);
            p.lineTo (b);
            p.lineTo (b + juce::Point<float> (nx * 2.0f * hw, ny * 2.0f * hw));
            p.lineTo (a + juce::Point<float> (nx * 2.0f * hw, ny * 2.0f * hw));
            p.closeSubPath();
            p.addEllipse (juce::Rectangle<float> (2.0f * hw, 2.0f * hw).withCentre (a + juce::Point<float> (nx * hw, ny * hw)));
            p.addEllipse (juce::Rectangle<float> (2.0f * hw, 2.0f * hw).withCentre (b + juce::Point<float> (nx * hw, ny * hw)));
            return p;
        };
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillPath (linePath ({ 0.5f * k, 0.8f * k }));
        g.setColour (juce::Colour (0xfff4f1e6));
        g.fillPath (linePath ({ 0.0f, 0.0f }));
    }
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
    g.setFont (sansBold (17.0f * sc));
    g.setColour (kOledAmber);
    g.drawText (getText(), r.translated (0.0f, 0.6f * sc), juce::Justification::centred, false);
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
// KeyToggle: one piano key of the 1-octave keyboard (white keys + black keys on top)
//==============================================================================
JasonParkPitchAudioProcessorEditor::KeyToggle::KeyToggle (int pitchClassIndex, bool isBlackKey)
    : juce::Button ("noteKey"), pitchClass (pitchClassIndex), black (isBlackKey)
{
    setClickingTogglesState (true);
    setWantsKeyboardFocus (false);
}

void JasonParkPitchAudioProcessorEditor::KeyToggle::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    const auto r = getLocalBounds().toFloat();
    const bool active = getToggleState();
    const juce::String name (kNoteNames[pitchClass]);

    if (! black)
    {
        const float k = r.getHeight() / (kKeyY1 - kKeyY0);          // design scale (56 px tall)
        auto rr = r.reduced (0.6f * k, 0.4f * k);

        if (active)
        {
            // lit white key: ivory -> gold glow
            juce::ColourGradient grad (juce::Colour (0xfffff6dd), 0.0f, rr.getY(), juce::Colour (0xffd9983a), 0.0f, rr.getBottom(), false);
            grad.addColour (0.40, juce::Colour (0xfff8dc96));
            grad.addColour (0.78, juce::Colour (0xffefbb58));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rr, 3.5f * k);

            g.setColour (juce::Colours::white.withAlpha (0.48f));
            g.fillRoundedRectangle (rr.reduced (2.4f * k, 1.5f * k).withHeight (5.5f * k), 2.4f * k);
            g.setColour (juce::Colour (0xfffff9e8).withAlpha (0.45f));
            g.fillRoundedRectangle (rr.reduced (3.0f * k, 2.0f * k).withTrimmedTop (rr.getHeight() - 7.0f * k - 4.0f * k).withHeight (5.0f * k), 2.0f * k);
            if (highlighted) { g.setColour (juce::Colours::white.withAlpha (0.18f)); g.fillRoundedRectangle (rr, 3.5f * k); }

            g.setColour (juce::Colour (0xff6e4a14));
            g.drawRoundedRectangle (rr, 3.5f * k, 1.0f * k);

            g.setFont (sansBold (16.0f * k));
            g.setColour (juce::Colour (0xff33210a));
            g.drawText (name, juce::Rectangle<float> (r.getX(), r.getBottom() - 23.0f * k, r.getWidth(), 19.0f * k),
                        juce::Justification::centred, false);
        }
        else
        {
            // unlit white key: dark slate
            juce::ColourGradient grad (juce::Colour (0xff2e3540), 0.0f, rr.getY(), juce::Colour (0xff171b21), 0.0f, rr.getBottom(), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rr, 3.5f * k);
            g.setColour (juce::Colour (0xff0b0e12).withAlpha (0.55f));
            g.fillRoundedRectangle (rr.reduced (2.4f * k, 1.5f * k).withHeight (4.5f * k), 2.0f * k);
            if (highlighted) { g.setColour (juce::Colours::white.withAlpha (0.08f)); g.fillRoundedRectangle (rr, 3.5f * k); }
            g.setColour (juce::Colour (0xff526070).withAlpha (0.9f));
            g.drawRoundedRectangle (rr, 3.5f * k, 0.9f * k);

            g.setFont (sansBold (16.0f * k));
            g.setColour (juce::Colour (0xff93a1b4));
            g.drawText (name, juce::Rectangle<float> (r.getX(), r.getBottom() - 23.0f * k, r.getWidth(), 19.0f * k),
                        juce::Justification::centred, false);
        }
    }
    else
    {
        const float designH = kBlackH;
        const float k = r.getHeight() / designH;
        auto rr = r.reduced (0.5f * k, 0.3f * k);

        // soft shadow cast on the white keys underneath
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (rr.translated (1.2f * k, 2.2f * k), 3.2f * k);

        if (active)
        {
            // lit black key: amber / gold indicator
            juce::ColourGradient grad (juce::Colour (0xffffe2a0), 0.0f, rr.getY(), juce::Colour (0xffbf741d), 0.0f, rr.getBottom(), false);
            grad.addColour (0.42, juce::Colour (0xfff5ae3a));
            grad.addColour (0.80, juce::Colour (0xffe0932a));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rr, 3.2f * k);

            g.setColour (juce::Colour (0xfffff6d8).withAlpha (0.65f));
            g.drawRoundedRectangle (rr.reduced (0.4f * k), 3.0f * k, 1.2f * k);
            g.setColour (juce::Colours::white.withAlpha (0.42f));
            g.fillRoundedRectangle (rr.reduced (2.0f * k, 1.2f * k).withHeight (3.5f * k), 1.8f * k);

            g.setFont (sansBold (10.0f * k));
            g.setColour (juce::Colour (0xff2b1905));
            g.drawText (name, r.translated (0.0f, 0.4f * k), juce::Justification::centred, false);
        }
        else
        {
            // unlit black key: matte black
            juce::ColourGradient grad (juce::Colour (0xff26262a), 0.0f, rr.getY(), juce::Colour (0xff060607), 0.0f, rr.getBottom(), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rr, 3.2f * k);
            g.setColour (juce::Colours::white.withAlpha (0.16f));
            g.drawRoundedRectangle (rr.reduced (0.5f * k), 3.0f * k, 0.7f * k);

            g.setFont (sansBold (10.0f * k));
            g.setColour (juce::Colour (0xff7f8894));
            g.drawText (name, r.translated (0.0f, 0.4f * k), juce::Justification::centred, false);
        }
    }
}

//==============================================================================
// Editor
//==============================================================================
JasonParkPitchAudioProcessorEditor::JasonParkPitchAudioProcessorEditor (JasonParkPitchAudioProcessor& p)
    : juce::AudioProcessorEditor (&p),
      processorRef (p)
{
    backgroundImage = juce::ImageCache::getFromMemory (BinaryData::panel_bg_png,       BinaryData::panel_bg_pngSize);
    signatureImage  = juce::ImageCache::getFromMemory (BinaryData::signature_dark_png, BinaryData::signature_dark_pngSize);

    // ---- five WA-2A style rotary knobs ------------------------------------------------
    retuneKnob  = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    humanizeKnob= std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    vibratoKnob = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    formantKnob = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);
    mixKnob     = std::make_unique<KnobSlider> (kDialMinDeg, kDialMaxDeg);

    // double click returns to the printed default (50 / 0 / 0 / 0 / 100)
    retuneKnob  ->setDoubleClickReturnValue (true,  50.0);
    humanizeKnob->setDoubleClickReturnValue (true,   0.0);
    vibratoKnob ->setDoubleClickReturnValue (true,   0.0);
    formantKnob ->setDoubleClickReturnValue (true,   0.0);
    mixKnob     ->setDoubleClickReturnValue (true, 100.0);

    // Ctrl/Cmd + left click snaps any knob to 0 (formal gesture + parameter notification)
    auto wireCtrlZero = [this] (KnobSlider& knob, const char* paramId)
    {
        knob.onCtrlZero = [this, paramId]()
        {
            if (auto* param = processorRef.apvts.getParameter (paramId))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost (param->convertTo0to1 (0.0f));
                param->endChangeGesture();
            }
        };
    };
    wireCtrlZero (*retuneKnob,   JasonParkPitchAudioProcessor::paramRetuneSpeed);
    wireCtrlZero (*humanizeKnob, JasonParkPitchAudioProcessor::paramHumanize);
    wireCtrlZero (*vibratoKnob,  JasonParkPitchAudioProcessor::paramVibrato);
    wireCtrlZero (*formantKnob,  JasonParkPitchAudioProcessor::paramFormantShift);
    wireCtrlZero (*mixKnob,      JasonParkPitchAudioProcessor::paramMix);

    for (auto* knob : { retuneKnob.get(), humanizeKnob.get(), vibratoKnob.get(), formantKnob.get(), mixKnob.get() })
        addAndMakeVisible (*knob);

    // ---- rotary OFF / ON switches ------------------------------------------------------
    bypassSwitch     = std::make_unique<ToggleSwitch> (true);   // ON while bypass == true
    lowLatencySwitch = std::make_unique<ToggleSwitch> (true);   // ON while lowLatency == true
    addAndMakeVisible (*bypassSwitch);
    addAndMakeVisible (*lowLatencySwitch);

    // ---- parameter attachments ----------------------------------------------------------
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
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 ((float) next));
            param->endChangeGesture();
            raw->repaint();
        };
        addAndMakeVisible (*raw);
        return sel;
    };

    inputTypeSel = makeChoiceSelector (JasonParkPitchAudioProcessor::paramInputType, 4);
    keySel       = makeChoiceSelector (JasonParkPitchAudioProcessor::paramKey, 12);
    scaleSel     = makeChoiceSelector (JasonParkPitchAudioProcessor::paramScale, 4);

    // Changing KEY or SCALE immediately rewrites the 12 note switches to that key+scale
    {
        auto baseKey   = keySel->cycle;
        auto baseScale = scaleSel->cycle;
        keySel->cycle   = [this, baseKey]   (int dir) { baseKey (dir);   syncKeyScaleNotes(); };
        scaleSel->cycle = [this, baseScale] (int dir) { baseScale (dir); syncKeyScaleNotes(); };
    }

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
            pRef->beginChangeGesture();
            pRef->setValueNotifyingHost (pRef->convertTo0to1 (next));
            pRef->endChangeGesture();
            raw->repaint();
        };
    }
    addAndMakeVisible (*refPitchSel);

    // remember the current KEY / SCALE so the timer only re-syncs on a real change
    if (auto* kp = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramKey)))
        lastKeyIdxCached = kp->getIndex();
    if (auto* sp = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramScale)))
        lastScaleIdxCached = sp->getIndex();

    // ---- piano keyboard: 7 white keys first, then the 5 black keys on top ---------------
    for (int wi = 0; wi < kNumWhite; ++wi)
    {
        const int pc = kWhitePC[wi];
        keyToggles[(size_t) pc] = std::make_unique<KeyToggle> (pc, false);
        addAndMakeVisible (*keyToggles[(size_t) pc]);
    }
    for (int bi = 0; bi < kNumBlack; ++bi)
    {
        const int pc = kBlackPC[bi];
        keyToggles[(size_t) pc] = std::make_unique<KeyToggle> (pc, true);
        addAndMakeVisible (*keyToggles[(size_t) pc]);
    }
    for (int pc = 0; pc < kNumKeys; ++pc)
    {
        const juce::String id = juce::String (JasonParkPitchAudioProcessor::paramNotePrefix) + juce::String (pc);
        keyAttachments[(size_t) pc] = std::make_unique<ButtonAttachment> (processorRef.apvts, id, *keyToggles[(size_t) pc]);
    }

    // ---- resizable with locked 1280 : 600 aspect ------------------------------------------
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
void JasonParkPitchAudioProcessorEditor::applyScaleToNotes()
{
    auto* keyP   = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramKey));
    auto* scaleP = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramScale));
    if (keyP == nullptr || scaleP == nullptr)
        return;

    const uint32_t mask = jpitch::scaleMask (keyP->getIndex(), scaleP->getIndex());
    for (int pc = 0; pc < kNumKeys; ++pc)
    {
        const juce::String id = juce::String (JasonParkPitchAudioProcessor::paramNotePrefix) + juce::String (pc);
        if (auto* np = processorRef.apvts.getParameter (id))
        {
            const bool on = ((mask >> pc) & 1u) != 0;
            np->beginChangeGesture();
            np->setValueNotifyingHost (on ? 1.0f : 0.0f);
            np->endChangeGesture();
        }
        if (keyToggles[(size_t) pc] != nullptr)
            keyToggles[(size_t) pc]->repaint();
    }
}

void JasonParkPitchAudioProcessorEditor::syncKeyScaleNotes()
{
    auto* keyP   = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramKey));
    auto* scaleP = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (JasonParkPitchAudioProcessor::paramScale));
    if (keyP == nullptr || scaleP == nullptr)
        return;

    const int k = keyP->getIndex(), s = scaleP->getIndex();
    if (k != lastKeyIdxCached || s != lastScaleIdxCached)
    {
        lastKeyIdxCached = k;
        lastScaleIdxCached = s;
        applyScaleToNotes();
    }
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

    // ---- KEY / SCALE changed (UI or automation) -> rewrite the note switches ----
    syncKeyScaleNotes();

    // ---- bypass jewel lamp + switch ----
    bool bypassed = lastBypassState;
    if (auto* v = processorRef.apvts.getRawParameterValue (JasonParkPitchAudioProcessor::paramBypass))
        bypassed = v->load() > 0.5f;
    if (bypassed != lastBypassState)
    {
        lastBypassState = bypassed;
        repaintDesign (kBypassLampX - 40.0f, kBypassLampY - 40.0f, 80.0f, 80.0f);
    }

    // ---- LOW-LATENCY LED ----
    bool lowLat = lastLowLatState;
    if (auto* v = processorRef.apvts.getRawParameterValue (JasonParkPitchAudioProcessor::paramLowLatency))
        lowLat = v->load() > 0.5f;
    if (lowLat != lastLowLatState)
    {
        lastLowLatState = lowLat;
        repaintDesign (kLowLatLedX - 28.0f, kLowLatLedY - 28.0f, 56.0f, 56.0f);
    }

    // ---- rotary switch rotation animation ----
    if (bypassSwitch != nullptr && bypassSwitch->tickAnimation (1.0f / 30.0f))
        bypassSwitch->repaint();
    if (lowLatencySwitch != nullptr && lowLatencySwitch->tickAnimation (1.0f / 30.0f))
        lowLatencySwitch->repaint();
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

    // ---- piano keyboard: white keys below, black keys overlapping on top (hit-test first)
    const float whiteW = (kKeyX1 - kKeyX0 - kWhiteGap * (float) (kNumWhite - 1)) / (float) kNumWhite;
    float whiteLeft[kNumWhite] {};
    for (int wi = 0; wi < kNumWhite; ++wi)
    {
        whiteLeft[wi] = kKeyX0 + (float) wi * (whiteW + kWhiteGap);
        auto& key = *keyToggles[(size_t) kWhitePC[wi]];
        placeRect (key, whiteLeft[wi], kKeyY0, whiteW, kKeyY1 - kKeyY0);
    }
    for (int bi = 0; bi < kNumBlack; ++bi)
    {
        const int wi = kBlackAfterWhite[bi];
        const float boundary = whiteLeft[wi] + whiteW + kWhiteGap * 0.5f;
        const float cx = boundary + kBlackOffset[bi] * whiteW;
        auto& key = *keyToggles[(size_t) kBlackPC[bi]];
        placeRect (key, cx - kBlackW * 0.5f, kKeyY0, kBlackW, kBlackH);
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
    drawLeftText (g, 110.0f, 124.0f, "DETECTED", sansBold (9.4f), kOledDim, 120.0f);
    drawLeftText (g, 108.0f, 168.0f, live ? noteNameFromMidi ((int) std::lround (detectedMidiCached)) : juce::String ("-"),
                  monoBold (50.0f), kOledAmber, 150.0f);
    if (live)
    {
        const int centsInt = (int) std::lround (centsCached);
        drawLeftText (g, 250.0f, 166.0f, (centsInt > 0 ? "+" : "") + juce::String (centsInt), monoBold (25.0f), kOledAmber, 90.0f);
        drawLeftText (g, 330.0f, 170.0f, juce::String::fromUTF8 ("\xc2\xa2"), sansBold (15.0f), kOledAmber, 30.0f);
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
        drawLeftText (g, kCentsBarX0, kCentsBarY + kCentsBarH + 10.5f, "-50", sansPlain (7.8f), kOledDim, 40.0f);
        drawCentredText (g, cxBar, kCentsBarY + kCentsBarH + 10.5f, "0", sansPlain (7.8f), kOledDim, 40.0f);
        drawRightText (g, kCentsBarX1 + 4.0f, kCentsBarY + kCentsBarH + 10.5f, "+50", sansPlain (7.8f), kOledDim, 40.0f);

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
    drawLeftText (g, 110.0f, 246.0f, "TARGET", sansBold (9.4f), kOledDim, 120.0f);
    drawLeftText (g, 108.0f, 267.0f, hasTargetCached ? noteNameFromMidi (targetMidiCached) : juce::String ("-"),
                  monoBold (23.0f), kOledGreen, 90.0f);
    {
        const juce::Rectangle<float> pill (196.0f, 254.0f, 78.0f, 18.0f);
        const bool inTune = live && std::fabs (outputCentsCached) < 5.0;
        juce::ColourGradient pg (inTune ? juce::Colour (0xff284a1e) : juce::Colour (0xff2a2a1c),
                                 0.0f, pill.getY(), inTune ? juce::Colour (0xff182e12) : juce::Colour (0xff1a1a12),
                                 0.0f, pill.getBottom(), false);
        g.setGradientFill (pg);
        g.fillRoundedRectangle (pill, 9.0f);
        g.setColour (kOledGreen.withAlpha (inTune ? 0.75f : 0.22f));
        g.drawRoundedRectangle (pill, 9.0f, 0.8f);
        paintLed (g, { pill.getX() + 12.0f, pill.getCentreY() }, 2.6f, kLedGreen, inTune);
        drawCentredText (g, pill.getCentreX() + 6.0f, pill.getCentreY() + 0.4f, "IN TUNE", sansBold (8.6f),
                         inTune ? kOledGreen : kOledDim.withAlpha (0.6f), 60.0f);
    }

    // ---- pitch trace panel ----
    {
        const juce::Rectangle<float> panel (kTraceX0, kTraceY0, kTraceX1 - kTraceX0, kTraceY1 - kTraceY0);
        juce::ColourGradient bg (juce::Colour (0xff10140d), 0.0f, panel.getY(), juce::Colour (0xff090c08), 0.0f, panel.getBottom(), false);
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
            if (cval == 50)  drawLeftText (g, kTraceX0 + 6.0f, gy, "+50", sansPlain (7.8f), kOledDim, 30.0f);
            if (cval == 0)   drawLeftText (g, kTraceX0 + 6.0f, gy, "0", sansPlain (7.8f), kOledDim, 30.0f);
            if (cval == -50) drawLeftText (g, kTraceX0 + 6.0f, gy, "-50", sansPlain (7.8f), kOledDim, 30.0f);
        }
        for (int k = 1; k < 8; ++k)
        {
            const float gx = plotX0 + (float) k * (plotX1 - plotX0) / 8.0f;
            g.setColour (juce::Colour (0xffaa8c50).withAlpha (0.14f));
            g.fillRect (gx - 0.3f, kTraceY0 + 8.0f, 0.6f, kTraceY1 - kTraceY0 - 16.0f);
        }
        drawLeftText (g, kTraceX0 + 30.0f, kTraceY0 + 12.0f, "PITCH TRACE", sansBold (8.8f), kOledDim, 100.0f);
        paintLed (g, { kTraceX1 - 74.0f, kTraceY0 + 12.0f }, 2.4f, kOledAmber, true);
        paintLed (g, { kTraceX1 - 34.0f, kTraceY0 + 12.0f }, 2.4f, kOledGreen, true);
        drawLeftText (g, kTraceX1 - 68.0f, kTraceY0 + 12.5f, "in", sansPlain (8.0f), kOledDim, 24.0f);
        drawLeftText (g, kTraceX1 - 28.0f, kTraceY0 + 12.5f, "out", sansPlain (8.0f), kOledDim, 28.0f);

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
    drawLeftText (g, rx, 124.0f, "TARGET NOTE", sansBold (9.4f), kOledDim, 120.0f);
    drawLeftText (g, rx - 2.0f, 168.0f, hasTargetCached ? noteNameFromMidi (targetMidiCached) : juce::String ("-"),
                  monoBold (40.0f), kOledGreen, 130.0f);

    {
        const float shiftCents = (float) (shiftCached * 100.0);
        const juce::String shiftStr = juce::String ("SHIFT  ") + (shiftCents > 0.05f ? "+" : "") + juce::String (shiftCents, 1) + juce::String::fromUTF8 (" \xc2\xa2");
        drawLeftText (g, rx, 201.0f, shiftStr, monoBold (13.2f), kOledAmber, 280.0f);

        const juce::String latStr = "LATENCY  " + juce::String (latencyMsCached, 1) + " ms / " + juce::String (latencySamplesCached);
        drawLeftText (g, rx, 222.0f, latStr, monoBold (13.2f), kOledAmber, 280.0f);

        const juce::String hzStr = live ? "DETECT " + juce::String (detectedHzCached, 1) + " Hz"
                                        : juce::String ("DETECT   ---   Hz");
        drawLeftText (g, rx, 243.0f, hzStr, monoBold (13.2f), kOledAmber, 280.0f);
    }

    // confidence bar
    {
        const juce::Rectangle<float> cb (rx + 44.0f, 258.0f, 226.0f, 9.0f);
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
        drawLeftText (g, rx, 262.5f, "CONF", sansBold (8.8f), kOledDim, 40.0f);
    }

    // VOICED lamp
    paintLed (g, { 1156.0f, 126.0f }, 3.4f, kLedGreen, voicedCached);
    drawRightText (g, 1146.0f, 126.5f, "VOICED", sansBold (8.8f), kOledDim, 60.0f);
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
