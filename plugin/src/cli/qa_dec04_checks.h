#pragma once
// Gates for the 2026-12-04 QA pass on Broken and Broken FX 0.39.0 (Hub tasks AT-123 to AT-129,
// AT-139 to AT-141). Included by broken_source_default_check (the instrument, BROKEN_FX=0) and
// broken_fx_check (the effect, BROKEN_FX=1), so every check runs against the product it names.
// Each check is a plain function taking the gate's own pass/fail reporter. Nothing here touches
// the user's real folders: hostile WAVs, the USER preset folder and the take folder all live in
// a temp folder that is deleted afterwards.

#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>
#include <juce_audio_processors/juce_audio_processors.h>
#include "plugin/PluginProcessor.h"
#include "plugin/PresetManager.h"

namespace qa1204
{
using Check = std::function<void (bool, const juce::String&)>;
using AP = juce::AudioProcessor;

inline std::unique_ptr<broken::BrokenProcessor> makeProc (AP::WrapperType type)
{
    AP::setTypeOfNextNewPlugin (type);
    auto p = std::make_unique<broken::BrokenProcessor>(); // heap: too big for a 1 MB stack
    AP::setTypeOfNextNewPlugin (AP::wrapperType_Undefined);
    return p;
}

inline float realOf (broken::BrokenProcessor& p, const juce::String& id)
{
    auto* prm = p.apvts.getParameter (id);
    return prm->convertFrom0to1 (prm->getValue());
}

inline void setReal (broken::BrokenProcessor& p, const juce::String& id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

// Renders `blocks` blocks of 512 at 48 kHz (prepare first). `input` fills channel 0 and 1 with a
// 220 Hz sine at 0.5 when true; `midiAt` adds messages to the first block. Returns the peak.
struct Renderer
{
    broken::BrokenProcessor& proc;
    static constexpr double sr = 48000.0;
    static constexpr int block = 512;
    double phase = 0.0;
    bool allFinite = true;

    void prepare()
    {
        proc.setPlayConfigDetails (2, 2, sr, block);
        proc.prepareToPlay (sr, block);
    }

    float run (int blocks, bool input, juce::MidiBuffer firstMidi = {})
    {
        juce::AudioBuffer<float> buf (2, block);
        juce::MidiBuffer midi;
        float peak = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            buf.clear();
            for (int i = 0; i < block && input; ++i)
            {
                const float x = 0.5f * (float) std::sin (phase);
                phase += juce::MathConstants<double>::twoPi * 220.0 / sr;
                buf.setSample (0, i, x);
                buf.setSample (1, i, x);
            }
            midi.clear();
            if (b == 0)
                midi = firstMidi;
            proc.processBlock (buf, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                {
                    const float y = buf.getSample (ch, i);
                    if (! std::isfinite (y)) allFinite = false;
                    else peak = std::max (peak, std::abs (y));
                }
        }
        return peak;
    }
};

inline juce::File makeTempDir (const juce::String& name)
{
    auto d = juce::File::getSpecialLocation (juce::File::tempDirectory)
                 .getChildFile ("broken-qa1204-" + name + "-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
    d.createDirectory();
    return d;
}

// ---- AT-123: a WAV header that lies about its length ------------------------------------------
// A canonical 44-byte PCM WAV header whose data chunk claims `dataBytes`, followed by `actual`
// real bytes of audio.
inline juce::MemoryBlock lyingWav (int channels, int bits, juce::uint32 dataBytes, int actual)
{
    juce::MemoryOutputStream out;
    const int bytesPerFrame = channels * bits / 8;
    out.write ("RIFF", 4);
    out.writeInt ((int) (36 + dataBytes));
    out.write ("WAVE", 4);
    out.write ("fmt ", 4);
    out.writeInt (16);
    out.writeShort (1); // PCM
    out.writeShort ((short) channels);
    out.writeInt (48000);
    out.writeInt (48000 * bytesPerFrame);
    out.writeShort ((short) bytesPerFrame);
    out.writeShort ((short) bits);
    out.write ("data", 4);
    out.writeInt ((int) dataBytes);
    for (int i = 0; i < actual; ++i)
        out.writeByte ((char) (bits == 8 ? 128 + (i % 64) : (i % 64)));
    return out.getMemoryBlock();
}

inline void checkHostileSamples (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
    auto dir = makeTempDir ("wav");
    auto write = [&dir] (const juce::String& name, const juce::MemoryBlock& mb)
    {
        auto f = dir.getChildFile (name);
        f.replaceWithData (mb.getData(), mb.getSize());
        return f;
    };
    // the QA files, rebuilt: 446 bytes claiming 0xFFFFFF00 bytes (8-bit mono), and 46 bytes
    // claiming 2^31 bytes (16-bit mono, about 1.07 billion frames)
    const auto claims4g = write ("eightbit-claims-4g.wav", lyingWav (1, 8, 0xFFFFFF00u, 402));
    const auto lyingSize = write ("lying-size.wav", lyingWav (1, 16, 0x80000000u, 2));
    const auto notWav = write ("not-a-wav.wav", juce::MemoryBlock ("just some text, not audio", 25));
    const auto honest = write ("honest.wav", lyingWav (2, 16, 48000u * 4u, 48000 * 4)); // 1 s stereo

    auto timedLoad = [] (broken::BrokenProcessor& p, const juce::File& f, juce::String& err, double& seconds)
    {
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = p.loadSampleFile (f, err);
        seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        return ok;
    };

    auto p = makeProc (AP::wrapperType_VST3);
    juce::String err;
    double s = 0.0;
    // the old loader threw std::bad_alloc here (the whole gate program aborts: that is the red)
    const bool ok4g = timedLoad (*p, claims4g, err, s);
    check (s < 1.0 && (! ok4g || p->getSampleBuffer().size() <= 446),
           tag + " AT-123: a WAV claiming 4 GB of 8-bit frames in 446 bytes loads at most what the file holds, in "
               + juce::String (s, 3) + " s (" + juce::String ((int) p->getSampleBuffer().size()) + " frames)");
    const bool okLie = timedLoad (*p, lyingSize, err, s);
    check (s < 1.0 && (! okLie || p->getSampleBuffer().size() <= 46),
           tag + " AT-123: a 46-byte WAV claiming 1.07 billion frames loads at most what the file holds, in "
               + juce::String (s, 3) + " s (was 3.5 to 6.2 s and about 6 GB)");
    // under the cap, so only the "no more frames than the bytes hold" rule stops it
    const auto smallLie = write ("small-lie.wav", lyingWav (1, 16, 1u << 25, 2)); // claims 16.8 M frames
    const bool okSmall = timedLoad (*p, smallLie, err, s);
    check (! okSmall || p->getSampleBuffer().size() <= 23,
           tag + " AT-123: a 46-byte WAV claiming 16.8 million frames (under the cap) loads at most what the file's 46 bytes can hold ("
               + juce::String ((int) p->getSampleBuffer().size()) + " frames)");
    // a real file over the cap (sparse on disk: header, then one byte 134 MB on)
    {
        const auto big = dir.getChildFile ("over-the-cap.wav");
        const juce::uint32 bytes = (juce::uint32) broken::BrokenProcessor::maxSampleFrames + 48000u;
        {
            juce::FileOutputStream os (big);
            const auto head = lyingWav (1, 8, bytes, 0);
            os.write (head.getData(), head.getSize());
            os.setPosition ((juce::int64) head.getSize() + bytes - 1);
            os.writeByte (0);
        }
        const bool okBig = timedLoad (*p, big, err, s);
        check (! okBig && err.startsWith ("too long"),
               tag + " AT-123: a file over the " + juce::String ((int) (broken::BrokenProcessor::maxSampleFrames >> 20))
                   + " M-frame cap is refused at once (\"" + err + "\", " + juce::String (s, 3) + " s)");
    }
    const bool okText = timedLoad (*p, notWav, err, s);
    check (! okText && err.isNotEmpty() && ! err.contains (dir.getFullPathName()),
           tag + " AT-123: a text file named .wav is refused with a short reason (\"" + err + "\")");
    const bool okHonest = timedLoad (*p, honest, err, s);
    check (okHonest && p->getSampleBuffer().size() == 48000,
           tag + " AT-123: an honest 1 s stereo WAV still loads in full (48000 frames)");

    // the session-restore path (where the QA crash happened): a state naming the lying file
    {
        auto src = makeProc (AP::wrapperType_VST3);
        src->apvts.state.setProperty ("samplePath", claims4g.getFullPathName(), nullptr);
        juce::MemoryBlock state;
        src->getStateInformation (state);
        auto dst = makeProc (AP::wrapperType_VST3);
        const auto t0 = std::chrono::steady_clock::now();
        dst->setStateInformation (state.getData(), (int) state.getSize()); // message thread: loads now
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        // the load must really have happened (not been put off), and taken only what the file holds
        check (dst->getSampleBuffer().size() <= 446 && dst->getSampleName() == claims4g.getFileName(),
               tag + " AT-123: the reopened session loads that sample, at most its 446 bytes' worth ("
                   + juce::String ((int) dst->getSampleBuffer().size()) + " frames)");
        check (secs < 1.0, tag + " AT-123: reopening a session whose sample lies about its length takes "
                               + juce::String (secs, 3) + " s and does not crash the host");
    }
    dir.deleteRecursively();
}

// ---- AT-124: nan in a saved session, a preset, or typed text --------------------------------
inline void checkNonFiniteValues (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
    auto src = makeProc (AP::wrapperType_VST3);
    juce::MemoryBlock state;
    src->getStateInformation (state);
    auto xml = AP::getXmlFromBinary (state.getData(), (int) state.getSize());
    int poisoned = 0;
    for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
    {
        const auto id = e->getStringAttribute ("id");
        if (id == "ws.drive") { e->setAttribute ("value", "nan"); ++poisoned; }
        if (id == "source.pitchmix") { e->setAttribute ("value", "inf"); ++poisoned; }
        if (id == "osc.h03") { e->setAttribute ("value", "-inf"); ++poisoned; }
    }
    check (poisoned == 3, tag + " AT-124: the test state holds nan, inf and -inf");
    juce::MemoryBlock bad;
    AP::copyXmlToBinary (*xml, bad);

    auto p = makeProc (AP::wrapperType_VST3);
    p->setStateInformation (bad.getData(), (int) bad.getSize());
    auto* drive = p->apvts.getParameter ("ws.drive");
    check (std::isfinite (drive->getValue()) && std::abs (drive->getValue() - drive->getDefaultValue()) < 1.0e-6f,
           tag + " AT-124: a session's nan Drive loads as the default (" + juce::String (realOf (*p, "ws.drive"), 2) + " dB)");
    auto* mix = p->apvts.getParameter ("source.pitchmix");
    check (std::abs (mix->getValue() - mix->getDefaultValue()) < 1.0e-6f,
           tag + " AT-124: a session's inf Pitch Mix loads as the default");

    Renderer r { *p };
    r.prepare();
    juce::MidiBuffer note;
    note.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
    const float peak = r.run (20, BROKEN_FX != 0, note);
    check (r.allFinite && peak > 1.0e-4f,
           tag + " AT-124: after that session every output sample is a number, and it sounds (peak "
               + juce::String (peak, 3) + ")");

    // every value nan: the session opens as a fresh instance in that host would (QA's all-nan
    // session opened silent: a nan Source fell to the declared Sample, with nothing loaded)
    {
        auto all = AP::getXmlFromBinary (state.getData(), (int) state.getSize());
        for (auto* e : all->getChildWithTagNameIterator ("PARAM"))
            e->setAttribute ("value", "nan");
        juce::MemoryBlock allBad;
        AP::copyXmlToBinary (*all, allBad);
        auto fresh = makeProc (AP::wrapperType_VST3);
        auto q = makeProc (AP::wrapperType_VST3);
        q->setStateInformation (allBad.getData(), (int) allBad.getSize());
        int differ = 0;
        for (auto* prm : fresh->getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
                if (std::abs (rp->getValue() - q->apvts.getParameter (rp->paramID)->getValue()) > 1.0e-6f)
                    ++differ;
        Renderer rq { *q };
        rq.prepare();
        const float allPeak = rq.run (20, BROKEN_FX != 0, note);
        check (differ == 0 && rq.allFinite && allPeak > 1.0e-4f,
               tag + " AT-124: a session with every value nan opens as a fresh instance (" + juce::String (differ)
                   + " controls differ) and sounds (peak " + juce::String (allPeak, 3) + ")");
    }

    // a preset file (JSON) carrying "nan"
    {
        auto q = makeProc (AP::wrapperType_VST3);
        juce::String err;
        const bool ok = q->loadSnapshotJson (juce::JSON::parse (R"({"params": {"ws.drive": "nan", "dly.mix": "inf"}})"), err);
        auto* d = q->apvts.getParameter ("ws.drive");
        check (ok && std::abs (d->getValue() - d->getDefaultValue()) < 1.0e-6f,
               tag + " AT-124: a preset's nan Drive loads as the default");
    }

    // text from the host (VST3 getParamValueByString, the generic editor): refused, value kept
    {
        auto q = makeProc (AP::wrapperType_VST3);
        int kept = 0, total = 0;
        for (const char* id : { "ws.drive", "source.pitchmix", "osc.h01", "ws.c010", "osc.d020", "flt.cutoff" })
            for (const char* text : { "nan", "NaN", "inf", "-inf", "1e999" })
            {
                auto* prm = q->apvts.getParameter (id);
                const float before = prm->getValue();
                const float v = prm->getValueForText (text);
                ++total;
                if (std::isfinite (v) && std::abs (v - before) < 1.0e-6f) ++kept;
            }
        check (kept == total, tag + " AT-124: nan, inf and 1e999 typed by a host change nothing ("
                                  + juce::String (kept) + " of " + juce::String (total) + ")");
        auto* drive2 = q->apvts.getParameter ("ws.drive");
        check (std::abs (drive2->convertFrom0to1 (drive2->getValueForText ("6.5")) - 6.5f) < 1.0e-4f,
               tag + " AT-124: a real number typed by a host still reads as before (6.5)");
    }
}

// ---- AT-141: a preset sounds the same however you reach it ----------------------------------
inline void checkPresetsLandOnInit (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
    static const juce::StringArray kept { "sample.regstart", "sample.regend", "play.hold", "tape.rec", "tape.flip", "bypass" };
    auto viaInit = makeProc (AP::wrapperType_VST3);
    auto viaOther = makeProc (AP::wrapperType_VST3);
    const auto& entries = viaInit->presets.getEntries();
    juce::String err;
    int presetsChecked = 0, presetsDiffering = 0;
    for (int i = 0; i < (int) entries.size(); ++i)
    {
        if (entries[(size_t) i].isUser) continue;
        viaInit->presets.load (viaInit->presets.indexOf ("00-init"), err);
        viaInit->presets.load (i, err);
        // reach the same preset from a different sound: the preset before it, a dice roll, and
        // the controls RND leaves alone (source, output level, the hand-drawn banks)
        if (i > 0) viaOther->presets.load (i - 1, err);
        viaOther->randomizeParams();
        setReal (*viaOther, "source.mode", 1.0f);
        setReal (*viaOther, "out.level", -9.0f);
        setReal (*viaOther, "osc.d010", -0.5f);
        setReal (*viaOther, "ws.c010", 0.3f);
        viaOther->presets.load (i, err);
        ++presetsChecked;
        int diff = 0;
        for (auto* prm : viaInit->getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
            {
                if (kept.contains (rp->paramID)) continue;
                if (std::abs (rp->getValue() - viaOther->apvts.getParameter (rp->paramID)->getValue()) > 1.0e-6f)
                {
                    if (diff < 3)
                        std::cout << "  " << entries[(size_t) i].name << ": " << rp->paramID << " depends on the way in\n";
                    ++diff;
                }
            }
        if (diff > 0) ++presetsDiffering;
    }
    check (presetsChecked > 10 && presetsDiffering == 0,
           tag + " AT-141: every factory preset sets every parameter, whichever sound came before ("
               + juce::String (presetsDiffering) + " of " + juce::String (presetsChecked) + " differ)");

    // the latches and the sample region survive a preset change. Call (2026-12-05): the
    // latches are kept even when the preset lists them (01 Start Here lists play.hold 0,
    // 01 Ringing Drive lists bypass 0).
    auto p = makeProc (AP::wrapperType_VST3);
    setReal (*p, "play.hold", 1.0f);
    setReal (*p, "bypass", 1.0f);
    setReal (*p, "sample.regstart", 0.3f);
    const int one = p->presets.indexOf (BROKEN_FX ? "01-ringing-drive" : "01-start-here");
    const bool ok = one >= 0 && p->presets.load (one, err);
    check (ok && realOf (*p, "play.hold") > 0.5f && realOf (*p, "bypass") > 0.5f
              && std::abs (realOf (*p, "sample.regstart") - 0.3f) < 1.0e-4f,
           tag + " AT-141: stepping presets keeps a latched PLAY, bypass and the sample region");
}

// ---- AT-139 / AT-140: the host's reset, and MIDI all-notes-off / all-sound-off ---------------
inline void checkResetSilences (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
#if BROKEN_FX
    // AT-140: 220 Hz in, then reset(), then silence in: nothing from before the reset comes out
    // (QA measured 0.46 in the first 10 ms and 89 ms above -60 dB, identical with and without reset)
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        setReal (*p, "dly.mix", 0.5f);  // a delay tail too: reset must clear it, not only the input stage
        setReal (*p, "dly.fb", 0.6f);
        Renderer r { *p };
        r.prepare();
        const float playing = r.run (200, true);
        p->reset();
        const float after = r.run (100, false);
        check (playing > 0.05f && after < 1.0e-5f,
               tag + " AT-140: after the host's reset no old audio plays (playing " + juce::String (playing, 3)
                   + ", after reset " + juce::String (after, 7) + ")");
        // control: without the reset the tail does play, so the check above can fail
        auto q = makeProc (AP::wrapperType_AudioUnit);
        setReal (*q, "dly.mix", 0.5f);
        setReal (*q, "dly.fb", 0.6f);
        Renderer rq { *q };
        rq.prepare();
        rq.run (200, true);
        check (rq.run (100, false) > 0.01f, tag + " AT-140 control: without a reset the old audio does ring on");
    }
    // reset while bypassed: the bypass delay line must not replay the old input either
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        Renderer r { *p };
        r.prepare();
        setReal (*p, "bypass", 1.0f);
        r.run (40, true);
        p->reset();
        check (r.run (20, false) < 1.0e-6f, tag + " AT-140: a reset while bypassed clears the bypass delay too");
    }
#else
    juce::MidiBuffer on;
    on.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
    auto held = [] (broken::BrokenProcessor& p, Renderer& r, const juce::MidiBuffer& first)
    {
        juce::ignoreUnused (p);
        r.prepare();
        return r.run (200, false, first);
    };

    // AT-139: the QA steps. 200 blocks of note 60, then the stop, then 100 blocks
    struct Stop { const char* name; int cc; bool reset; };
    for (const Stop s : { Stop { "all notes off (123)", 123, false },
                          Stop { "all sound off (120)", 120, false },
                          Stop { "the host's reset", -1, true } })
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        Renderer r { *p };
        const float playing = held (*p, r, on);
        juce::MidiBuffer stop;
        if (s.cc > 0) stop.addEvent (juce::MidiMessage::controllerEvent (1, s.cc, 0), 0);
        if (s.reset) p->reset();
        r.run (50, false, stop);              // the release (amp R 0.15 s) rings out in here
        const float after = r.run (50, false); // 0.53 to 1.07 s after the stop
        check (playing > 0.05f && after < 1.0e-4f,
               tag + " AT-139: " + s.name + " ends a held note (playing " + juce::String (playing, 3)
                   + ", 0.5 s later " + juce::String (after, 6) + "; was 0.65 after 1.07 s)");
    }
    // all sound off is immediate: nothing after its position in the block
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        Renderer r { *p };
        held (*p, r, on);
        juce::MidiBuffer stop;
        stop.addEvent (juce::MidiMessage::allSoundOff (1), 0);
        const float next = r.run (1, false, stop);
        check (next < 1.0e-6f, tag + " AT-139: all sound off silences at once (" + juce::String (next, 7) + ")");
    }
    // a note-on later in the same block as the panic still sounds
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        Renderer r { *p };
        held (*p, r, on);
        juce::MidiBuffer stopThenNote;
        stopThenNote.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        stopThenNote.addEvent (juce::MidiMessage::noteOn (1, 64, 0.8f), 256);
        r.run (50, false, stopThenNote);
        check (r.run (10, false) > 0.05f, tag + " AT-139: a note played after the panic in the same block still sounds");
    }
    // a latched PLAY is the user's own hold: it sounds again after a reset
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        setReal (*p, "play.hold", 1.0f);
        Renderer r { *p };
        r.prepare();
        r.run (20, false);
        p->reset();
        r.run (5, false);
        check (r.run (10, false) > 0.05f, tag + " AT-139: a latched PLAY keeps sounding after the host's reset");
    }
    // ... and after a DAW's MIDI panic (CC 123, CC 120), which the reset path above does not cover
    for (const bool soundOff : { false, true })
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        setReal (*p, "play.hold", 1.0f);
        Renderer r { *p };
        r.prepare();
        r.run (20, false);
        juce::MidiBuffer panic;
        panic.addEvent (soundOff ? juce::MidiMessage::allSoundOff (1) : juce::MidiMessage::allNotesOff (1), 0);
        r.run (1, false, panic);
        r.run (300, false); // 3.2 s: past any All Notes Off release tail
        check (r.run (10, false) > 0.05f, tag + " AT-139: a latched PLAY keeps sounding after "
                                              + (soundOff ? "All Sound Off (CC 120)" : "All Notes Off (CC 123)"));
    }
    // the TAPE take is never lost to a reset (AU hosts reset on every transport stop)
    {
        auto p = makeProc (AP::wrapperType_AudioUnit);
        Renderer r { *p };
        r.prepare();
        setReal (*p, "tape.rec", 1.0f);
        r.run (40, false, on);
        setReal (*p, "tape.rec", 0.0f);
        r.run (2, false);
        const auto before = p->getLatestTakeLength();
        p->reset();
        r.run (2, false);
        check (before > 0 && p->getLatestTakeLength() == before,
               tag + " AT-139: the TAPE take survives the host's reset (" + juce::String ((int) before) + " samples)");
    }
