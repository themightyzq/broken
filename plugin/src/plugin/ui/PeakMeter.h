#pragma once
// 10px-wide vertical output peak meter. Takes the processor's held output peak (the loudest
// since the last read) at 30 Hz and falls at the House rate (20 dB/s, measured in real time),
// and rests (stops polling, empty well) when hidden or silent (House resting displays). On
// waking it reads the held peak at once, so a short burst during the rest still shows.
// Range -60..+6 dB, accent-coloured above -6 dB.

#include <utility>
#include <juce_gui_basics/juce_gui_basics.h>
#include "Theme.h"
#include "../PluginProcessor.h"

namespace broken::ui
{
class PeakMeter : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit PeakMeter (BrokenProcessor& proc) : processor (proc)
    {
        setTooltip ("Output level.");
        processor.takeOutputPeak(); // whatever played while no window was open is not news
        startTimerHz (30);
    }

    ~PeakMeter() override { stopTimer(); }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();

        // Reserve a thin strip on the left for the printed tick scale (design handoff:
        // "tick scale printed left"); the well itself is whatever's left of that.
        auto tickArea = b.removeFromLeft (juce::jmin (3.0f, b.getWidth() * 0.35f));
        auto well = b;

        g.setColour (colour::lcdScreenDark);
        g.fillRect (well);
        g.setColour (colour::lcdBorder);
        g.drawRect (well, 1.0f);

        auto inner = well.reduced (1.0f);
        const float loDb = -60.0f, hiDb = 6.0f, threshDb = -6.0f;

        // small marks at 0/-6/-12/-24/-48 dB, same loDb..hiDb mapping as the fill below
        g.setColour (colour::tick);
        for (float markDb : { 0.0f, -6.0f, -12.0f, -24.0f, -48.0f })
        {
            float markFrac = (markDb - loDb) / (hiDb - loDb);
            float y = well.getBottom() - well.getHeight() * markFrac;
            g.drawHorizontalLine ((int) y, tickArea.getX(), tickArea.getRight());
        }

        float db = juce::Decibels::gainToDecibels (lastPeak, loDb);
        db = juce::jlimit (loDb, hiDb, db);
        float frac = (db - loDb) / (hiDb - loDb);
        float fillH = inner.getHeight() * frac;
        auto fillRect = juce::Rectangle<float> (inner.getX(), inner.getBottom() - fillH,
                                                 inner.getWidth(), fillH);

        float threshFrac = (threshDb - loDb) / (hiDb - loDb);
        float threshY = inner.getBottom() - inner.getHeight() * threshFrac;

        // Gradient stops anchored to the WELL's full range (not the current fill height)
        // so the colour at a given dB position never shifts as the level moves — like a
        // printed gradient behind glass, revealed by the fill.
        juce::ColourGradient grad (colour::meterLo, inner.getBottomLeft(), colour::meterHi, inner.getTopLeft(), false);
        grad.addColour (0.70, colour::meterMid);
        g.setGradientFill (grad);
        g.fillRect (fillRect);

        if (fillRect.getY() < threshY)
        {
            // colour shifts to amber above -6 dB, per the handoff
            g.setColour (colour::meterHot);
            g.fillRect (fillRect.withBottom (threshY));
        }
    }

    void resized() override {}

private:
    void timerCallback() override
    {
        if (rest.isResting())
        {
            // Resting: drain the held peak 4 times a second without drawing, keeping only the
            // latest quarter-second's. Waking then shows what played in the last 250 ms (the
            // RestClock's lag), never a peak from minutes ago while the window was hidden.
            recentWhileResting = processor.takeOutputPeak();
            return;
        }
        const float taken = std::max (processor.takeOutputPeak(), std::exchange (recentWhileResting, 0.0f));
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        float fallen = lastPeak;
        if (lastTime > 0.0 && lastPeak > 0.0f)
            fallen = lastPeak * juce::Decibels::decibelsToGain (-zqsfx::ui::PeakMeter::houseFallDbPerSecond
                                                                * (float) (now - lastTime));
        lastTime = now;
        const float peak = std::max (taken, fallen);
        if (! juce::approximatelyEqual (peak, lastPeak))
        {
            lastPeak = peak;
            repaint();
        }
    }

    BrokenProcessor& processor;
    float lastPeak = 0.0f;
    double lastTime = 0.0;
    float recentWhileResting = 0.0f; // the last quarter-second's held peak, while resting

public:
    float getShownPeak() const noexcept { return lastPeak; } // linear, what the well shows (tests)
private:

public:
    // House resting display (zqsfx_ui RestClock): a display of live sound: after 2 s below -80 dBFS, or
    // while hidden, it stops drawing (a 4 Hz drain of the held peak only) and shows an empty well.
    bool isResting() const noexcept { return rest.isResting(); }
   #if ZQSFX_UI_TESTING
    zqsfx::ui::RestClock& restClockForTesting() noexcept { return rest; }
    bool isPollingForTesting() const noexcept { return isTimerRunning(); }
    void tickForTesting() { timerCallback(); } // one tick of its own timer (the drain while resting)
   #endif

private:
    void onRestChanged (bool resting)
    {
        if (resting)
        {
            startTimerHz (4); // drain only (see timerCallback); no drawing
            processor.takeOutputPeak(); // what played before resting is already shown
            recentWhileResting = 0.0f;
            lastPeak = 0.0f; // an empty well: a meter is too thin for the resting mark
            repaint();
        }
        else
        {
            lastTime = 0.0;
            timerCallback(); // show what played in the last 250 ms of the rest at once
            startTimerHz (30);
        }
    }

    zqsfx::ui::RestClock rest { *this, &processor.activity, [this] (bool r) { onRestChanged (r); } }; // last: its callback touches the members above
};
} // namespace broken::ui
