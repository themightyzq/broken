#pragma once
// Mono thumbnail of processor.getDisplayBuffer(): drag-and-drop or click-to-browse loader,
// with a CYCLE-window overlay when source.mode == Cycle. ~300x120 per spec.

#include <array>
#include <cmath>
#include <juce_gui_basics/juce_gui_basics.h>
#include "OscCurve.h"
#include "Theme.h"
#include "BrokenLookAndFeel.h"
#include "HitPad.h"
#include "../PluginProcessor.h"

namespace broken::ui
{
class WaveformDisplay : public juce::Component,
                         public juce::FileDragAndDropTarget,
                         public juce::SettableTooltipClient,
                         private juce::Timer
{
public:
    explicit WaveformDisplay (BrokenProcessor& proc) : processor (proc)
    {
        setTooltip ("Shows the loaded sample, the region (tinted band), and the cycle window. "
                    "Double-click or hit EDIT to open the region editor.");
        oscTaps.attach (processor.apvts);
        startTimerHz (10); // cheap poll for source.mode / winpos / winlen — avoids a listener

        editButton.setButtonText ("EDIT");
        editButton.setTooltip ("Zoom, pan, and drag-select the part of the file you want "
                                "\xe2\x80\x94 no destructive editing. Play a MIDI key to hear it live "
                                "while you drag.");
        editButton.onClick = [this] { if (onOpenEditor) onOpenEditor(); };
        addAndMakeVisible (editButtonPad);
    }

    ~WaveformDisplay() override { stopTimer(); }

    // Wired by MangleView to show + front the SampleEditor overlay.
    std::function<void()> onOpenEditor;

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds();
        auto* lnf = dynamic_cast<BrokenLookAndFeel*> (&getLookAndFeel()); // may be null in the pop-out window briefly

        // shared 90s phosphor glass; its own scanlines replace the old stripe helper
        BrokenLookAndFeel::drawScreen (g, b.toFloat());
        if (dragHover) { g.setColour (colour::lcdText); g.drawRect (b, 1); }

        if (loadError.isNotEmpty())
        {
            // the failed load, in every mode, until it times out (the old sample keeps playing)
            g.setColour (colour::lcdText);
            g.setFont (lnf != nullptr ? lnf->lcdFont (this, 14.0f) : juce::Font (juce::FontOptions (12.0f)));
            g.drawFittedText (loadError, b.reduced (6), juce::Justification::centred, 3, 1.0f);
            return;
        }

        // OSC has no sample: draw the cycle you are actually hearing. Without this the
        // display showed the loaded sample in every mode, so in Osc mode you looked at
        // one thing and heard another (docs/PANEL.md).
        if (isOscMode)
        {
            std::array<float, 256> cyc {};
            osccurve::build (oscTaps, cyc.data(), (int) cyc.size());
            auto area = b.toFloat().reduced (4.0f);
            const float midY = area.getCentreY();
            g.setColour (colour::lcdBorder); // centre guide, a touch brighter than the screen fill
            g.drawHorizontalLine ((int) midY, area.getX(), area.getRight());
            juce::Path path;
            for (size_t i = 0; i < cyc.size(); ++i)
            {
                const float x = area.getX() + area.getWidth() * (float) i / (float) (cyc.size() - 1);
                const float y = midY - cyc[i] * area.getHeight() * 0.45f;
                if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            g.setColour (colour::lcdDim); // waveform trace colour per the LCD spec
            g.strokePath (path, juce::PathStrokeType (1.4f));
            g.setColour (colour::lcdFaint);
            g.setFont (lnf != nullptr ? lnf->lcdFont (this, 11.0f) : juce::Font (juce::FontOptions (10.0f)));
            g.drawText (oscLabel, b.reduced (4, 2), juce::Justification::topLeft);
            return;
        }

        const auto& buf = processor.getDisplayBuffer();

        if (buf.empty())
        {
            g.setColour (colour::lcdFaint);
            g.setFont (lnf != nullptr ? lnf->lcdFont (this, 14.0f) : juce::Font (juce::FontOptions (12.0f)));
            // drawFittedText (not drawText): the FX empty-state message (item 4) is longer
            // than the instrument's one-liners and needs to wrap onto a second line rather
            // than get ellipsis-truncated; short instrument strings still render identically
            // on one line at this size.
            g.drawFittedText (emptyStateText, b.reduced (4), juce::Justification::centred, 3, 1.0f);
            return;
        }

        drawThumbnail (g, b.reduced (2), buf);

        // region band: regstart..regend across the FULL width (whole file)
        {
            auto area = b.toFloat();
            float w = area.getWidth();
            float x0 = area.getX() + juce::jlimit (0.0f, 1.0f, regStart) * w;
            float x1 = area.getX() + juce::jlimit (0.0f, 1.0f, regEnd) * w;
            if (x1 > x0)
            {
                g.setColour (colour::lcdText.withAlpha (0.15f));
                g.fillRect (juce::Rectangle<float> (x0, area.getY(), x1 - x0, area.getHeight()));
            }
        }

        g.setColour (colour::lcdFaint);
        g.setFont (lnf != nullptr ? lnf->lcdFont (this, 11.0f) : juce::Font (juce::FontOptions (10.0f)));
        g.drawText (processor.getDisplayName(), b.reduced (4, 2), juce::Justification::topLeft);

        // item 4: in FX the CYCLE window overlay always draws when a sample is loaded --
        // it shows what FROM SAMPLE (WAVESHAPER) will read regardless of source.mode
        // (which is forced to Input in the engine and hidden in the UI), unlike the
        // instrument where it means "this is the oscillator window" and only applies
        // in actual Cycle mode.
#if BROKEN_FX
        const bool showCycleWindow = true;
#else
        const bool showCycleWindow = isCycleMode;
#endif
        if (showCycleWindow)
        {
            auto area = b.toFloat();
            float w = area.getWidth();
            float x0 = area.getX() + cyclePos * w;
            float winW = juce::jmax (2.0f, (cycleLenSamples / juce::jmax (1.0f, (float) buf.size())) * w);
            auto rect = juce::Rectangle<float> (x0, area.getY(), winW, area.getHeight()).getIntersection (area);
            g.setColour (colour::lcdText);
            g.drawRect (rect, 1.5f);
        }
    }

    void resized() override
    {
        // editButton's own hit area was 34x14 design px (under the 34px floor in its
        // short dimension) -- HitPad pads the height to 34 while EDIT keeps painting at
        // its original 34x14, see HitPad.h.
        auto b = getLocalBounds();
        auto padArea = b.removeFromBottom (34).removeFromRight (36);
        editButtonPad.setPadded (padArea, 34, 14);
    }

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (auto& f : files)
            if (isAudioFile (juce::File (f)))
                return true;
        return false;
    }

