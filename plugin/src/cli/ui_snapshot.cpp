#include <memory>
// broken_ui_snapshot: render the editor headlessly to a PNG, or audit hit-target sizes.
//
//   broken_ui_snapshot <out.png> [scale] [width height]
//   (scale defaults to 1.0; width/height default to the editor's constructed size --
//   pass them to gate a render at, e.g., the resize-limit minimum: setSize() bypasses the
//   constrainer entirely, same as any direct setBounds() call, so this can render sizes a
//   user could never actually drag to.)
//
//   broken_ui_snapshot --text-audit
//   (2026-10-01) Constructs the editor at the 0.65x floor and at its default size and checks
//   every visible Label, TextButton and slider readout: the font must render at >= 9 pt on
//   screen (11 pt for the VT323 LCD readouts, whose capitals are smaller), the text must
//   fit its box (labels may squeeze to 70 %, readouts to 80 %, buttons not at all), and the
//   capitals must fit the box height. Exit code is the number of problems (0 = clean).
//
//   broken_ui_snapshot --slider-audit
//   Walks every juce::Slider in the main editor and in the pop-out source editor panel (hidden
//   ones included) and checks the house control behaviour: it is a zqsfx::ui::Dial, wants
//   keyboard focus, its double-click value is the parameter default and a real double-click
//   restores it, an arrow key moves it, and Shift+arrow moves a continuous one by about a
//   tenth of that. Exit code is the number of problems (0 = clean).
//
//   broken_ui_snapshot --hit-audit
//   Constructs the editor at the house 0.65x resize floor (BrokenEditor::designW/designH
//   * 0.65, exactly what the constrainer clamps to -- see PluginEditor.cpp), walks every
//   visible Button/ComboBox/Slider (and every HitPad -- see ui/HitPad.h) in the tree, and
//   prints any whose ON-SCREEN bounds (i.e. after the content scale transform, computed
//   via getLocalArea() so no real screen peer is needed) are under 22 px in width or
//   height (the house accessibility floor). Also audits the pop-out source
//   editor window's content (SourceEditorPanel: SampleEditor and, for the instrument,
//   OscEditor) at that window's own minimum size (SampleEditorWindow's setResizeLimits,
//   640x340) -- that window is NOT scaled by the main editor's transform, so its floor is
//   a plain 22 px on its own hardcoded pixel constants. Exit code is the number of
//   violations found across every section audited (0 = clean).
//
// The grime layer is seeded and nothing in the panel animates, so two renders of the same
// code are byte-identical. That makes this the regression gate for look-and-feel work:
// render before, change, render after, compare.
//
//   broken_ui_snapshot --focus-audit
//   Every focusable component in the main editor and the pop-out panel has the keyboard focus
//   ring on (or draws its own). Exit code is the number of problems.
//
//   broken_ui_snapshot --house-audit
//   The House first wave (AT-30): mark placement and size, the update notice, the About box and
//   what it shows, resting displays and the activity flag. Exit code is the number of problems.
//
// Every mode keeps the House update check off the network and out of the real settings folder
// (ZQSFX_UPDATE_URL=off, ZQSFX_UPDATE_SETTINGS_DIR=<temp>; see main()).

#include <juce_audio_formats/juce_audio_formats.h>
#include "plugin/PluginProcessor.h"
#include "plugin/PluginEditor.h"
#include "plugin/ui/HitPad.h"
#include "plugin/ui/BrokenLookAndFeel.h"
#include "plugin/ui/SourceEditorPanel.h"
#include "plugin/ui/PeakMeter.h"
#include "plugin/ui/TunerDisplay.h"
#include "plugin/ui/WaveformDisplay.h"
#include "plugin/ui/CurveEditor.h"
#include "plugin/ui/PresetBar.h"
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
constexpr int kMinHitPx = 22; // house accessibility floor

struct HitViolation
{
    juce::String label;
    int w = 0, h = 0;
};

// Best-effort human-readable name for a violation: accessible title first (most of these
// controls call setTitle explicitly), then the component name, then a button's own text,
// then its RTTI type as a last resort.
juce::String describeComponent (juce::Component& c)
{
    if (auto t = c.getTitle(); t.isNotEmpty()) return t;
    if (auto n = c.getName(); n.isNotEmpty()) return n;
    if (auto* b = dynamic_cast<juce::Button*> (&c))
        if (b->getButtonText().isNotEmpty())
            return b->getButtonText();
    return typeid (c).name();
}

// Walks `node`'s children (recursively). `root` is the coordinate frame violations are
// measured in -- the plugin editor itself for the main panel (so getLocalArea() folds in
// the content scale transform), or the pop-out panel itself for the unscaled window.
void collectHitViolations (juce::Component& root, juce::Component& node, std::vector<HitViolation>& out)
{
    for (int i = 0; i < node.getNumChildComponents(); ++i)
    {
        auto* child = node.getChildComponent (i);
        if (child == nullptr || ! child->isVisible())
            continue;

        // HitPad IS the accessible hit target by design (see ui/HitPad.h): check its own
        // bounds and do not descend into the smaller control it deliberately pads around.
        if (auto* pad = dynamic_cast<broken::ui::HitPad*> (child))
        {
            auto onScreen = root.getLocalArea (pad, pad->getLocalBounds());
            if (onScreen.getWidth() < kMinHitPx || onScreen.getHeight() < kMinHitPx)
                out.push_back ({ describeComponent (*pad), onScreen.getWidth(), onScreen.getHeight() });
            continue;
        }

        const bool isControl = dynamic_cast<juce::Button*> (child) != nullptr
                             || dynamic_cast<juce::ComboBox*> (child) != nullptr
                             || dynamic_cast<juce::Slider*> (child) != nullptr;
        if (isControl)
        {
            auto onScreen = root.getLocalArea (child, child->getLocalBounds());
            if (onScreen.getWidth() < kMinHitPx || onScreen.getHeight() < kMinHitPx)
                out.push_back ({ describeComponent (*child), onScreen.getWidth(), onScreen.getHeight() });
        }

        // Recurse regardless: containers (Block, the SOURCE/MANGLE/etc. panels, plain
        // Components like WaveformDisplay) hold further controls, and a Button/ComboBox/
        // Slider is not expected to itself parent another independently-clickable control,
        // but recursing costs nothing if it does.
        collectHitViolations (root, *child, out);
    }
}

