#pragma once
// The whole instrument, JUCE-free: 6 voices, note allocation (mono last-note / poly /
// unison), the global tail (SamplerColour → TapeBuffer tap → output level), and the
// FX-mode free-run path. Single audio thread assumed.

#include <array>
#include <atomic>
#include <cmath>
#include <vector>
#include <algorithm>
#include "Voice.h"
#include "SamplerColour.h"
#include "TapeBuffer.h"
#include "Waves.h"
#include "ModTable.h"

namespace broken::dsp
{
struct EngineParams
{
    VoiceParams voice;
    float inTrimDb = 0.0f;
    int   voiceMode = 0;        // 0 Mono, 1 Poly
    bool  retrigger = true;
    bool  unison = false;
    float spreadCents = 12.0f;
    int   colourMode = 1;       // 0 Off, 1 12bit, 2 8bit
    float colourRate = 44100.0f;
    bool  tapeRec = false;
    bool  tapeFlip = false;     // edge-detected here
    float chainMix = 1.0f;      // global wet/dry, 1 = full wet (bit-exact)
    float outLevelDb = 0.0f;
};

struct NoteEvent
{
    // Note (on/off for `note`), or a MIDI panic at this sample position (AT-139):
    // AllNotesOff (controller 123) releases every voice as a note-off would, so tails ring
    // out; AllSoundOff (controller 120) silences everything at once (Engine::reset).
    enum Kind { Note = 0, AllNotesOff = 1, AllSoundOff = 2 };

    int samplePos = 0;
    bool on = false;
    int note = 60;
    float velocity = 1.0f;
    int kind = Note;
};

// single-writer tap ring for the tuners: audio thread pushes, GUI copies the most
// recent window. Display-grade — relaxed atomics are all the ordering it needs.
struct TapRing
{
    static constexpr int size = 8192;
    std::array<float, size> data {};
    std::atomic<int> widx { 0 };

    void push (float x)
    {
        const int i = widx.load (std::memory_order_relaxed);
        data[(size_t) i] = x;
        widx.store ((i + 1) % size, std::memory_order_relaxed);
    }