    void fileDragEnter (const juce::StringArray&, int, int) override { dragHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragHover = false; repaint(); }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        dragHover = false;
        for (auto& f : files)
        {
            juce::File file (f);
            if (isAudioFile (file))
            {
                loadFile (file);
                break;
            }
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        // click-to-load only applies when nothing is loaded yet; once a sample is in,
        // a single click does nothing (double-click or EDIT opens the region editor,
        // drag-drop still replaces the sample).
        if (! processor.getSampleBuffer().empty())   // the loader means the SAMPLE
            return;
#if !BROKEN_FX
        // ...and only in the modes that actually consume a sample. Clicking an oscillator
        // shape or a noise readout must never pop a "Load sample..." dialog (v0.19).
        if (! (sourceMode == 0 || sourceMode == 1))
            return;
#endif
        // FX has exactly one always-relevant "mode" for this purpose (item 4: the sample
        // slot feeds MOD SRC SAMPLE / FROM SAMPLE regardless of source.mode), so click-to-
        // load is always available there once nothing is loaded yet.

        chooser = std::make_unique<juce::FileChooser> ("Load sample...", juce::File(),
                                                        "*.wav;*.aif;*.aiff");
        auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
        // SafePointer: the native dialog can outlive this component (host closes the
        // editor while the panel is open), and the callback would then touch freed
        // memory — same guard the TAPE FLIP timer already uses. (v0.12 review)
        juce::Component::SafePointer<WaveformDisplay> safeThis (this);
        chooser->launchAsync (flags, [safeThis] (const juce::FileChooser& fc)
        {
            if (safeThis == nullptr) return;
            auto file = fc.getResult();
            if (file.existsAsFile())
                safeThis->loadFile (file);
        });
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (onOpenEditor) onOpenEditor();
    }

