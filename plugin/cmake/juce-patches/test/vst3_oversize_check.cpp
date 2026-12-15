// juce_vst3_oversized_block: loads the test VST3 (oversize_probe.cpp, built with this project's
// JUCE) the way a host does, announces 512-sample blocks, then sends blocks of 513, 1024 and 4096.
//
// Unpatched JUCE copies those extra samples past the end of the buffers it sized for 512: under
// Guard Malloc (the test sets it) that crashes, and without it the block still comes back
// processed. Patched JUCE (b69af86191, README.md one folder up) refuses the block, so it comes
// back exactly as sent. Normal blocks must still be processed before and after.
//
// With --product it checks a real product's VST3 instead: oversized blocks must come back exactly
// as sent (silent for an instrument with no input bus: the host clears the outputs, and nothing
// is passed through), and normal blocks need only finite output (the product's own processing is
// unknown).
#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <iostream>

using namespace juce;

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int announcedBlock = 512;
constexpr int channels = 2;

void fill (AudioBuffer<float>& buffer, int64& phase)
{
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        for (int s = 0; s < buffer.getNumSamples(); ++s)
            buffer.setSample (c, s, 0.25f * std::sin ((float) (phase + s) * 0.01f + (float) c));
    phase += buffer.getNumSamples();
}

constexpr float anyGain = -1.0f; // only require finite output

// Largest difference between what came back and `expectedGain` times what was sent.
float error (const AudioBuffer<float>& sent, const AudioBuffer<float>& back, float expectedGain)
{
    float worst = 0.0f;
    for (int c = 0; c < sent.getNumChannels(); ++c)
        for (int s = 0; s < sent.getNumSamples(); ++s)
        {
            const float diff = expectedGain < 0.0f ? back.getSample (c, s) * 0.0f
                                                   : back.getSample (c, s) - expectedGain * sent.getSample (c, s);
            worst = std::isfinite (diff) ? jmax (worst, std::abs (diff)) : 1.0e9f;
        }
    return worst;
}

int sendBlocks (AudioPluginInstance& plugin, int size, int count, float expectedGain, const char* what, int64& phase)
{
    MidiBuffer midi;
    AudioBuffer<float> sent (channels, size), back (channels, size);
    for (int i = 0; i < count; ++i)
    {
        fill (sent, phase);
        back.makeCopyOf (sent);
        midi.clear();
        plugin.processBlock (back, midi);
        if (const auto e = error (sent, back, expectedGain); e > 1.0e-6f)
        {
            std::cout << "FAIL: a " << size << "-sample block was not " << what << " (off by " << e << ")\n";
            return 1;
        }
    }
    std::cout << "ok: " << count << " blocks of " << size << " samples " << what << "\n";
    return 0;
}
} // namespace

int main (int argc, char* argv[])
{
    const bool product = argc == 3 && String (argv[2]) == "--product";
    if (argc != 2 && ! product)
    {
        std::cerr << "usage: zq_vst3_oversize_check <path to a .vst3 bundle> [--product]\n";
        return 2;
    }
    const float normalGain = product ? anyGain : 0.5f;

    ScopedJuceInitialiser_GUI juceInit; // VST3 hosting runs on the message thread

    const auto path = File::getCurrentWorkingDirectory().getChildFile (String (argv[1])).getFullPathName();
    VST3PluginFormat format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile (types, path);
    if (types.isEmpty())
    {
        std::cout << "FAIL: no VST3 plug-in found in " << path << "\n";
        return 1;
    }

    String loadError;
    auto plugin = format.createInstanceFromDescription (*types[0], sampleRate, announcedBlock, loadError);
    if (plugin == nullptr)
    {
        std::cout << "FAIL: could not load " << path << ": " << loadError << "\n";
        return 1;
    }

    plugin->setPlayConfigDetails (channels, channels, sampleRate, announcedBlock);
    plugin->prepareToPlay (sampleRate, announcedBlock); // the host's setupProcessing: at most 512

    const bool noInput = plugin->getBusCount (true) == 0;
    const float refusedGain = noInput ? 0.0f : 1.0f;
    const char* refused = noInput ? "refused (came back silent: no input bus)" : "refused (passed back untouched)";

    int64 phase = 0;
    int failures = sendBlocks (*plugin, announcedBlock, 4, normalGain, "processed", phase);
    for (const int size : { announcedBlock + 1, 1024, 4096 })
        failures += sendBlocks (*plugin, size, 8, refusedGain, refused, phase);
    failures += sendBlocks (*plugin, announcedBlock, 4, normalGain, "processed after the refusals", phase);

    plugin->releaseResources();
    plugin.reset();
    return failures == 0 ? 0 : 1;
}