    void copyLatest (float* dst, int n) const
    {
        int start = widx.load (std::memory_order_relaxed) - n;
        while (start < 0) start += size;
        for (int i = 0; i < n; ++i)
            dst[i] = data[(size_t) ((start + i) % size)];
    }
};

class Engine
{
public:
    static constexpr int numVoices = 6;
    // held-note stack cap (docs/DSP-NOTES.md §9): the vector is reserve()'d to this size
    // and never allowed to grow past it, so a 33rd simultaneously-held key can never
    // trigger a reallocation on the audio thread — it drops the oldest held note instead.
    static constexpr size_t maxHeld = 32;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& v : voices) v.prepare (sampleRate);
        colour.prepare (sampleRate);
        tape.prepare (sampleRate);
        heldNotes.clear();
        heldNotes.reserve (maxHeld);
        prevFlip = false;
    }

    // Silence: every voice stops at once and every tail (delay, resonator, filter, the
    // Input stages' delay lines, COLOUR's hold) is cleared, and the held-note stack empties.
    // The TAPE takes, the sample and the parameters stay: an AU host resets on every
    // transport stop, which must never cost the user a take (AT-139, AT-140).
    // Allocation-free; audio thread (or whoever owns process()).
    void reset() noexcept
    {
        for (auto& v : voices) v.reset();
        colour.reset();
        heldNotes.clear(); // keeps its reserved capacity
        // mixCur is left alone: a CC 120 mid-block lands inside process()'s MIX ramp, and
        // snapping it here would push the ramp past its target for the rest of the block.
    }

    // Controller 123: every sounding voice goes to its release, as a note-off would.
    void allNotesOff() noexcept
    {
        heldNotes.clear();
        for (auto& v : voices) v.noteOff();
    }

    void setSampleData (const float* d, size_t n, double dsr)
    {
        sampleData = d; sampleLen = n; sampleSr = dsr;
    }

    // Table mod source (DSP-NOTES §2a "Table"): the 4096-entry table (dsp::modTableSize)
    // every voice reads. Built OFF the audio thread by ModTableBuilder (ModTable.h) and
    // handed over through a ModTableExchange; the caller passes the slot it acquired this
    // block. Null = no table yet (the Table source then reads silence).
    void setModTable (const float* table) { modTablePtr = table; }

    // Broken FX: run the Input source's FM stage at a constant, reportable latency
    // (InputVarispeed::setFixedLatency, DSP-NOTES §14a). Instrument: off (default).
    void setInputFixedLatency (bool fixed)
    {
        for (auto& v : voices) v.setInputFixedLatency (fixed);
    }

    void applyParams (const EngineParams& p)
    {
        ep = p;
        const bool freeRun = (p.voice.sourceMode == SourceEngine::Input);
        const float comp = p.unison ? 1.0f / std::sqrt ((float) numVoices) : 1.0f;

        for (int i = 0; i < numVoices; ++i)
        {
            auto& v = voices[(size_t) i];
            v.applyParams (p.voice);
            v.setSampleData (sampleData, sampleLen, sampleSr);
            v.setTapeData (tape.activeData(), tape.activeLength(), tape.sampleRateOfContent());
            v.setModTable (modTablePtr, modTablePtr != nullptr ? modTableSize : 0);
            v.setFreeRun (freeRun);
            v.setGainComp (comp);
            v.setDetuneSemis (p.unison
                ? (p.spreadCents / 100.0f) * ((numVoices > 1 ? 2.0f * i / (numVoices - 1) : 0.0f) - 1.0f)
                : 0.0f);
        }

        colour.setMode (p.colourMode);
        colour.setRateHz (p.colourRate);

        if (p.tapeRec && ! tape.isRecording()) tape.startRec();
        if (! p.tapeRec && tape.isRecording()) tape.stopRec();
        if (p.tapeFlip && ! prevFlip) tape.flip(); // rising edge only
        prevFlip = p.tapeFlip;

        inGain  = std::pow (10.0f, p.inTrimDb / 20.0f);
        outGain = std::pow (10.0f, p.outLevelDb / 20.0f);
        mixTarget = p.chainMix;
    }

    // interleaved-free mono processing: input may be null (instrument mode)
    void process (const float* inMono, float* outMono, int numSamples,
                  const NoteEvent* events, int numEvents)
    {
        int ev = 0;
        // MIX ramps linearly across the block; snapped to target below so steady-state
        // 1.0f stays exactly 1.0f (the unity-null contract, DSP-NOTES §12b)
        const float mixStep = numSamples > 0 ? (mixTarget - mixCur) / (float) numSamples : 0.0f;
        for (int n = 0; n < numSamples; ++n)
        {
            while (ev < numEvents && events[ev].samplePos <= n)
            {
                handleEvent (events[ev]);
                ++ev;
            }

            const float input = inMono != nullptr ? inMono[n] * inGain : 0.0f;

            float sum = 0.0f, dry = 0.0f;
            const bool freeRun = (ep.voice.sourceMode == SourceEngine::Input);
            if (freeRun)
            {
                sum = voices[0].render (input); // FX mode is forced-mono (DESIGN §2)
                dry = voices[0].getLastDrySample();
            }
            else
            {
                for (auto& v : voices)
                    if (v.isActive())
                    {
                        sum += v.render (0.0f);
                        dry += v.getLastDrySample();
                    }
            }

            mixCur += mixStep;
            // blend before COLOUR/OUT so they act on the result; at mix==1 this is
            // bit-exact wet
            const float pre = (1.0f - mixCur) * dry + mixCur * sum;
            float y = colour.processSample (pre);
            tape.writeMasterSample (y);
            outMono[n] = y * outGain;

            // tuner taps: A = what enters the mangle (monitor voice's source),
            // B = what leaves the chain. A stale/inactive voice pushes silence so the
            // IN tuner dims instead of freezing on an old reading.
            auto& mv = voices[(size_t) monitorVoice];
            tapIn.push (freeRun || mv.isActive() ? mv.getLastSourceSample() : 0.0f);
            tapOut.push (y);
        }
        mixCur = mixTarget; // kill float drift from the per-sample ramp
    }

    TapeBuffer& getTape() { return tape; }

    // most recently triggered voice's read position, for the editor's live playhead
    float getPlayhead01() const { return voices[(size_t) monitorVoice].getPlayhead01(); }

    const TapRing& tunerTapIn() const  { return tapIn; }
    const TapRing& tunerTapOut() const { return tapOut; }

