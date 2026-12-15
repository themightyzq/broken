#pragma once
// Typing a value reads the text back through slider.getValueFromText (zqsfx_ui ValueEntry), but
// several Broken knobs format their readout in the editor (a 0..1 parameter shown as "50 %", a
// Hz parameter shown as "10.3 kHz"), and the parameter's own parser knows none of that: typing
// "50 %" set a mix knob to 100 %, "10.3 kHz" set RATE to its 8 kHz floor (AT-30). This gives
// every Dial a parser that reads text in the units its own readout shows.
//
// Rules, from what the knob's readout shows at its maximum:
//   - "%" readout on a parameter within -1..1: the number is a percentage (typing "50" or "50 %"
//     gives 0.5).
//   - "kHz" readout: the number is in kHz, unless it carries "Hz" without "k", or a bare number
//     that only fits the range as Hz ("8000").
//   - otherwise: the number in the parameter's own units; a "k" suffix ("2k", "2 kHz") is x1000.
// Text with no number at all, or a number that is not finite ("1e999"), returns the current
// value, so it changes nothing.
// A comma is a decimal point when the text has no "." (AT-127): "12,5" is 12.5 and "22,05 kHz"
// is 22.05 kHz, the usual way to write a decimal in much of Europe. Call: "1,000" therefore
// reads as 1.0, not a thousand; none of Broken's readouts groups thousands with a comma.

#include <cmath>
#include <optional>
#include <juce_gui_basics/juce_gui_basics.h>
#include <zqsfx_ui/zqsfx_ui.h>

namespace broken::ui
{
// `t` with its first comma read as a decimal point, when it has no "." of its own.
inline juce::String decimalCommaToPoint (const juce::String& t)
{
    const int comma = t.indexOfChar (',');
    if (comma < 0 || t.containsChar ('.'))
        return t;
    return t.replaceSection (comma, 1, ".");
}

// The number at the start of `t` (after spaces, with sign and decimals), or nothing.
inline std::optional<double> leadingNumber (const juce::String& t)
{
    const auto s = decimalCommaToPoint (t).trimStart();
    const auto num = s.initialSectionContainingOnly ("+-0123456789.eE");
    if (num.isEmpty() || ! num.containsAnyOf ("0123456789"))
        return std::nullopt;
    const double v = num.getDoubleValue();
    if (! std::isfinite (v))
        return std::nullopt;
    return v;
}

inline double parseReadout (juce::Slider& s, const juce::String& typed)
{
    const auto shown = s.getTextFromValue (s.getMaximum());
    const auto t = decimalCommaToPoint (typed.trim().toLowerCase());
    auto n = leadingNumber (t);
    if (! n)
        return s.getValue();
    const auto body = t.trimStart();
    const auto unit = body.substring (body.initialSectionContainingOnly ("+-0123456789.e").length()).trim();
    double v = *n;

    if (shown.contains ("%") && s.getMinimum() >= -1.0 && s.getMaximum() <= 1.0)
        return v / 100.0;

    if (shown.containsIgnoreCase ("kHz"))
    {
        const bool saysHz = unit.startsWith ("hz");
        const bool bareFitsHz = unit.isEmpty() && v * 1000.0 > s.getMaximum() && v >= s.getMinimum() && v <= s.getMaximum();
        return (saysHz || bareFitsHz) ? v : v * 1000.0;
    }

    if (unit.startsWith ("k"))
        v *= 1000.0;
    return v;
}

// Installs parseReadout on every zqsfx::ui::Dial under `root`. Call after every knob exists.
inline void installReadoutParsers (juce::Component& root)
{
    for (int i = 0; i < root.getNumChildComponents(); ++i)
        if (auto* child = root.getChildComponent (i))
        {
            if (auto* dial = dynamic_cast<zqsfx::ui::Dial*> (child))
            {
                auto* sp = dial;
                dial->valueFromTextFunction = [sp] (const juce::String& text) { return parseReadout (*sp, text); };
            }
            installReadoutParsers (*child);
        }
}
} // namespace broken::ui
