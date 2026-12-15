// broken_fx_automation_check: plugin-level gate for AT-74. Drives the real Broken FX
// processor (BROKEN_FX=1) the way a host automates one control: a fresh default instance,
// a steady 110 Hz tone at 48 kHz, one control moved 0 -> 1 over 2 s with its value set at the
// start of every block, blocks of 333 and 256 samples. The output must not step at block
// boundaries (second-difference ratio below 3). Exit 0 on pass, 1 on any failure.
//
// Mod Amount's clicks are printed, not gated: above about 0.6 the default chain clicks even when still.
#include <iostream>
#include <memory>
#include <utility>
#include <string>
#include <vector>
#include <juce_audio_processors/juce_audio_processors.h>
#include "cli/automation_metrics.h"
#include "plugin/PluginProcessor.h"

namespace
{
constexpr double kSr = 48000.0;
constexpr int kLen = 96000; // 2 s

struct Run { std::vector<float> out; int latency = 0; bool ok = false; };

Run run (const char* paramId, int block)
{
    auto procOwner = std::make_unique<broken::BrokenProcessor>(); // heap: too big for a thread stack
    auto& proc = *procOwner;
    proc.setPlayConfigDetails (2, 2, kSr, block);
    proc.prepareToPlay (kSr, block);
    auto* param = proc.apvts.getParameter (paramId);
    if (param == nullptr)
    {
        std::cout << "  FAIL  no parameter " << paramId << "\n";
        return {};
    }

    std::vector<float> out;
    out.reserve ((size_t) kLen);
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    // warm-up at the start value so the move itself is what gets measured
    param->setValueNotifyingHost (0.0f);
    for (int pos = -4 * block; pos < kLen; pos += block)
    {
        if (pos >= 0)
            param->setValueNotifyingHost ((float) pos / (float) kLen);
        for (int i = 0; i < block; ++i)
        {
            const double t = (double) (pos + i) / kSr;
            const float s = (float) (0.2 * std::sin (2.0 * 3.14159265358979323846 * 110.0 * t));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        midi.clear();
        proc.processBlock (buf, midi);
        if (pos >= 0)
            for (int i = 0; i < block && (int) out.size() < kLen; ++i)
                out.push_back (buf.getSample (0, i));
    }
    return { std::move (out), proc.getLatencySamples(), true };
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    int failures = 0;
    struct Control { const char* id; const char* name; };
    for (const auto& c : { Control { "source.pitch", "Pitch" }, Control { "source.finecents", "Fine" },
                           Control { "mod.amount", "Mod Amount" } })
        for (int block : { 333, 256 })
        {
            const auto r = run (c.id, block);
            if (! r.ok) { ++failures; continue; }
            const auto& y = r.out;
            const int latency = r.latency;
            const double ratio = broken::automation::boundaryRatio (y, block, 4800, latency % block);
            const int clicks = broken::automation::isolatedClicks (y, 4800);
            const bool gateClicks = std::string (c.id) != "mod.amount"; // Mod Amount's own sound clicks above ~0.6 when still
            const bool ok = ratio < 3.0 && (! gateClicks || clicks == 0);
            std::cout << (ok ? "  ok    " : "  FAIL  ") << c.name << " block " << block
                      << ": boundary ratio " << ratio << " (limit 3), clicks " << clicks << "\n";
            if (! ok) ++failures;
        }
    std::cout << "broken_fx_automation_check: " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
}
