#pragma once

#include "../goldenorchidparamids.h"
#include "../music/bass_engine.h"
#include "../music/chord_looper.h"
#include "../music/drum_sequencer.h"
#include "../music/harmony_engine.h"
#include "../music/music_types.h"
#include "../music/performance_engine.h"
#include "bass_synth.h"
#include "drum_synth.h"
#include "plate_reverb.h"
#include "presets.h"
#include "synth_voice.h"
#include "tape_echo.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace GoldenOrchid {

// Top-level real-time safe instrument engine combining:
// Harmony -> Looper -> Performance -> PolySynth + BassEngine/BassSynth + Drums -> Tape Echo -> Plate Reverb -> Master.
// Fully decoupled from VST3 SDK headers so it can be unit-tested standalone on Linux!
class InstrumentEngine
{
public:
    InstrumentEngine ();

    void prepare (double sampleRate, int maxBlockSize = 1024) noexcept;
    void reset () noexcept;

    // Parameter management (normalized [0..1])
    void setParameter (uint32_t paramId, double normValue) noexcept;
    double getParameter (uint32_t paramId) const noexcept;
    void setPresetIndexSilently (int index) noexcept;
    void loadFactoryPreset (int index) noexcept;

    // Host tempo context (call before handleNoteOn/setParameter/processBlock)
    void setHostTempoContext (double hostBpm) noexcept;

    // Momentary real-time actions (immune to parameter queue coalescing)
    void triggerLoopUndo () noexcept { looper_.undo (); }
    void triggerLoopClear () noexcept { looper_.clear (); }

    // MIDI event input (sampleOffset relative to current block start)
    void handleNoteOn (int pitch, float velocity, int32_t sampleOffset = 0) noexcept;
    void handleNoteOff (int pitch, int32_t sampleOffset = 0) noexcept;
    void panic () noexcept;

    // Render stereo audio block (replaces outL/outR contents).
    void processBlock (float* outL, float* outR, int numSamples,
                       double hostBpm, bool hostPlaying) noexcept;

    // Telemetry snapshot for GUI (lock-free copy).
    void copyTelemetry (UiTelemetry& out) const noexcept;

    // Loop serialization helpers
    int getLoopEventCount () const noexcept { return looper_.serializedEventCount (); }
    const LoopChordEvent* getLoopEvents () const noexcept { return looper_.eventsData (); }
    void setLoopEvents (const LoopChordEvent* data, int count) noexcept { looper_.loadEvents (data, count); }

private:
    static constexpr int kMaxParamId = 128;
    static constexpr int kScratchSize = 2048;
    static constexpr int kSubBlockSize = 64;

    double effectiveBpm () const noexcept;
    void updateDirectChordSnapshot (int lastPitch) noexcept;
    void renderSubBlock (float* outL, float* outR, int n,
                         double effBpm, bool hostPlaying,
                         float& blockPeakL, float& blockPeakR) noexcept;

    HarmonyParams readHarmonyParams () const noexcept;
    PerfParams readPerfParams (double effectiveBpm) const noexcept;
    SynthParams readSynthParams () const noexcept;
    BassParams readBassParams (double effectiveBpm) const noexcept;
    BassSynthParams readBassSynthParams () const noexcept;
    LooperParams readLooperParams (double effectiveBpm) const noexcept;
    DrumSynthParams readDrumSynthParams () const noexcept;
    TapeEchoParams readTapeEchoParams (double effectiveBpm) const noexcept;
    ReverbParams readReverbParams () const noexcept;
    float applyVelocityCurve (float vel) const noexcept;
    void applyNoteEvents (const MusicNoteEvent* events, int count,
                          const SynthParams& sp, const BassSynthParams& bp) noexcept;

    double sampleRate_ {44100.0};
    double hostBpm_ {110.0};
    std::array<double, kMaxParamId> params_ {};

    // Music modules
    HarmonyEngine harmony_ {};
    PerformanceEngine perf_ {};
    BassEngine bassEngine_ {};
    ChordLooper looper_ {};
    DrumSequencer drumSeq_ {};

    // DSP modules
    PolySynthEngine synth_ {};
    BassSynth bassSynth_ {};
    DrumSynth drumSynth_ {};
    TapeEcho tapeEcho_ {};
    PlateReverb reverb_ {};

    // Pre-allocated scratch buffers (zero alloc on audio thread!)
    std::array<float, kScratchSize> drumDryL_ {};
    std::array<float, kScratchSize> drumDryR_ {};
    std::array<float, kScratchSize> drumSendL_ {};
    std::array<float, kScratchSize> drumSendR_ {};

    // Active input note tracking
    ChordSnapshot activeChord_ {};
    int heldRoot_ {-1};
    int heldNoteCount_ {0};
    std::array<uint8_t, 128> chordHeld_ {};
    std::array<uint8_t, 128> directHeld_ {};
    int lastDirectBassPitch_ {-1};
    int lastLoopTriggerRoot_ {-1};
    bool prevLatch_ {false};
    bool prevUndo_ {false};
    bool prevClear_ {false};
    bool prevPanic_ {false};

    // Telemetry state (written on audio thread, published via lock-free seqlock)
    UiTelemetry telemetry_ {};
    UiTelemetry publishedTelemetry_ {};
    mutable std::atomic<uint32_t> telemetrySeq_ {0};
    dsp::OnePoleSmoother gainSm_ {};
};

} // namespace GoldenOrchid