int printViolations (const juce::String& section, const std::vector<HitViolation>& v)
{
    if (v.empty())
    {
        std::cout << "[hit-audit] " << section << ": 0 violations (all >= " << kMinHitPx << "px)\n";
        return 0;
    }
    std::cout << "[hit-audit] " << section << ": " << (int) v.size() << " violation(s) under "
              << kMinHitPx << "px:\n";
    for (auto& item : v)
        std::cout << "    " << item.label << "  " << item.w << "x" << item.h << " px\n";
    return (int) v.size();
}

// ---- --text-audit --------------------------------------------------------------------
struct TextProblem { juce::String what; };
struct TextStats { int checked = 0; float minPt = 1000.0f, minLcdPt = 1000.0f; };

void collectTextProblems (juce::Component& node, broken::ui::BrokenLookAndFeel& lnf,
                          std::vector<TextProblem>& out, TextStats& st)
{
    using LnF = broken::ui::BrokenLookAndFeel;
    for (int i = 0; i < node.getNumChildComponents(); ++i)
    {
        auto* child = node.getChildComponent (i);
        if (child == nullptr || ! child->isVisible()) continue;
        const float scale = LnF::screenScale (child);
        const juce::String where = describeComponent (*child);

        if (auto* l = dynamic_cast<juce::Label*> (child); l != nullptr && l->getText().isNotEmpty())
        {
            const bool readout = dynamic_cast<juce::Slider*> (l->getParentComponent()) != nullptr;
            juce::Font f = readout ? lnf.lcdFont (l, (float) l->getHeight() * 0.92f) : lnf.getLabelFont (*l);
            const auto area = readout ? l->getLocalBounds()
                                      : lnf.getLabelBorderSize (*l).subtractedFrom (l->getLocalBounds());
            const float minPt = readout ? LnF::minLcdScreenPt : LnF::minScreenPt;
            const float screenPt = f.getHeightInPoints() * scale;
            const float textW = juce::GlyphArrangement::getStringWidth (f, l->getText());
            const float squeeze = readout ? 0.8f : 0.7f;
            const float capH = f.getHeightInPoints() * (readout ? 0.56f : 0.70f);
            ++st.checked;
            (readout ? st.minLcdPt : st.minPt) = std::min (readout ? st.minLcdPt : st.minPt, screenPt);
            if (screenPt < minPt - 0.01f)
                out.push_back ({ "\"" + l->getText() + "\" (" + where + "): " + juce::String (screenPt, 2) + " pt on screen" });
            if (textW * squeeze > (float) area.getWidth() + 0.5f)
                out.push_back ({ "\"" + l->getText() + "\" (" + where + "): needs " + juce::String (textW * squeeze, 1)
                                 + " px squeezed, box " + juce::String (area.getWidth()) });
            if (capH > (float) l->getHeight() + 0.5f)
                out.push_back ({ "\"" + l->getText() + "\" (" + where + "): capitals " + juce::String (capH, 1)
                                 + " px in a " + juce::String (l->getHeight()) + " px box" });
        }
        else if (auto* b = dynamic_cast<juce::TextButton*> (child); b != nullptr && b->getButtonText().isNotEmpty())
        {
            const auto f = lnf.getTextButtonFont (*b, b->getHeight());
            const float screenPt = f.getHeightInPoints() * scale;
            const float textW = juce::GlyphArrangement::getStringWidth (f, b->getButtonText());
            ++st.checked;
            st.minPt = std::min (st.minPt, screenPt);
            if (screenPt < LnF::minScreenPt - 0.01f)
                out.push_back ({ "button \"" + b->getButtonText() + "\": " + juce::String (screenPt, 2) + " pt on screen" });
            if (textW > (float) (b->getWidth() - 4) + 0.5f) // drawText, no squeeze: it would ellipsise
                out.push_back ({ "button \"" + b->getButtonText() + "\": needs " + juce::String (textW, 1)
                                 + " px, has " + juce::String (b->getWidth() - 4) });
        }
        collectTextProblems (*child, lnf, out, st);
    }
}

int runTextAudit()
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto processorOwner = std::make_unique<broken::BrokenProcessor>();
    auto& processor = *processorOwner;
    int total = 0;
    const int defaultW = broken::BrokenEditor::defaultWidth();
    const struct { const char* name; int w; } sizes[] = {
        { "0.65x floor", juce::roundToInt (broken::BrokenEditor::designW * 0.65) },
        { "default", defaultW },
    };
    for (const auto& sz : sizes)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        const int h = juce::roundToInt ((double) sz.w * broken::BrokenEditor::designH / broken::BrokenEditor::designW);
        editor->setSize (sz.w, h);
        auto* lnf = dynamic_cast<broken::ui::BrokenLookAndFeel*> (&editor->getLookAndFeel());
        if (lnf == nullptr) { std::cerr << "editor has no BrokenLookAndFeel\n"; return -1; }
        std::vector<TextProblem> v;
        TextStats st;
        collectTextProblems (*editor, *lnf, v, st);
        std::cout << "[text-audit] " << sz.name << " " << sz.w << "x" << h << ": " << st.checked
                  << " texts, smallest " << juce::String (st.minPt, 2) << " pt (labels/buttons), "
                  << juce::String (st.minLcdPt, 2) << " pt (LCD readouts); " << (int) v.size() << " problem(s)\n";
        for (auto& p : v) std::cout << "    " << p.what << "\n";
        total += (int) v.size();
    }
    std::cout << "[text-audit] TOTAL: " << total << " problem(s)\n";
    return total;
}

// ---- --slider-audit ------------------------------------------------------------------
void collectSliders (juce::Component& node, std::vector<juce::Slider*>& out)
{
    for (int i = 0; i < node.getNumChildComponents(); ++i)
    {
        auto* child = node.getChildComponent (i);
        if (child == nullptr) continue;
        if (auto* s = dynamic_cast<juce::Slider*> (child))
            out.push_back (s);
        collectSliders (*child, out);
    }
}

