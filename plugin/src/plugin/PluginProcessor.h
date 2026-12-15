#pragma once
// Deliberately free of JucePlugin_* macros so the identical translation unit
// builds inside the plugin targets AND the broken_cli console app.

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <juce_audio_processors/juce_audio_processors.h>
#include <zqsfx_ui/audio/ActivityFlag.h> // House resting displays (audio_basics only, no GUI)
#include "Params.h"
#include "PresetManager.h"
#include "dsp/Engine.h"

namespace broken
{
class BrokenProcessor : public juce::AudioProcessor,
                        private juce::Timer
{
public:
    BrokenProcessor();
    ~BrokenProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    // The host's reset (an AU host calls it on every transport stop and jump; VST3 when
    // processing stops): every sounding note and every tail (delay, resonator, the FX
    // input stage, the bypass delay) is silenced, so nothing from before the stop plays
    // after it (AT-139, AT-140). The TAPE takes, the sample and the parameters are kept.
    // Any thread: it only raises a flag that the next processBlock acts on, because the
    // AU wrapper calls it without the callback lock. Allocation-free.
    void reset() override { resetPending.store (true, std::memory_order_release); }
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

#if BROKEN_FX
    const juce::String getName() const override { return "Broken FX"; }
    // effect build: always fed from the track, never note-triggered (DESIGN split spec)
    bool acceptsMidi() const override  { return false; }
#else
    const juce::String getName() const override { return "Broken"; }
    bool acceptsMidi() const override  { return true; }
#endif
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // delay max is 2 s, but res.fb 0.995 / dly.fb 0.9 ring far longer; hosts use this
    // to size bounce/freeze tails, so err generous (v0.23)
    double getTailLengthSeconds() const override { return 10.0; }
    // hosts bind their bypass control here; processBlock honours it with a 25 ms
    // crossfade to true input pass-through (DSP-NOTES 12b)
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    // Public so the CLI can prove the legacy-tag migration; setStateInformation calls it.
    void restoreFromXml (juce::XmlElement& xml);
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Snapshot I/O shared by editor and CLI: JSON {"params": {"<id>": <real value>, ...}}.
    // Every preset is applied on top of Init (AT-141): each parameter ends at the value the
    // file lists, else at its declared Params.h default with the wrapper's context default
    // over it (contextDefaults), so a preset sounds the same whichever preset came before.
    // Kept as they are unless the file lists them: the sample region markers (they belong
    // to the loaded sample). Always kept, even when listed: the performance latches
    // play.hold, tape.rec, tape.flip and bypass (stepping presets must not stop a latched
    // PLAY, end a TAPE recording or un-bypass the effect). Each parameter is set once,
    // straight to its final value. A non-finite listed value (nan,
    // inf) counts as unlisted (AT-124). The "reset": true key of the 00 Init files is
    // accepted and no longer needed.
    bool loadSnapshotJson (const juce::var& parsed, juce::String& errorOut);
    juce::var snapshotToJson() const;

    // mono-summed sample import for Sample/Cycle modes (editor drag-drop + CLI --sample).
    // Message thread (or the CLI's main thread). Reads and decodes the file WITHOUT the
    // callback lock, then hands the finished buffer to the audio thread through an atomic
    // pointer (adopted at the top of the next processBlock or prepareToPlay); the buffer it
    // replaces is freed later on this thread, never on the audio thread.
    // errorOut is a short reason without the path ("not an audio file Broken can read"). A
    // WAV or AIFF header is never trusted for more frames than the file's bytes can hold,
    // and no file over maxSampleFrames is read (AT-123: a header claiming 4 billion frames
    // crashed the host; one claiming 1 billion froze it for 4 to 6 s and took 6 GB).
    bool loadSampleFile (const juce::File& file, juce::String& errorOut);
    static constexpr juce::int64 maxSampleFrames = (juce::int64) 1 << 27; // 512 MB of float; 46.6 min at 48 kHz

    // Table mod source: rebuild the OSCILLATOR-shape table from the current parameters if
    // they changed, off the audio thread. A 60 Hz message-thread timer calls this in a
    // host; prepareToPlay calls it; tools without a message loop (broken_cli, the gates)
    // call it after changing parameters. Any non-audio thread.
    void syncModTable();

    // GUI support: message-thread reads for the waveform display and output meter
    const std::vector<float>& getSampleBuffer() const
    {
        static const std::vector<float> none;
        return displaySample != nullptr ? displaySample->data : none;
    }

    // ---- what the GUI should DRAW -------------------------------------------------
    // In Tape mode the engine plays the tape take, not the loaded sample, so drawing
    // sampleBuf there showed one thing while you heard another (and region drags landed
    // on a waveform you could not see). These return the buffer that is actually sounding.
    // Call refreshDisplaySource() from the GUI's timer first; it is message-thread only.
    void refreshDisplaySource()
    {
        const bool tape = engine.getTape().activeLength() > 0
                       && apvts.getRawParameterValue ("source.mode") != nullptr
                       && (int) apvts.getRawParameterValue ("source.mode")->load() == 5;
        if (tape)
        {
            engine.getTape().copyActiveTo (tapeSnapshot);
            tapeSnapshotSr = engine.getTape().sampleRateOfContent();
        }
        else tapeSnapshot.clear();
        showingTape = tape;
    }
    bool isShowingTape() const { return showingTape; }
    const std::vector<float>& getDisplayBuffer() const
    {
        return showingTape ? tapeSnapshot : getSampleBuffer();
    }
    // the FILE's native rate for time readouts follows the shown buffer too
    juce::String getDisplayName() const
    {
        return showingTape ? juce::String ("TAPE TAKE") : sampleName;
    }
    double getDisplaySr() const { return showingTape ? tapeSnapshotSr : getSampleFileSr(); }
    double getSampleFileSr() const // the FILE's native rate, for time readouts
    {
        return displaySample != nullptr ? displaySample->sr : 48000.0;
    }
    juce::String getSampleName() const { return sampleName; }
    bool isTapeRecording() { return engine.getTape().isRecording(); }
    size_t getTapeLength() { return engine.getTape().activeLength(); }
    size_t getLatestTakeLength() { return engine.getTape().latestLength(); } // SAVE/drag source
    float getPlayhead01() const { return engine.getPlayhead01(); }
    bool isSampleMissing() const { return sampleMissing; }

    // tuner taps (display-grade): copy the latest n samples of the chosen tap
    void copyTunerTap (bool postChain, float* dst, int n) const
    {
        (postChain ? engine.tunerTapOut() : engine.tunerTapIn()).copyLatest (dst, n);
    }

    // one-press nearest-note lock (docs/DSP-NOTES.md §15); returns false when the IN
    // tap has no confident pitch
    bool applyTuneLock();

    // RND (DSP-NOTES §12b): randomizes every automatable param except the source itself,
    // output level, bypass, the transport latches, and the hand-drawn point banks; hot
    // params draw in reduced ranges so a roll can be ugly but never damaging. Message
    // thread only (setValueNotifyingHost is the sanctioned path).
    void randomizeParams();
    void undoRandomize();     // restores the exact pre-RND state
    bool hasRandomUndo() const { return hasRandomUndoState; }
    // Output meter hand-off: the audio thread keeps the LOUDEST output peak (linear) since the
    // meter last read it; the meter takes it with takeOutputPeak() and does its own fall. A
    // held peak, not a decaying one, so a meter that wakes from resting up to 250 ms late still
    // shows a short one-shot at its true level (b33p's finding, AT-30). Lock-free.
    float takeOutputPeak() noexcept { return outPeakHold.exchange (0.0f, std::memory_order_relaxed); }
    void noteOutputPeak (float linearPeak) noexcept
    {
        float cur = outPeakHold.load (std::memory_order_relaxed);
        while (linearPeak > cur && ! outPeakHold.compare_exchange_weak (cur, linearPeak, std::memory_order_relaxed)) {}
    }
    // House resting displays: processBlock notes every block's louder of input and output
    // peak (lock-free counter); the live-sound displays' RestClocks read it to rest after 2 s
    // below -80 dBFS. Input counts too, so Broken FX's input tuner stays awake on a loud
    // input even while the chain's output is silent.
    zqsfx::ui::ActivityFlag activity;

private:
    std::atomic<float> outPeakHold { 0.0f };
    static_assert (std::atomic<float>::is_always_lock_free, "the meter hand-off must be lock-free");
public:

    // Note events dropped this session because a block carried more than
    // maxNoteEventsPerBlock note-ons/offs (a MIDI storm): `events` is reserve()'d once in
    // prepareToPlay and never allowed to grow past that in processBlock (growth would
    // allocate on the audio thread). Exposed so a host/GUI/diagnostic can surface it;
    // Broken's panel does not currently display it.
    int getDroppedNoteEventCount() const { return droppedNoteEvents.load (std::memory_order_relaxed); }

    // writes the latest complete tape take as a 24-bit WAV (mono; the FX build writes its
    // matched stereo pair) -- the era's design-then-export step. Copies the take without
    // the callback lock (TapeBuffer's seqlock), then writes the file.
    bool saveTapeToFile (const juce::File& file, juce::String& errorOut);

    // Where a TAPE take dragged out of the panel is written (AT-129): ~/Music/ZQ SFX/<product>
    // Takes (product: Broken or Broken FX), a folder macOS never empties, so a DAW that links
    // to the dropped file (Reaper's and Live's usual setting) still finds it next week. If
    // that folder cannot be made (a sandboxed host), the system temporary folder, as before.
    // `musicDir` and `tempDir` are parameters so the gate can point them at temp folders.
    static juce::File takesDirectory (const juce::File& musicDir, const juce::File& tempDir);
    static juce::File takesDirectory()
    {
        return takesDirectory (juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                               juce::File::getSpecialLocation (juce::File::tempDirectory));
    }

    juce::AudioProcessorValueTreeState apvts;
    PresetManager presets { *this };

private:
    void timerCallback() override;
    // the wrapper-keyed fresh-instance default (constructor and preset loads share it):
    // the (id, real value) pairs, and their application to the parameters
    std::vector<std::pair<juce::String, float>> contextDefaults() const;
    void applyContextDefaults();
    // AT-124: every PARAM value in a saved state that is not a finite number becomes the
    // parameter's default before the state is adopted
    void replaceNonFiniteParamValues (juce::ValueTree& state) const;
    // AT-139/140: everything reset() promises, run at the top of processBlock
    void resetSoundingState() noexcept;
    std::atomic<bool> resetPending { false }; // set by reset(), consumed by processBlock
    void adoptPendingSample() noexcept; // audio thread / prepareToPlay only
    void collectRetiredSamples();       // message thread only

    dsp::EngineParams gatherParams() const;
    float p (const char* id) const { return cached.at (id)->load(); }
    // ids for the indexed parameter banks, built once so gatherParams never formats
    // strings on the audio thread
    std::array<std::string, 64> harmIds;
    std::array<std::string, 128> drawIds;
    std::array<std::string, 128> curveIds;

    // FX build: true stereo, two independently-parameterised engines (DESIGN split spec
    // item 2). `engine` stays the name used everywhere else in this header (tape, tuner
    // taps, playhead) and is the L/primary channel; `engineR` is the R channel, prepared
    // and parameterised identically every block so a mono input produces bit-identical
    // L/R output. The instrument build keeps the single mono `engine` unchanged.
    dsp::Engine engine;
#if BROKEN_FX
    dsp::Engine engineR;
#endif
    std::vector<float> monoIn, monoOut;
#if BROKEN_FX
    std::vector<float> monoInR, monoOutR, monoOutMix; // monoOutMix: used only for a mono output bus
#endif
    // Capped at maxNoteEventsPerBlock and never allowed to grow past that in processBlock,
    // so a MIDI storm cannot trigger a reallocation on the audio thread. `chunkEvents` is
    // the per-chunk re-slice used when a host hands us a block bigger than samplesPerBlock
    // (see processBlock's chunk loop, the same pattern used in other ZQ SFX products).
    static constexpr size_t maxNoteEventsPerBlock = 256;
    std::vector<dsp::NoteEvent> events;
    std::vector<dsp::NoteEvent> chunkEvents;
    std::atomic<int> droppedNoteEvents { 0 };

    // ---- loaded sample, handed to the audio thread without a lock ----------------------
    // Every SampleSlot is owned by sampleSlots (message thread). loadSampleFile publishes a
    // new slot through pendingSample; the audio thread exchanges it out, points the engines
    // at it and stores its seq in audioSampleSeq. collectRetiredSamples() then frees, on
    // the message thread, every slot older than the one the audio thread now uses.
    struct SampleSlot
    {
        std::vector<float> data;
        double sr = 48000.0;
        std::uint64_t seq = 0;
    };
    std::vector<std::unique_ptr<SampleSlot>> sampleSlots; // message thread
    SampleSlot* displaySample = nullptr;                  // message thread: newest loaded
    std::uint64_t nextSampleSeq = 1;                      // message thread
    std::atomic<SampleSlot*> pendingSample { nullptr };
    std::atomic<std::uint64_t> audioSampleSeq { 0 };
    SampleSlot* audioSample = nullptr;                    // audio thread

    // ---- Table mod source (dsp/ModTable.h) ---------------------------------------------
    dsp::ModTableBuilder modTableBuilder;   // guarded by modTableLock (never the audio thread)
    dsp::ModTableExchange modTables;        // writer: syncModTable; reader: processBlock
    juce::CriticalSection modTableLock;

    // ---- liveness token for the deferred sample reload (restoreFromXml) ---------------
    // The callAsync lambda holds a shared_ptr to this, never a bare `this`: the destructor
    // marks it dead under the lock, so a reload queued before the processor was destroyed
    // finds it dead and does nothing (and a reload already running finishes first).
    struct Liveness
    {
        juce::CriticalSection lock;
        bool alive = true;
    };
    std::shared_ptr<Liveness> liveness = std::make_shared<Liveness>();

#if BROKEN_FX
    // InputVarispeed's constant FX latency, mirrored on the bypass path so bypass stays
    // time-aligned with the processed signal (DSP-NOTES §14a). Sized in prepareToPlay.
    // bypassLine*: one ring per channel, exactly getLatencySamples() long; bypassOut*: the
    // delayed input for the current chunk (used by the bypass crossfade).
    std::vector<float> bypassLineL, bypassLineR, bypassOutL, bypassOutR;
    int bypassLinePos = 0;
#endif

    juce::String sampleName;
    bool sampleMissing = false;
    std::vector<float> tapeSnapshot;   // GUI-owned copy of the active take (display only)
    double tapeSnapshotSr = 48000.0;
    bool showingTape = false;

    std::unordered_map<std::string, std::atomic<float>*> cached;
    juce::ValueTree lastRandomUndoState;
    bool hasRandomUndoState = false;
    bool playHeld = false; // edge state for the PLAY latch
    juce::AudioParameterBool* bypassParam = nullptr;
    float bypassFade = 0.0f;     // 0 = active, 1 = bypassed; ramped in processBlock
    float bypassFadeStep = 0.0f; // per-sample step for a 25 ms fade, set in prepareToPlay
    // -1..+1, cleared in prepareToPlay so a wheel held at a transport stop cannot strand
    // the instrument detuned (DSP-NOTES §9.1)
    float pitchBendNorm = 0.0f;
    double currentSampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrokenProcessor)
};
} // namespace broken