#endif
}

// ---- AT-125: SAVE never silently replaces a USER preset --------------------------------------
inline void checkPresetSave (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
    auto dir = makeTempDir ("presets");
    broken::PresetManager::setUserDirectoryForTesting (dir);
    {
        auto p = makeProc (AP::wrapperType_VST3);
        auto& pm = p->presets;
        juce::String err;
        setReal (*p, "ws.drive", 20.0f);
        check (pm.saveUser ("my sound", err), tag + " AT-125: the first SAVE as \"my sound\" works");
        const auto first = dir.getChildFile ("my sound.json").loadFileAsString();
        setReal (*p, "ws.drive", 5.0f);
        const bool second = pm.saveUser ("my sound", err);
        check (! second && err.contains ("already exists")
                   && dir.getChildFile ("my sound.json").loadFileAsString() == first,
               tag + " AT-125: a second SAVE as \"my sound\" is refused and the first preset is untouched (\"" + err + "\")");
        check (pm.userPresetExists ("  my sound ") && pm.uniqueUserName ("my sound") == "my sound 2",
               tag + " AT-125: SAVE knows the name is taken and offers \"my sound 2\"");
        check (pm.saveUser ("my sound", err, true) && dir.getChildFile ("my sound.json").loadFileAsString() != first,
               tag + " AT-125: replacing it after saying yes works");
        const int cur = pm.getCurrentIndex();
        check (cur >= 0 && pm.overwriteUser (cur, err), tag + " AT-125: the ... menu's Overwrite still overwrites");

        // a USER preset named like a factory one becomes the current preset, not the factory one
        const juce::String factoryName = BROKEN_FX ? "01-ringing-drive" : "01-start-here";
        check (pm.saveUser (factoryName, err), tag + " AT-125: a USER preset may share a factory name");
        const int now = pm.getCurrentIndex();
        check (now >= 0 && pm.getEntries()[(size_t) now].isUser,
               tag + " AT-125: after saving it, the current preset is the USER one (the box showed the factory one)");
    }
    broken::PresetManager::setUserDirectoryForTesting ({});
    dir.deleteRecursively();
}

