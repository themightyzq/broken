#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>
#include "cli/automation_metrics.h"
#include "dsp/Engine.h"

// AT-74: Pitch, Fine and Mod Amount stepped at host block boundaries when automated
// (Voice::applyParams took them once per block). The Broken FX path (Input source, free
// run) is exercised end to end, the way a host drives it: parameters evaluated at the
// start of each block, blocks of 333 and 256 samples, a steady 110 Hz tone in.

using broken::automation::boundaryRatio;
using broken::automation::isolatedClicks;
using broken::dsp::Engine;
using broken::dsp::EngineParams;
using broken::dsp::SourceEngine;

namespace
{
constexpr double kSr = 48000.0;
constexpr int kLen = 96000; // 2 s

EngineParams fxParams()
{
    EngineParams p;
    p.voice.sourceMode = SourceEngine::Input;
    p.voice.wsDriveDb = 0.0f;   // Broken FX default
    p.voice.modOn = true;
    p.voice.modMode = 1;        // RM
    p.voice.modAmount = 0.0f;
    p.voice.pitchMix = 1.0f;
    return p;
}

// ramp (t in 0..1, evaluated at each block start) applied by setter before every block
std::vector<float> renderRamp (int block, const std::function<void (EngineParams&, float)>& setter,
                               double toneHz = 110.0)
{
    Engine e;
    e.prepare (kSr);
    std::vector<float> in ((size_t) kLen), out ((size_t) kLen, 0.0f);
    for (int i = 0; i < kLen; ++i)
        in[(size_t) i] = 0.4f * (float) std::sin (2.0 * 3.14159265358979323846 * toneHz * i / kSr);

    auto p = fxParams();
    for (int pos = 0; pos < kLen; pos += block)
    {
        const int n = std::min (block, kLen - pos);
        setter (p, (float) pos / (float) kLen);
        e.applyParams (p);
        e.process (in.data() + pos, out.data() + pos, n, nullptr, 0);
    }
    return out;
}

void check (const char* name, const std::function<void (EngineParams&, float)>& setter)
{
    for (int block : { 333, 256 })
    {
        INFO (name << " block " << block);
        const auto y = renderRamp (block, setter);
        CHECK (boundaryRatio (y, block, 4800) < 3.0);
        CHECK (isolatedClicks (y, 4800) == 0);
    }
}
} // namespace

TEST_CASE ("automating Pitch has no block-boundary steps or clicks", "[automation]")
{
    check ("Pitch up",   [] (EngineParams& p, float t) { p.voice.sourcePitch = 1.0f + 47.0f * t; });
    check ("Pitch down", [] (EngineParams& p, float t) { p.voice.sourcePitch = -1.0f - 47.0f * t; });
}

TEST_CASE ("automating Fine has no block-boundary steps or clicks", "[automation]")
{
    check ("Fine up",   [] (EngineParams& p, float t) { p.voice.sourcePitch = (2.0f + 48.0f * t) / 100.0f; });
    check ("Fine down", [] (EngineParams& p, float t) { p.voice.sourcePitch = -(2.0f + 48.0f * t) / 100.0f; });
}

// Through 0: TapeShift used to swap instantly between its exact bypass and the delayed tape
// read at |PITCH| = 0.01 st (zero delay to about 10 ms), one click per crossing. It now fades.
TEST_CASE ("automating Pitch and Fine through 0 does not click", "[automation]")
{
    check ("Pitch through 0", [] (EngineParams& p, float t) { p.voice.sourcePitch = -48.0f + 96.0f * t; });
    check ("Fine through 0",  [] (EngineParams& p, float t) { p.voice.sourcePitch = (-50.0f + 100.0f * t) / 100.0f; });
}

// Guard only, like Fine (never red without the fix). Mod Amount runs 0..0.5: above ~0.8 PM on the bell wave is itself sharp (it clicks in a
// still render too), which would drown the block-step signal this test is after.
TEST_CASE ("automating Mod Amount has no block-boundary steps or clicks", "[automation]")
{
    // every Mod Mode (0 AM, 1 RM, 2 FM, 3 PM) on every modulator wave (sine, bell, odd)
    for (int mode = 0; mode < 4; ++mode)
        for (int wave = 0; wave < 3; ++wave)
            check (("Mod Amount mode " + std::to_string (mode) + " wave " + std::to_string (wave)).c_str(),
                   [mode, wave] (EngineParams& p, float t)
                   { p.voice.modMode = mode; p.voice.modWave = wave; p.voice.modAmount = 0.5f * t; });
}

TEST_CASE ("the automation metrics can say not clear", "[automation]")
{
    // a deliberate block-rate step must trip both gauges, or the gauges prove nothing
    auto y = renderRamp (333, [] (EngineParams&, float) {});
    for (size_t i = 333 * 40; i < y.size(); ++i) y[i] += 0.3f;
    CHECK (isolatedClicks (y, 4800) >= 1);
}

TEST_CASE ("still Pitch, Fine and Mod Amount render the same at any block size", "[automation]")
{
    auto still = [] (EngineParams& p, float) { p.voice.sourcePitch = 0.0f; p.voice.modAmount = 0.5f; };
    const auto a = renderRamp (333, still);
    const auto b = renderRamp (256, still);
    for (size_t i = 0; i < a.size(); ++i)
        REQUIRE (! (a[i] > b[i] || a[i] < b[i])); // bit-equal, without -Wfloat-equal
}