// Puts every parameter on its own default. A slider has no public link to its parameter, so
// the audit builds each editor from this state: a slider's value then IS the default its
// double-click must restore.
void resetToDefaults (broken::BrokenProcessor& processor)
{
    for (auto* prm : processor.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
            r->setValueNotifyingHost (r->getDefaultValue());
}

int auditSliders (const juce::String& section, juce::Component& root)
{
    std::vector<juce::Slider*> sliders;
    collectSliders (root, sliders);

    std::vector<double> defaults;
    for (auto* s : sliders) defaults.push_back (s->getValue());

    std::vector<juce::String> problems;
    int exercised = 0, typedPercent = 0, typedUnits = 0, exampleShown = 0;
    const auto name = [] (juce::Slider& s) { return "'" + describeComponent (s) + "'"; };
    for (size_t i = 0; i < sliders.size(); ++i)
    {
        auto& s = *sliders[i];
        const double def = defaults[i];
        const double tol = 1.0e-4 * juce::jmax (1.0, std::abs (s.getMaximum()));

        auto* dial = dynamic_cast<zqsfx::ui::Dial*> (&s);
        if (dial == nullptr) problems.push_back (name (s) + " is not a zqsfx::ui::Dial");
        // Typing a value (House, zqsfx_ui 0.7): the Dial must know its parameter, or a typed
        // value reaches the host without a begin/end gesture and automation recording misses it.
        else if (! dial->valueEntry.hasParameter()) problems.push_back (name (s) + " cannot send a typed value to the host (no parameter)");
        if (! s.getWantsKeyboardFocus())                    problems.push_back (name (s) + " refuses keyboard focus");
        if (! s.isDoubleClickReturnEnabled())               { problems.push_back (name (s) + " has no double-click value"); continue; }
        if (std::abs (s.getDoubleClickReturnValue() - def) > tol)
            problems.push_back (name (s) + " double-click value " + juce::String (s.getDoubleClickReturnValue())
                                + " is not the default " + juce::String (def));
        // Typing a value reads the text back through slider.getValueFromText. A readout formatted
        // only in the editor (a 0..1 parameter shown as 0..100 %) would turn a typed "50" into the
        // wrong value, so typing each knob's own readout must give back the same position.
        for (double frac : { 0.2, 0.5, 0.8 })
        {
            const double v = s.proportionOfLengthToValue (frac);
            const auto text = s.getTextFromValue (v);
            const double back = s.getRange().clipValue (s.getValueFromText (text));
            // Typing exactly what the knob shows must land on a value that shows the same text
            // (a coarse readout may round, e.g. "0.1 Hz" for 0.12, so values are not compared).
            if (s.getTextFromValue (back) != text)
                problems.push_back (name (s) + ": typing its readout \"" + text + "\" gives " + juce::String (back)
                                    + ", not " + juce::String (v));
            if (text.containsIgnoreCase ("%")) ++typedPercent;
            if (text.containsIgnoreCase ("Hz") || text.containsIgnoreCase ("dB")) ++typedUnits;
            if (frac == 0.5 && (exampleShown < 4) && (text.contains ("%") || text.containsIgnoreCase ("Hz") || text.containsIgnoreCase ("dB")))
            {
                std::cout << "    typed readout " << name (s) << ": \"" << text << "\" -> " << back << " (was " << v << ")\n";
                ++exampleShown;
            }
        }

        if (! s.isEnabled()) continue; // a dimmed control ignores keys and clicks by design
        ++exercised;

        const double mid = s.getMinimum() + 0.4 * (s.getMaximum() - s.getMinimum());
        s.setValue (mid, juce::dontSendNotification);
        s.keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
        const double plainStep = s.getValue() - mid;
        if (! (plainStep > 0.0)) problems.push_back (name (s) + ": an arrow key did not move it");
        // Shift+arrow is the Dial's fine step: a plain slider does not handle it at all. A slider
        // quantised to an interval snaps a tenth of a step back, so only a continuous one moves.
        s.setValue (mid, juce::dontSendNotification);
        if (! s.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0)))
            problems.push_back (name (s) + ": Shift+arrow is not handled");
        if (juce::approximatelyEqual (s.getInterval(), 0.0))
        {
            const double fineStep = s.getValue() - mid;
            if (! (fineStep > 0.05 * plainStep && fineStep < 0.2 * plainStep))
                problems.push_back (name (s) + ": Shift+arrow is not about a tenth of the arrow step");
        }
        s.setValue (mid, juce::dontSendNotification);
        const auto now = juce::Time::getCurrentTime();
        s.mouseDoubleClick (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), juce::Point<float>(),
                                              juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &s, &s, now,
                                              juce::Point<float>(), now, 2, false));
        if (std::abs (s.getValue() - def) > tol) problems.push_back (name (s) + ": a double-click did not restore the default");
    }

    if (section == "main editor" && (typedPercent == 0 || typedUnits == 0))
        problems.push_back ("the typed-readout check covered no % knob or no Hz/dB knob: it would not catch a units mix-up");
    std::cout << "    typed-readout round trips: " << typedPercent << " in %, " << typedUnits << " in Hz or dB\n";
    std::cout << "[slider-audit] " << section << ": " << sliders.size() << " sliders (" << exercised
              << " enabled, keys and double-click exercised), " << (int) problems.size() << " problem(s)\n";
    for (auto& p : problems) std::cout << "    " << p << "\n";
    return (int) problems.size();
}

int runSliderAudit()
{
    juce::ScopedJuceInitialiser_GUI gui;
    int total = 0;

    {
        auto processorOwner = std::make_unique<broken::BrokenProcessor>(); // heap: too big for a thread stack
        resetToDefaults (*processorOwner);
        std::unique_ptr<juce::AudioProcessorEditor> editor (processorOwner->createEditor());
        if (editor == nullptr) { std::cerr << "createEditor returned null\n"; return -1; }
        total += auditSliders ("main editor", *editor);
    }
    {
        auto processorOwner = std::make_unique<broken::BrokenProcessor>();
        resetToDefaults (*processorOwner);
        broken::ui::SourceEditorPanel panel (*processorOwner);
        panel.setSize (640, 340);
        total += auditSliders ("pop-out window (Sample/Cycle/Tape view)", panel);
#if !BROKEN_FX
        if (auto* p = processorOwner->apvts.getParameter ("source.mode"))
            p->setValueNotifyingHost (p->convertTo0to1 (2.0f)); // Osc: swaps OscEditor in
        panel.show();
        panel.resized();
        total += auditSliders ("pop-out window (Osc view)", panel);
#endif
    }
    std::cout << "[slider-audit] TOTAL: " << total << " problem(s)\n";
    return total;
}