    // The one way a dropped or chosen file is loaded. A file Broken cannot read leaves the
    // loaded sample as it was and says why on this screen for loadErrorMs (AT-126: through
    // v0.39.0 the error was thrown away, so a failed drop looked like a missed drop).
    // Message thread. Public so the snapshot tool's --house-audit can drive it.
    bool loadFile (const juce::File& file)
    {
        juce::String err;
        const bool ok = processor.loadSampleFile (file, err);
        loadError = ok ? juce::String()
                       : "CAN'T LOAD " + file.getFileName() + ": " + err.toUpperCase();
        loadErrorUntil = ok ? 0u : juce::Time::getMillisecondCounter() + loadErrorMs;
        setTitle (loadError); // a screen reader hears it too
        repaint();
        return ok;
    }
    const juce::String& getLoadError() const noexcept { return loadError; }
    static constexpr juce::uint32 loadErrorMs = 8000;

private:
    static bool isAudioFile (const juce::File& f)
    {
        return f.hasFileExtension ("wav;aif;aiff");
    }

    void timerCallback() override
    {
        // Tape mode draws the tape take, not the loaded sample (PluginProcessor.h).
        // Message thread only.
        processor.refreshDisplaySource();

        bool changed = false;

        int mode = 0;
        if (auto* modeParam = processor.apvts.getRawParameterValue ("source.mode"))
        {
            mode = (int) modeParam->load();
            if (mode != sourceMode)
            {
                sourceMode = mode;
                changed = true;
                editButton.setTooltip (mode == 2
                    ? "Opens the source window on the oscillator's own shape. Drag on it to "
                      "draw your own wave."
                    : "Zoom, pan, and drag-select the part of the file you want "
                      "\xe2\x80\x94 no destructive editing. Play a MIDI key to hear it live "
                      "while you drag.");
                setTooltip (mode == 2
                    ? "One cycle of the oscillator. Double-click or hit EDIT to open it big "
                      "and draw on it."
                    : "Shows the loaded sample, the region (tinted band), and the cycle "
                      "window. Double-click or hit EDIT to open the region editor.");
            }
            bool cyc = mode == 1; // "Cycle" is index 1 in sourceModes
            if (cyc != isCycleMode) { isCycleMode = cyc; changed = true; }
            bool osc = mode == 2;
            if (osc != isOscMode) { isOscMode = osc; changed = true; }
            if (osc)
            {
                const int om = oscTaps.mode != nullptr ? (int) oscTaps.mode->load() : 0;
                const int ow = oscTaps.wave != nullptr ? (int) oscTaps.wave->load() : 0;
                auto label = om == 2 ? juce::String ("OSC - DRAW")
                           : om == 1 ? juce::String ("OSC - HARMONIC")
                                     : "OSC - " + params::oscWaves[ow].toUpperCase();
                if (label != oscLabel) { oscLabel = label; changed = true; }
                changed = true; // the cycle itself can move with any of 64 points
            }
        }

        // empty/won't-sound explainer, only consulted by paint() when nothing to draw
        {
#if BROKEN_FX
            // item 4: FX's source is always Input regardless of the hidden source.mode
            // this switch used to key on, so the instrument's mode-keyed messages (LIVE
            // INPUT / TAPE EMPTY / PLAY A NOTE) never apply here. FX has its own reason to
            // want a sample loaded -- MOD SRC SAMPLE and FROM SAMPLE both read it.
            const char* newText = "DROP A SAMPLE: MOD SRC SAMPLE MODULATES WITH IT, "
                                   "FROM SAMPLE SHAPES THE CURVE WITH IT";
#else
            const char* newText = "DROP SAMPLE or CLICK";
            switch (mode)
            {
                case 5: // Tape
                    newText = processor.getTapeLength() == 0 ? "TAPE IS EMPTY - REC THEN FLIP"
                                                              : "TAPE TAKE READY";
                    break;
                case 4: newText = "LIVE INPUT - NO MIDI NEEDED"; break; // Input
                case 2: // Osc
                case 3: newText = "PLAY A NOTE"; break;                // Noise
                default: break;                                        // Sample / Cycle
            }
#endif
            if (emptyStateText != newText) { emptyStateText = newText; changed = true; }
        }
        if (auto* posParam = processor.apvts.getRawParameterValue ("source.winpos"))
        {
            float pos = posParam->load();
            if (! juce::approximatelyEqual (pos, cyclePos)) { cyclePos = pos; changed = true; }
        }
        if (auto* lenParam = processor.apvts.getRawParameterValue ("source.winlen"))
        {
            float len = lenParam->load();
            if (! juce::approximatelyEqual (len, cycleLenSamples)) { cycleLenSamples = len; changed = true; }
        }

        auto name = processor.getDisplayName();
        if (name != lastName) { lastName = name; changed = true; }

        if (loadError.isNotEmpty() && juce::Time::getMillisecondCounter() >= loadErrorUntil)
        {
            loadError.clear();
            setTitle ({});
            changed = true;
        }

        if (auto* rsParam = processor.apvts.getRawParameterValue ("sample.regstart"))
        {
            float v = rsParam->load();
            if (! juce::approximatelyEqual (v, regStart)) { regStart = v; changed = true; }
        }
        if (auto* reParam = processor.apvts.getRawParameterValue ("sample.regend"))
        {
            float v = reParam->load();
            if (! juce::approximatelyEqual (v, regEnd)) { regEnd = v; changed = true; }
        }

        if (changed)
            repaint();
    }