// ---- Fine crossing 0 repeatedly on a low tone
TEST_CASE ("Fine crossing 0 repeatedly on a 50 Hz tone does not click", "[automation]")
{
    for (int block : { 333, 256 })
    {
        INFO ("block " << block);
        // a triangle of +-0.4 st, five times across the 2 s: ten crossings of 0
        const auto y = renderRamp (block, [] (EngineParams& p, float t)
        {
            const float ph = std::fmod (t * 5.0f, 1.0f);
            const float tri = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
            p.voice.sourcePitch = 0.4f * tri;
        }, 50.0);
        CHECK (isolatedClicks (y, 4800) == 0);
    }
}

// ---- at rest the glide is exactly the target (bit identity)
TEST_CASE ("settled PITCH and MOD AMOUNT equal their targets exactly", "[automation]")
{
    broken::dsp::Voice v;
    v.prepare (kSr);
    auto p = fxParams().voice;
    v.applyParams (p);
    p.sourcePitch = 7.3f;
    p.modAmount = 0.37f;
    v.applyParams (p);
    for (int i = 0; i < 48000; ++i) v.render (0.1f);
    CHECK (! (v.smoothedPitch() > 7.3f || v.smoothedPitch() < 7.3f));
    CHECK (! (v.smoothedModAmount() > 0.37f || v.smoothedModAmount() < 0.37f));
}

// ---- instrument note path: a new note starts at the current PITCH, with no glide
namespace
{
using broken::dsp::NoteEvent;

EngineParams sineVoice (float pitch)
{
    EngineParams p;
    p.voice.sourceMode = SourceEngine::Osc;
    p.voice.oscWave = 0;
    p.voice.oscMode = 0;
    p.voice.wsOn = false;
    p.voice.pitchMix = 1.0f;
    p.voice.sourcePitch = pitch;
    p.voice.ampR = 1.0f;   // a long release keeps the voice sounding after note-off
    p.voiceMode = 0;
    p.retrigger = true;
    return p;
}

// Hz of the first full period after a note-on at sample 0 of a block, from two rising zero
// crossings; 0 if there are fewer than two in 2000 samples
double firstPeriodHz (Engine& e)
{
    std::vector<float> out (2000, 0.0f);
    const NoteEvent on { 0, true, 69, 1.0f };
    e.process (nullptr, out.data(), (int) out.size(), &on, 1);
    double firstX = -1.0;
    for (int i = 1; i < (int) out.size(); ++i)
        if (out[(size_t) i - 1] < 0.0f && out[(size_t) i] >= 0.0f)
        {
            const double x = (double) (i - 1) + (double) (-out[(size_t) i - 1])
                                                 / (double) (out[(size_t) i] - out[(size_t) i - 1]);
            if (firstX < 0.0) firstX = x;
            else return kSr / (x - firstX);
        }
    return 0.0;
}

void idle (Engine& e, int n)
{
    std::vector<float> o ((size_t) n, 0.0f);
    e.process (nullptr, o.data(), n, nullptr, 0);
}
} // namespace

TEST_CASE ("a note on an idle voice starts at the new PITCH", "[automation][instrument]")
{
    Engine e;
    e.prepare (kSr);
    e.applyParams (sineVoice (0.0f));
    idle (e, 4800);
    e.applyParams (sineVoice (12.0f));   // 440 Hz note + 12 st = 880 Hz
    CHECK (std::abs (firstPeriodHz (e) - 880.0) < 15.0);
}

TEST_CASE ("a retrigger on a releasing voice starts at the new PITCH", "[automation][instrument]")
{
    Engine e;
    e.prepare (kSr);
    e.applyParams (sineVoice (0.0f));
    const NoteEvent on { 0, true, 69, 1.0f }, off { 0, false, 69, 1.0f };
    std::vector<float> o (4800, 0.0f);
    e.process (nullptr, o.data(), 4800, &on, 1);
    e.process (nullptr, o.data(), 4800, &off, 1);   // now releasing (1 s release)
    e.applyParams (sineVoice (12.0f));
    CHECK (std::abs (firstPeriodHz (e) - 880.0) < 15.0);
}

TEST_CASE ("a retrigger on a held voice starts at the new PITCH", "[automation][instrument]")
{
    Engine e;
    e.prepare (kSr);
    e.applyParams (sineVoice (0.0f));
    const NoteEvent on { 0, true, 69, 1.0f };
    std::vector<float> o (4800, 0.0f);
    e.process (nullptr, o.data(), 4800, &on, 1);
    e.applyParams (sineVoice (12.0f));
    CHECK (std::abs (firstPeriodHz (e) - 880.0) < 15.0);
}

TEST_CASE ("a pitch-bend ramp on a held instrument note has no block steps", "[automation][instrument]")
{
    // bend reaches the voice as part of sourcePitch (PluginProcessor::gatherParams)
    for (int block : { 333, 256 })
    {
        Engine e;
        e.prepare (kSr);
        auto p = sineVoice (0.0f);
        e.applyParams (p);
        const NoteEvent on { 0, true, 57, 1.0f };
        std::vector<float> y ((size_t) kLen, 0.0f);
        for (int pos = 0; pos < kLen; pos += block)
        {
            const int n = std::min (block, kLen - pos);
            p.voice.sourcePitch = -2.0f + 4.0f * (float) pos / (float) kLen;
            e.applyParams (p);
            e.process (nullptr, y.data() + pos, n, pos == 0 ? &on : nullptr, pos == 0 ? 1 : 0);
        }
        INFO ("bend ramp block " << block);
        CHECK (boundaryRatio (y, block, 4800) < 3.0);
        CHECK (isolatedClicks (y, 4800) == 0);
    }
}