// ---- --focus-audit -------------------------------------------------------------------
// Every focusable control must show the house keyboard focus ring: JUCE draws it only for a
// component that called setHasFocusOutline (true), which zqsfx::ui::enableFocusRings does for
// the whole editor. A component that draws its own focus carries ownFocusRingProperty.
void collectFocusProblems (juce::Component& node, std::vector<juce::String>& problems, int& focusable)
{
    for (int i = 0; i < node.getNumChildComponents(); ++i)
    {
        auto* child = node.getChildComponent (i);
        if (child == nullptr) continue;
        if (child->getWantsKeyboardFocus())
        {
            ++focusable;
            if (! child->hasFocusOutline() && ! child->getProperties().contains (zqsfx::ui::ownFocusRingProperty))
                problems.push_back ("'" + describeComponent (*child) + "' takes keyboard focus but has no focus ring");
        }
        collectFocusProblems (*child, problems, focusable);
    }
}

int auditFocus (const juce::String& section, juce::Component& root)
{
    std::vector<juce::String> problems;
    int focusable = 0;
    collectFocusProblems (root, problems, focusable);
    if (focusable == 0) problems.push_back ("no focusable control found (the walk is broken)");
    std::cout << "[focus-audit] " << section << ": " << focusable << " focusable controls, "
              << (int) problems.size() << " problem(s)\n";
    for (auto& p : problems) std::cout << "    " << p << "\n";
    return (int) problems.size();
}

int runFocusAudit()
{
    juce::ScopedJuceInitialiser_GUI gui;
    int total = 0;
    {
        auto processorOwner = std::make_unique<broken::BrokenProcessor>(); // heap: too big for a thread stack
        std::unique_ptr<juce::AudioProcessorEditor> editor (processorOwner->createEditor());
        if (editor == nullptr) { std::cerr << "createEditor returned null\n"; return -1; }
        total += auditFocus ("main editor", *editor);
    }
    {
        auto processorOwner = std::make_unique<broken::BrokenProcessor>();
        broken::ui::SourceEditorPanel panel (*processorOwner);
        panel.setSize (640, 340);
        total += auditFocus ("pop-out window (Sample/Cycle/Tape view)", panel);
#if !BROKEN_FX
        if (auto* p = processorOwner->apvts.getParameter ("source.mode"))
            p->setValueNotifyingHost (p->convertTo0to1 (2.0f)); // Osc: swaps OscEditor in
        panel.show();
        panel.resized();
        total += auditFocus ("pop-out window (Osc view)", panel);
#endif
    }
    std::cout << "[focus-audit] TOTAL: " << total << " problem(s)\n";
    return total;
}

int runHitAudit()
{
    juce::ScopedJuceInitialiser_GUI gui;
    int totalViolations = 0;

    auto processorOwner = std::make_unique<broken::BrokenProcessor>(); // heap: ~650 KB, too big for a 1 MB thread stack
    auto& processor = *processorOwner;

    // ---- main scaled editor, at the 0.65x resize floor -----------------------------
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        if (editor == nullptr)
        {
            std::cerr << "createEditor returned null\n";
            return -1;
        }
        const int floorW = juce::roundToInt (broken::BrokenEditor::designW * 0.65);
        const int floorH = juce::roundToInt (broken::BrokenEditor::designH * 0.65);
        editor->setSize (floorW, floorH); // bypasses the constrainer, same as any setBounds()

        std::cout << "[hit-audit] main editor at 0.65x floor: " << floorW << "x" << floorH
                  << " (design " << broken::BrokenEditor::designW << "x"
                  << broken::BrokenEditor::designH << ")\n";

        std::vector<HitViolation> v;
        collectHitViolations (*editor, *editor, v);
        totalViolations += printViolations ("main editor (default / Sample source)", v);

#if !BROKEN_FX
        // MangleView's oscWaveCombo/oscModeCombo (SOURCE column) and noiseAmpKnob/
        // noisePhaseKnob only setVisible(true) in Osc/Noise source mode (MangleView.h
        // timerCallback()); the default Sample-mode pass above never walks them at all,
        // hidden components being skipped entirely, so audit again with the source
        // switched to Osc. BROKEN_FX forces the source to Input permanently and hides
        // sourceMode, so this mode switch is instrument-only.
        if (auto* p = processor.apvts.getParameter ("source.mode"))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (2.0f)); // Osc
            p->endChangeGesture();
        }
        // MangleView's visibility swap happens on its own 10Hz Timer, not on parameter
        // change notification. This target builds with JUCE_MODAL_LOOPS_PERMITTED=0 (see
        // CMakeLists.txt), so runDispatchLoopUntil() isn't available -- sleep past the
        // 100ms timer period (real wall-clock time, no message loop needed) and then
        // process whatever timers are now due directly, which IS safe without one.
        juce::Thread::sleep (150);
        juce::Timer::callPendingTimersSynchronously();

        std::vector<HitViolation> vOsc;
        collectHitViolations (*editor, *editor, vOsc);
        totalViolations += printViolations ("main editor (Osc source)", vOsc);
#endif
    }

    // ---- pop-out source editor window content, at its own minimum size ------------
    // SampleEditorWindow (MangleView.h) sets setResizeLimits(640, 340, ...) and applies
    // NO scale transform to its content, unlike the main editor -- its controls are laid
    // out in real, hardcoded screen pixels at every window size, so the floor here is a
    // plain 22px against those pixel constants, not a design-coordinate conversion.
    //
    // A FRESH processor, deliberately: the main-editor pass above (instrument only) left
    // source.mode on Osc so it could reach MangleView's mode-gated combos, and reusing
    // that same processor here would silently default this panel into OscEditor's view
    // too instead of SampleEditor's -- caught by hand-verifying the "before" vs "after"
    // pop-out counts didn't match what SampleEditor.h's code implied they should.
    {
        auto sampleProcessorOwner = std::make_unique<broken::BrokenProcessor>(); // heap: ~650 KB, too big for a 1 MB thread stack
        auto& sampleProcessor = *sampleProcessorOwner;
        broken::ui::SourceEditorPanel panel (sampleProcessor);
        panel.setSize (640, 340);

        std::vector<HitViolation> v;
        collectHitViolations (panel, panel, v);
        totalViolations += printViolations ("pop-out window (Sample/Cycle/Tape view)", v);

#if !BROKEN_FX
        // Osc mode swaps in OscEditor instead of SampleEditor (see SourceEditorPanel.h);
        // BROKEN_FX forces isSampleish permanently true there, so this branch is
        // instrument-only -- Broken FX never shows OscEditor in the pop-out.
        if (auto* p = sampleProcessor.apvts.getParameter ("source.mode"))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (2.0f)); // Osc
            p->endChangeGesture();
        }
        panel.show(); // forces immediate re-evaluation instead of waiting on its 8Hz timer
        panel.resized();

        std::vector<HitViolation> v2;
        collectHitViolations (panel, panel, v2);
        totalViolations += printViolations ("pop-out window (Osc view)", v2);