private:
    void handleEvent (const NoteEvent& e)
    {
        if (e.kind == NoteEvent::AllNotesOff) { allNotesOff(); return; }
        if (e.kind == NoteEvent::AllSoundOff) { reset(); return; }
        if (ep.unison)      handleUnison (e);
        else if (ep.voiceMode == 0) handleMono (e);
        else                handlePoly (e);
    }

    void handleMono (const NoteEvent& e)
    {
        auto& v = voices[0];
        if (e.on)
        {
            // cap at maxHeld: never reallocate on the audio thread (docs/DSP-NOTES.md §9)
            if (heldNotes.size() >= maxHeld)
                heldNotes.erase (heldNotes.begin());
            heldNotes.push_back ({ e.note, e.velocity });
            v.noteOn (e.note, e.velocity, 1, ep.retrigger || ! v.isActive());
            monitorVoice = 0;
        }
        else
        {
            heldNotes.erase (std::remove_if (heldNotes.begin(), heldNotes.end(),
                                             [&] (const Held& h) { return h.note == e.note; }),
                             heldNotes.end());
            if (heldNotes.empty())
                v.noteOff();
            else // last-note priority: fall back to the most recent still-held note
                v.noteOn (heldNotes.back().note, heldNotes.back().velocity, 1, false);
        }
    }

    void handlePoly (const NoteEvent& e)
    {
        if (e.on)
        {
            int idx = -1;
            for (int i = 0; i < numVoices; ++i)
                if (! voices[(size_t) i].isActive()) { idx = i; break; }
            if (idx < 0) { idx = stealCursor; stealCursor = (stealCursor + 1) % numVoices; }
            voices[(size_t) idx].noteOn (e.note, e.velocity, (uint32_t) (idx + 1), true);
            monitorVoice = idx;
        }
        else
        {
            for (auto& v : voices)
                if (v.isActive() && v.currentNote() == e.note)
                    v.noteOff();
        }
    }

    void handleUnison (const NoteEvent& e)
    {
        // unison overrides poly: all voices stack one note (mono-style last-note logic)
        if (e.on)
        {
            // cap at maxHeld: never reallocate on the audio thread (docs/DSP-NOTES.md §9)
            if (heldNotes.size() >= maxHeld)
                heldNotes.erase (heldNotes.begin());
            heldNotes.push_back ({ e.note, e.velocity });
            for (int i = 0; i < numVoices; ++i)
                voices[(size_t) i].noteOn (e.note, e.velocity, (uint32_t) (i + 1),
                                           ep.retrigger || ! voices[(size_t) i].isActive());
            monitorVoice = 0;
        }
        else
        {
            heldNotes.erase (std::remove_if (heldNotes.begin(), heldNotes.end(),
                                             [&] (const Held& h) { return h.note == e.note; }),
                             heldNotes.end());
            if (heldNotes.empty())
                for (auto& v : voices) v.noteOff();
            else
                for (int i = 0; i < numVoices; ++i)
                    voices[(size_t) i].noteOn (heldNotes.back().note, heldNotes.back().velocity,
                                               (uint32_t) (i + 1), false);
        }
    }

    struct Held { int note; float velocity; };

    std::array<Voice, numVoices> voices;
    SamplerColour colour;
    TapeBuffer tape;
    TapRing tapIn, tapOut;
    EngineParams ep;
    std::vector<Held> heldNotes;

    const float* sampleData = nullptr;
    size_t sampleLen = 0;
    double sampleSr = 48000.0;
    const float* modTablePtr = nullptr; // owned by the caller's ModTableExchange

    double sr = 48000.0;
    float inGain = 1.0f, outGain = 1.0f;
    float mixTarget = 1.0f, mixCur = 1.0f; // init 1.0 = default, no first-block ramp
    bool prevFlip = false;
    int stealCursor = 0;
    int monitorVoice = 0;
};
} // namespace broken::dsp