    // Stripe texture drawn as a loop of hairlines (no cached Image) so paint() makes no
    // new allocations, matching the reference's dark-green-on-darker-green VFD screen.
    static void drawScreenStripes (juce::Graphics& g, juce::Rectangle<int> area)
    {
        g.setColour (colour::lcdScreenDark);
        for (int y = area.getY(); y < area.getBottom(); y += 3)
            g.drawHorizontalLine (y, (float) area.getX(), (float) area.getRight());
    }

    static void drawThumbnail (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<float>& buf)
    {
        if (buf.empty() || area.getWidth() <= 0)
            return;

        g.setColour (colour::lcdDim); // waveform trace colour per the LCD spec
        const int w = area.getWidth();
        const int h = area.getHeight();
        const int midY = area.getCentreY();
        const int n = (int) buf.size();

        for (int x = 0; x < w; ++x)
        {
            int i0 = (int) ((juce::int64) x * n / w);
            int i1 = (int) ((juce::int64) (x + 1) * n / w);
            i1 = juce::jlimit (i0 + 1, n, i1);
            float peak = 0.0f;
            for (int i = i0; i < i1; ++i)
                peak = juce::jmax (peak, std::abs (buf[(size_t) i]));
            int barH = (int) (peak * (h * 0.5f));
            g.drawVerticalLine (area.getX() + x, (float) (midY - barH), (float) (midY + barH));
        }
    }

    BrokenProcessor& processor;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TextButton editButton;
    HitPad editButtonPad { editButton, [this] { editButton.triggerClick(); } };
    int sourceMode = 0;
    bool isCycleMode = false;
    bool isOscMode = false;
    osccurve::Taps oscTaps;
    juce::String oscLabel;
    bool dragHover = false;
    float cyclePos = 0.0f;
    float cycleLenSamples = 0.0f;
    float regStart = 0.0f;
    float regEnd = 1.0f;
    juce::String lastName;
    juce::String loadError;          // AT-126: why the last drop or pick did not load
    juce::uint32 loadErrorUntil = 0; // Time::getMillisecondCounter() at which it goes away
    juce::String emptyStateText { "DROP SAMPLE or CLICK" };

public:
    // House resting display (zqsfx_ui RestClock): it draws the loaded sample, the region and the cycle
    // window, which must stay visible (and follow the knobs) in silence, so it rests only while
    // hidden. Call (AT-30): not a live-sound display despite the name; it has no playhead.
    bool isResting() const noexcept { return rest.isResting(); }
   #if ZQSFX_UI_TESTING
    zqsfx::ui::RestClock& restClockForTesting() noexcept { return rest; }
    bool isPollingForTesting() const noexcept { return isTimerRunning(); }
   #endif

private:
    void onRestChanged (bool resting)
    {
        if (resting)
            stopTimer();
        else
        {
            timerCallback(); // catch up on anything changed while resting
            startTimerHz (10);
        }
    }

    zqsfx::ui::RestClock rest { *this, nullptr, [this] (bool r) { onRestChanged (r); } }; // last: its callback touches the members above

};
} // namespace broken::ui