#endif
    }

    std::cout << "[hit-audit] TOTAL: " << totalViolations << " violation(s)\n";
    return totalViolations;
}
} // namespace


// ---- --house-audit -------------------------------------------------------------------
// The House first wave (zqsfx_ui 0.7, AT-30): the ZQ SFX mark sits right of the preset bar in
// the header and is >= 24 px on screen at the 0.65x floor; the editor owns an UpdateNotice;
// the mark opens the House AboutBox with this product's id, version, delay and credits, and
// Escape closes it; every live-sound display rests (hidden or silent) and every settings
// display keeps drawing; the processor's ActivityFlag counts loud blocks, input included,
// and not silent ones. Exit code = number of problems.
template <typename T>
void collectOfType (juce::Component& node, std::vector<T*>& out)
{
    for (int i = 0; i < node.getNumChildComponents(); ++i)
        if (auto* child = node.getChildComponent (i))
        {
            if (auto* t = dynamic_cast<T*> (child))
                out.push_back (t);
            collectOfType (*child, out);
        }
}

static int runHouseAudit()
{
    juce::ScopedJuceInitialiser_GUI gui;
    std::vector<juce::String> problems;
    const auto expect = [&problems] (bool ok, const juce::String& what)
    {
        std::cout << "  " << (ok ? "ok    " : "FAIL  ") << what << "\n";
        if (! ok) problems.push_back (what);
    };
#if BROKEN_FX
    const juce::String product = "Broken FX", id = "brokenfx";
#else
    const juce::String product = "Broken", id = "broken";
#endif

    auto processorOwner = std::make_unique<broken::BrokenProcessor>();
    auto& processor = *processorOwner;
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    // --- activity flag: silence is not counted, a loud input is, and so is loud output
    {
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        const auto before = processor.activity.loudBlockCount();
        for (int b = 0; b < 8; ++b) { buf.clear(); processor.processBlock (buf, midi); }
        const auto afterSilence = processor.activity.loudBlockCount();
        juce::Random rng (7);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
                buf.setSample (ch, i, (rng.nextFloat() * 2.0f - 1.0f) * 0.25f);
        processor.processBlock (buf, midi);
        const auto afterLoud = processor.activity.loudBlockCount();
        std::cout << "  activity: " << before << " -> " << afterSilence << " after 8 silent blocks -> "
                  << afterLoud << " after one loud input block\n";
        expect (afterSilence == before, "8 silent blocks leave the activity flag alone");
        expect (afterLoud > afterSilence, "a loud input block counts as activity");
    }

    processor.noteOutputPeak (0.9f); // a loud moment long before the window opens
    std::unique_ptr<juce::AudioProcessorEditor> editorOwner (processor.createEditor());
    auto* editor = dynamic_cast<broken::BrokenEditor*> (editorOwner.get());
    if (editor == nullptr) { std::cerr << "createEditor did not return a BrokenEditor\n"; return 1; }
    {
        std::vector<broken::ui::PeakMeter*> m;
        collectOfType (*editor, m);
        if (! m.empty())
        {
            m[0]->tickForTesting();
            expect (m[0]->getShownPeak() < 0.001f, "a newly opened window does not flash a peak from before it opened");
        }
    }
    const int floorW = juce::roundToInt (broken::BrokenEditor::designW * 0.65);
    editor->setSize (floorW, juce::roundToInt ((double) floorW * broken::BrokenEditor::designH / broken::BrokenEditor::designW));

    // --- header: the mark is right of the preset bar, inside the header, >= 24 px at the floor
    auto& logo = editor->getLogo();
    std::vector<broken::ui::PresetBar*> bars;
    collectOfType (*editor, bars);
    const auto logoOnScreen = editor->getLocalArea (&logo, logo.getLocalBounds());
    expect (logo.isVisible() && logo.getParentComponent() != nullptr, "the ZQ SFX mark is in the editor");
    expect (logoOnScreen.getHeight() >= 24, "the mark is >= 24 px tall at the 0.65x floor (is "
                                            + juce::String (logoOnScreen.getHeight()) + ")");
    expect (bars.size() == 1 && editor->getLocalArea (bars[0], bars[0]->getLocalBounds()).getRight() < logoOnScreen.getX(),
            "the mark sits right of the preset bar");
    expect (logo.getTitle() == "About " + product, "the mark's accessible title is \"About " + product + "\"");
    expect (editor->getUpdateNotice() != nullptr, "the editor owns an UpdateNotice on the mark");

    // --- typing values in the units a knob shows (ReadoutParse.h): one % knob, one kHz knob
    {
        std::vector<zqsfx::ui::Dial*> dials;
        collectOfType (*editor, dials);
        const auto find = [&dials] (const juce::String& title) -> zqsfx::ui::Dial*
        {
            for (auto* d : dials) if (d->getTitle() == title) return d;
            return nullptr;
        };
        const auto typed = [] (zqsfx::ui::Dial& d, const char* text) { return d.getRange().clipValue (d.getValueFromText (text)); };
        const auto near = [] (double a, double b) { return std::abs (a - b) < 1.0e-6 * juce::jmax (1.0, std::abs (b)); };
        if (auto* morph = find ("MORPH"))
        {
            expect (near (typed (*morph, "50"), 0.5) && near (typed (*morph, "50 %"), 0.5) && near (typed (*morph, "12.5%"), 0.125),
                    "typing \"50\", \"50 %\" or \"12.5%\" into MORPH (shown in %) sets 0.5 / 0.5 / 0.125");
        }
        else expect (false, "MORPH knob found");
        if (auto* rate = find ("RATE"))
        {
            std::cout << "  RATE: \"19.6\" -> " << typed (*rate, "19.6") << ", \"19.6 kHz\" -> " << typed (*rate, "19.6 kHz")
                      << ", \"12000\" -> " << typed (*rate, "12000") << ", \"12000 Hz\" -> " << typed (*rate, "12000 Hz") << "\n";
            expect (near (typed (*rate, "19.6"), 19600.0) && near (typed (*rate, "19.6 kHz"), 19600.0)
                        && near (typed (*rate, "12000"), 12000.0) && near (typed (*rate, "12000 Hz"), 12000.0),
                    "typing \"19.6\", \"19.6 kHz\", \"12000\" or \"12000 Hz\" into RATE (shown in kHz) lands on the right Hz");
            const double before = rate->getValue();
            expect (near (typed (*rate, "loud"), before), "text with no number leaves RATE where it was");
            // AT-127: a decimal comma reads as a decimal point; AT-124: typed nan/inf keep the value
            expect (near (typed (*rate, "19,6 kHz"), 19600.0) && near (typed (*rate, "22,05"), 22050.0),
                    "AT-127: typing \"19,6 kHz\" or \"22,05\" into RATE lands on 19600 / 22050 Hz");
            // "nan" and "inf" hold no digit, so the parser already skips them; "1e999" is a
            // number that overflows to inf and is what the finite guard in ReadoutParse.h stops
            expect (near (typed (*rate, "nan"), before) && near (typed (*rate, "inf kHz"), before)
                        && near (typed (*rate, "1e999"), before) && near (typed (*rate, "-1e999 kHz"), before),
                    "AT-124: typing \"nan\", \"inf kHz\", \"1e999\" or \"-1e999 kHz\" leaves RATE where it was");
        }
        else expect (false, "RATE knob found");
        if (auto* morph = find ("MORPH"))
            expect (near (typed (*morph, "12,5 %"), 0.125), "AT-127: typing \"12,5 %\" into MORPH sets 0.125");
    }

    // --- AT-128: every button has a spoken name with a word in it, not a bare symbol
    {
        std::vector<juce::Button*> buttons;
        collectOfType (*editor, buttons);
        int bare = 0;
        for (auto* b : buttons)
        {
            const auto name = b->getTitle().isNotEmpty() ? b->getTitle() : b->getButtonText();
            if (! name.containsAnyOf ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"))
            {
                std::cout << "  button with no spoken name: \"" << name << "\" (" << b->getName() << ")\n";
                ++bare;
            }
        }
        expect (! buttons.empty() && bare == 0, "AT-128: all " + juce::String ((int) buttons.size())
                                                    + " buttons have a spoken name (" + juce::String (bare) + " bare)");
    }

    // --- AT-126: a file Broken cannot read says so on the waveform and keeps the old sample
    {
        std::vector<broken::ui::WaveformDisplay*> waves;
        collectOfType (*editor, waves);
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getNonexistentChildFile ("broken-at126-", "", false);
        dir.createDirectory();
        const auto good = dir.getChildFile ("good.wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (good.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), 48000.0, 1, 16, {}, 0));
            if (w != nullptr)
            {
                os.release();
                juce::AudioBuffer<float> b (1, 4800);
                for (int i = 0; i < 4800; ++i) b.setSample (0, i, 0.5f * std::sin (0.05f * (float) i));
                w->writeFromAudioSampleBuffer (b, 0, 4800);
            }
        }
        const auto bad = dir.getChildFile ("not-audio.wav");
        bad.replaceWithText ("this is not a wave file");
        if (! waves.empty())
        {
            auto& wd = *waves[0];
            const bool goodOk = wd.loadFile (good);
            const bool goodQuiet = wd.getLoadError().isEmpty();
            const auto nameBefore = processor.getSampleName();
            const bool badOk = wd.loadFile (bad);
            std::cout << "  bad drop: \"" << wd.getLoadError() << "\"; sample still \"" << processor.getSampleName() << "\"\n";
            expect (goodOk && goodQuiet, "AT-126: a good WAV loads with no error shown");
            expect (! badOk && wd.getLoadError().startsWith ("CAN'T LOAD not-audio.wav")
                        && wd.getTitle() == wd.getLoadError(),
                    "AT-126: a file Broken cannot read shows why on the waveform (and as its spoken title)");
            expect (processor.getSampleName() == nameBefore && nameBefore.isNotEmpty(),
                    "AT-126: the sample loaded before stays loaded");
        }
        else expect (false, "AT-126: waveform display found");
        dir.deleteRecursively();
    }

    // --- About info
    const auto info = editor->makeAboutInfo();
    expect (info.productName == product, "About: product name " + info.productName);
    expect (info.productId == id, "About: update id \"" + info.productId + "\"");
    expect (info.version == BROKEN_VERSION && info.version != "dev", "About: version " + info.version);
    expect (info.processor == &processor, "About: reads the delay from this processor");
    expect (info.credits.joinIntoString (" ").contains ("KnobGallery")
                && info.credits.joinIntoString (" ").contains ("SIL OFL"), "About: knob and font credits");
    const auto delay = zqsfx::ui::AboutBox::delayText (processor.getLatencySamples(), processor.getSampleRate());
    std::cout << "  About delay row: " << delay << "\n";
#if BROKEN_FX
    expect (delay == "Delay: 2399 samples (50.0 ms at 48 kHz)", "About: Broken FX shows its 2399-sample delay at 48 kHz");
#else
    expect (delay == "Delay: none", "About: the instrument shows no delay");
#endif

    // --- the mark opens the House box on the editor; Escape closes it
    const auto findBox = [editor]() -> zqsfx::ui::AboutBox*
    {
        for (auto* c : editor->getChildren())
            if (auto* b = dynamic_cast<zqsfx::ui::AboutBox*> (c)) return b;
        return nullptr;
    };
    expect (findBox() == nullptr, "no About box before the mark is clicked");
    if (logo.onClick) logo.onClick();
    auto* box = findBox();
    expect (box != nullptr && box->isVisible(), "clicking the mark opens the House About box");
    if (box != nullptr)
    {
        expect (box->getBounds() == editor->getLocalBounds(), "the box covers the whole window");
        expect (! editor->isPanelAccessible(),
                "AT-128: while the About box is open, a screen reader cannot reach the panel behind it");
        box->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        expect (findBox() == nullptr, "Escape closes it");
        expect (editor->isPanelAccessible(), "AT-128: closing the About box gives the panel back to the screen reader");
    }

    // --- resting displays: headless = not showing, so after one RestClock tick (4 Hz) every
    // display rests. Live-sound ones stop; settings ones only stop polling.
    std::vector<broken::ui::PeakMeter*> meters;     collectOfType (*editor, meters);
    std::vector<broken::ui::TunerDisplay*> tuners;  collectOfType (*editor, tuners);
    std::vector<broken::ui::WaveformDisplay*> waves; collectOfType (*editor, waves);
    std::vector<broken::ui::CurveEditor*> curves;   collectOfType (*editor, curves);
    juce::Thread::sleep (300);
    juce::Timer::callPendingTimersSynchronously();
    int awake = 0;
    for (auto* m : meters) awake += m->isResting() ? 0 : 1;
    for (auto* t : tuners) awake += t->isResting() ? 0 : 1;
    for (auto* w : waves)  awake += w->isResting() ? 0 : 1;
    for (auto* c : curves) awake += c->isResting() ? 0 : 1;
    std::cout << "  displays: " << meters.size() << " meter(s), " << tuners.size() << " tuner(s), "
              << waves.size() << " waveform(s), " << curves.size() << " curve editor(s); awake while hidden: " << awake << "\n";
    expect (! meters.empty() && ! tuners.empty() && ! waves.empty(), "the editor has its meter, tuners and waveform display");
    expect (awake == 0, "every display rests while the window is hidden");
    int pollingHidden = 0;
    for (auto* w : waves)  pollingHidden += w->isPollingForTesting() ? 1 : 0;
    for (auto* c : curves) pollingHidden += c->isPollingForTesting() ? 1 : 0;
    for (auto* t : tuners) pollingHidden += t->isPollingForTesting() ? 1 : 0;
    expect (pollingHidden == 0, "hidden: the waveform, curve editor and tuners stop their update timers");

    // Shown again: settings displays wake and keep drawing in silence; live-sound displays stay
    // resting in silence and wake at the first loud block. (RestClock test hooks: this tool is
    // built with ZQSFX_UI_TESTING=1.)
    {
        double fakeNow = 1000.0;
        const auto clock = [&fakeNow] { return fakeNow; };
        for (auto* m : meters) { m->restClockForTesting().setClockForTesting (clock); m->restClockForTesting().setShowingForTesting (true); }
        for (auto* t : tuners) { t->restClockForTesting().setClockForTesting (clock); t->restClockForTesting().setShowingForTesting (true); }
        for (auto* w : waves)  { w->restClockForTesting().setClockForTesting (clock); w->restClockForTesting().setShowingForTesting (true); }
        for (auto* c : curves) { c->restClockForTesting().setClockForTesting (clock); c->restClockForTesting().setShowingForTesting (true); }
        const auto pollAll = [&]
        {
            for (auto* m : meters) m->restClockForTesting().poll();
            for (auto* t : tuners) t->restClockForTesting().poll();
            for (auto* w : waves)  w->restClockForTesting().poll();
            for (auto* c : curves) c->restClockForTesting().poll();
        };
        const auto countResting = [] (auto& v) { int r = 0; for (auto* d : v) r += d->isResting() ? 1 : 0; return r; };
        pollAll();                      // shown, just now loud (fresh clock): everything awake
        expect (countResting (waves) + countResting (curves) == 0, "shown again: the waveform and curve editor wake");
        fakeNow += 3.0;                 // 3 s of silence, still on screen
        pollAll();
        expect (countResting (waves) + countResting (curves) == 0, "on screen and silent: settings displays keep drawing");
        int polling = 0;
        for (auto* w : waves)  polling += w->isPollingForTesting() ? 1 : 0;
        for (auto* c : curves) polling += c->isPollingForTesting() ? 1 : 0;
        expect (polling == (int) (waves.size() + curves.size()), "on screen and silent: their update timers run again");
        expect (countResting (meters) == (int) meters.size() && countResting (tuners) == (int) tuners.size(),
                "on screen and silent for 3 s: the meter and tuners rest");
        juce::AudioBuffer<float> loud (2, 512);
        loud.clear();
        loud.setSample (0, 10, 0.5f);
        juce::MidiBuffer none;
        processor.processBlock (loud, none);
        pollAll();
        expect (countResting (meters) == 0 && countResting (tuners) == 0, "the first loud block wakes the meter and tuners");

        // A 10 ms one-shot after silence, while the meter rests: the meter only notices up to
        // 250 ms later (RestClock's 4 Hz), so it must show the held peak, not a decayed one.
        processor.takeOutputPeak();
        // silence until the chain's own tail (delay, resonator, FX's 2399-sample delay) is below -80 dBFS
        int tailBlocks = 0;
        for (int quiet = 0; quiet < 8 && tailBlocks < 4000; ++tailBlocks)
        {
            loud.clear();
            processor.processBlock (loud, none);
            quiet = loud.getMagnitude (0, 0, 512) < 1.0e-4f ? quiet + 1 : 0;
        }
        std::cout << "  tail after the click died away in " << tailBlocks << " blocks\n";
        pollAll();       // the RestClock sees the tail's loud blocks as "just now"
        fakeNow += 3.0;  // then 3 s of silence
        pollAll();
        expect (countResting (meters) == (int) meters.size(), "silent again: the meter rests");
        if (auto* src = processor.apvts.getParameter ("source.mode"))
            src->setValueNotifyingHost (src->convertTo0to1 (4.0f)); // Input: the burst plays through the chain
        float outMax = 0.0f;
        for (int b = 0; b < 30; ++b) // the burst, then ~310 ms of silence (Broken FX's 2399-sample delay included)
        {
            loud.clear();
            if (b == 0)
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 480; ++i) // 10 ms at 48 kHz
                        loud.setSample (ch, i, 0.9f * std::sin (0.13f * (float) i));
            processor.processBlock (loud, none);
            outMax = std::max (outMax, loud.getMagnitude (0, 0, 512));
        }
        fakeNow += 0.25; // the RestClock's next look
        pollAll();
        const float shownDb = meters.empty() ? -100.0f : juce::Decibels::gainToDecibels (meters[0]->getShownPeak(), -100.0f);
        const float outDb = juce::Decibels::gainToDecibels (outMax, -100.0f);
        std::cout << "  10 ms burst after silence: output peak " << outDb << " dB, meter shows " << shownDb << " dB on waking\n";
        expect (outDb > -20.0f, "the burst reaches the output (> -20 dBFS)");
        expect (! meters.empty() && ! meters[0]->isResting() && std::abs (shownDb - outDb) < 0.5f,
                "the meter wakes showing the burst's true peak (within 0.5 dB)");

        // Hidden for a while: a burst long ago must NOT flash when the window is shown again.
        if (! meters.empty())
        {
            auto& rc = meters[0]->restClockForTesting();
            rc.setShowingForTesting (false);
            rc.poll();                                   // hidden: rests
            for (int b = 0; b < 30; ++b)                 // a loud burst while hidden
            {
                loud.clear();
                if (b == 0)
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 480; ++i)
                            loud.setSample (ch, i, 0.9f * std::sin (0.13f * (float) i));
                processor.processBlock (loud, none);
            }
            // Resting must keep the 4 Hz drain timer running; then three of its ticks (~0.75 s).
            // (Ticks are driven directly: this console tool has no message loop to fire timers.)
            expect (meters[0]->isResting() && meters[0]->isPollingForTesting(), "a resting meter keeps its 4 Hz drain running");
            for (int tick = 0; tick < 3; ++tick)
                meters[0]->tickForTesting();
            rc.setShowingForTesting (true);
            fakeNow += 0.25;
            rc.poll();                                   // shown again (the burst counts as recent sound)
            const float staleDb = juce::Decibels::gainToDecibels (meters[0]->getShownPeak(), -100.0f);
            std::cout << "  burst three drain ticks before the window reopened: meter shows " << staleDb << " dB on waking\n";
            expect (staleDb < -60.0f, "a burst from before the last quarter-second does not flash when the window reopens");
        }
    }

    std::cout << "[house-audit] " << product << ": " << (int) problems.size() << " problem(s)\n";
    return (int) problems.size();
}