// ---- AT-162: the name SAVE offers counts up ("my sound 2", "my sound 3") ---------------------
inline void checkSuggestedName (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
    auto dir = makeTempDir ("names");
    broken::PresetManager::setUserDirectoryForTesting (dir);
    {
        auto p = makeProc (AP::wrapperType_VST3);
        auto& pm = p->presets;
        juce::String err;
        // SAVE with the offered name, `times` over, and report every name offered on the way
        const auto saveOffered = [&] (int times)
        {
            juce::StringArray offered;
            for (int i = 0; i < times; ++i)
            {
                offered.add (pm.suggestedUserName());
                if (! pm.saveUser (offered[offered.size() - 1], err)) offered.add ("SAVE REFUSED: " + err);
            }
            return offered.joinIntoString (" | ");
        };
        const auto offeredAfterSaving = [&] (const juce::String& name)
        {
            return pm.saveUser (name, err) ? pm.suggestedUserName() : "SAVE REFUSED: " + err;
        };

        const auto names = saveOffered (4);
        check (names == "my sound | my sound 2 | my sound 3 | my sound 4",
               tag + " AT-162: pressing SAVE again and again counts up (" + names + ")");
        const auto five = offeredAfterSaving ("take 5");
        check (five == "take 6", tag + " AT-162: after \"take 5\" SAVE offers \"take 6\" (" + five + ")");
        const auto year = offeredAfterSaving ("winter 2026");
        check (year == "winter 2026 2", tag + " AT-162: a year in a name is not counted up (" + year + ")");
        const auto zero = offeredAfterSaving ("hit 07");
        check (zero == "hit 07 2", tag + " AT-162: a number written with a leading zero is left alone (" + zero + ")");
        const auto digits = offeredAfterSaving ("808");
        check (digits == "808 2", tag + " AT-162: a name that is only a number is left alone (" + digits + ")");

        const juce::String factoryName = BROKEN_FX ? "01-ringing-drive" : "01-start-here";
        int factory = -1;
        for (size_t i = 0; i < pm.getEntries().size(); ++i)
            if (! pm.getEntries()[i].isUser && pm.getEntries()[i].name == factoryName) factory = (int) i;
        const bool loaded = factory >= 0 && pm.load (factory, err);
        const auto fromFactory = pm.suggestedUserName();
        check (loaded && fromFactory == factoryName + " 2",
               tag + " AT-162: from a factory preset SAVE offers its name with a 2 (" + fromFactory + ")");
    }
    broken::PresetManager::setUserDirectoryForTesting ({});
    dir.deleteRecursively();
}