int main (int argc, char** argv)
{
    // Keep the House update check off the network and out of the user's real settings folder:
    // every mode below builds an editor, and the editor's UpdateNotice would otherwise fetch the
    // Hub's version file and stamp "checked today" for every ZQ SFX product on this Mac.
    // A caller's own values win (pluginval/ctest may set them). Must run before any editor exists.
    const auto setDefaultEnv = [] (const char* name, const char* value)
    {
        if (std::getenv (name) != nullptr)
            return;
       #if JUCE_WINDOWS
        _putenv_s (name, value);
       #else
        setenv (name, value, 0);
       #endif
    };
    setDefaultEnv ("ZQSFX_UPDATE_URL", "off");
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("broken-ui-snapshot-updates");
        dir.createDirectory();
        setDefaultEnv ("ZQSFX_UPDATE_SETTINGS_DIR", dir.getFullPathName().toRawUTF8());
    }

    if (argc < 2)
    {
        std::cerr << "usage: broken_ui_snapshot <out.png> [scale] [width height]\n"
                     "       broken_ui_snapshot --hit-audit\n"
                     "       broken_ui_snapshot --text-audit\n"
                     "       broken_ui_snapshot --slider-audit\n"
                     "       broken_ui_snapshot --focus-audit\n"
                     "       broken_ui_snapshot --house-audit\n";
        return 2;
    }

    if (juce::String (argv[1]) == "--text-audit")
    {
        const int problems = runTextAudit();
        return problems < 0 ? 1 : problems;
    }

    if (juce::String (argv[1]) == "--slider-audit")
    {
        const int problems = runSliderAudit();
        return problems < 0 ? 1 : problems;
    }

    if (juce::String (argv[1]) == "--focus-audit")
    {
        const int problems = runFocusAudit();
        return problems < 0 ? 1 : problems;
    }

    if (juce::String (argv[1]) == "--about-png" && argc > 2)
    {
        // Renders the editor with the House About box open, at the default size and the 0.65x
        // floor: <prefix>-default.png and <prefix>-floor.png. For looking at, not a gate.
        juce::ScopedJuceInitialiser_GUI gui;
        auto processorOwner = std::make_unique<broken::BrokenProcessor>();
        processorOwner->setPlayConfigDetails (2, 2, 48000.0, 512);
        processorOwner->prepareToPlay (48000.0, 512);
        int failures = 0;
        for (auto [label, w] : { std::pair<const char*, int> { "default", broken::BrokenEditor::defaultWidth() },
                                 std::pair<const char*, int> { "floor", juce::roundToInt (broken::BrokenEditor::designW * 0.65) } })
        {
            std::unique_ptr<juce::AudioProcessorEditor> owner (processorOwner->createEditor());
            auto* ed = dynamic_cast<broken::BrokenEditor*> (owner.get());
            ed->setSize (w, juce::roundToInt ((double) w * broken::BrokenEditor::designH / broken::BrokenEditor::designW));
            ed->showAboutBox();
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[2]) + "-" + label + ".png");
            file.deleteFile();
            juce::FileOutputStream os (file);
            juce::PNGImageFormat png;
            if (! (os.openedOk() && png.writeImageToStream (img, os))) ++failures;
            else std::cout << "wrote " << file.getFullPathName() << "\n";
        }
        return failures;
    }

    if (juce::String (argv[1]) == "--house-audit")
        return juce::jmin (runHouseAudit(), 125);

    if (juce::String (argv[1]) == "--hit-audit")
    {
        const int violations = runHitAudit();
        return violations < 0 ? 1 : violations; // exit code doubles as the violation count
    }

    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]));
    const float scale = argc > 2 ? juce::String (argv[2]).getFloatValue() : 1.0f;

    auto processorOwner = std::make_unique<broken::BrokenProcessor>(); // heap: ~650 KB, too big for a 1 MB thread stack
    auto& processor = *processorOwner;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    if (editor == nullptr)
    {
        std::cerr << "createEditor returned null\n";
        return 1;
    }

    if (argc > 4)
    {
        const int width  = juce::String (argv[3]).getIntValue();
        const int height = juce::String (argv[4]).getIntValue();
        if (width <= 0 || height <= 0)
        {
            std::cerr << "width and height must be positive\n";
            return 2;
        }
        editor->setSize (width, height); // bypasses the constrainer, as documented above
    }
    else if (argc == 4)
    {
        std::cerr << "usage: broken_ui_snapshot <out.png> [scale] [width height]\n";
        return 2;
    }

    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, scale);
    out.getParentDirectory().createDirectory();
    out.deleteFile();
    juce::FileOutputStream stream (out);
    juce::PNGImageFormat png;
    if (! stream.openedOk() || ! png.writeImageToStream (image, stream))
    {
        std::cerr << "could not write " << out.getFullPathName() << "\n";
        return 1;
    }

    std::cout << out.getFullPathName() << "  " << image.getWidth() << "x" << image.getHeight() << "\n";
    return 0;
}