// ---- AT-129: a dragged TAPE take lives in a folder macOS does not empty ---------------------
inline void checkTakesFolder (const Check& check)
{
    const juce::String tag = BROKEN_FX ? "Broken FX" : "Broken";
    auto root = makeTempDir ("takes");
    const auto music = root.getChildFile ("Music");
    const auto temp = root.getChildFile ("T");
    music.createDirectory();
    temp.createDirectory();
    const auto d = broken::BrokenProcessor::takesDirectory (music, temp);
    check (d == music.getChildFile ("ZQ SFX").getChildFile (tag + " Takes") && d.isDirectory(),
           tag + " AT-129: a dragged take goes to Music/ZQ SFX/" + tag + " Takes (was the temporary folder)");
    // a Music folder that cannot hold a folder (here: it is a file) falls back to the temporary one
    const auto blocked = root.getChildFile ("NotAFolder");
    blocked.replaceWithText ("x");
    const auto f = broken::BrokenProcessor::takesDirectory (blocked, temp);
    check (f == temp.getChildFile ("Broken Takes") && f.isDirectory(),
           tag + " AT-129: when that folder cannot be made, the take still drags out from the temporary folder");
    root.deleteRecursively();
}

inline void runAll (const Check& check)
{
    checkHostileSamples (check);
    checkNonFiniteValues (check);
    checkPresetsLandOnInit (check);
    checkResetSilences (check);
    checkPresetSave (check);
    checkSuggestedName (check);
    checkTakesFolder (check);
}
} // namespace qa1204
