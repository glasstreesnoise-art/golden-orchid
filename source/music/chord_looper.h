#pragma once

#include "music_types.h"
#include <array>
#include <cstdint>

namespace GoldenOrchid {

static constexpr int kMaxLoopEvents = 64;
static constexpr int kMaxUndoLevels = 8;

struct LooperParams
{
    LooperMode mode {LooperMode::Stopped};
    int lengthBars {2};  // 1, 2, 4, or 8
    int quantize {1};    // 0=Off, 1=1/8 (0.5 beat), 2=1/16 (0.25 beat)
    double bpm {110.0};
    float level {0.85f};
};

// Zero-allocation MIDI chord event looper with Overdub and multi-level Undo.
// Stores musical chord triggers (root, quality, extensions, velocity, duration)
// so changing sound engines, voicing dial, or tape echo affects the live loop!
class ChordLooper
{
public:
    ChordLooper () = default;

    void reset () noexcept;
    void clear () noexcept;
    void setMode (LooperMode newMode, const LooperParams& params) noexcept;
    void undo () noexcept;

    // Called when user presses/releases a chord while recording or overdubbing.
    void recordChordOn (int8_t rootMidi, float velocity, uint8_t quality, uint8_t extMask,
                        const LooperParams& params) noexcept;
    void recordChordOff (int8_t rootMidi, const LooperParams& params) noexcept;

    struct PlaybackEvent
    {
        int32_t sampleOffset {0};
        bool isNoteOn {false};
        int8_t rootMidi {60};
        float velocity {0.8f};
        uint8_t quality {0};
        uint8_t extMask {0};
    };

    // Advances loop clock and emits chord trigger/release events for [0, numSamples).
    int process (double sampleRate, int numSamples, const LooperParams& params,
                 PlaybackEvent* outEvents, int maxEvents) noexcept;

    LooperMode mode () const noexcept { return mode_; }
    float progress () const noexcept;
    uint16_t eventCount () const noexcept { return static_cast<uint16_t> (count_); }
    uint8_t undoDepth () const noexcept { return static_cast<uint8_t> (undoDepth_); }
    bool isArmed () const noexcept { return waitingForFirstNote_; }

    // Serialization for plugin state save/restore
    int serializedEventCount () const noexcept { return count_; }
    const LoopChordEvent* eventsData () const noexcept { return events_.data (); }
    void loadEvents (const LoopChordEvent* data, int count) noexcept;

private:
    void pushUndoSnapshot () noexcept;
    double loopBeats (const LooperParams& params) const noexcept;
    double quantizeBeat (double beat, int quantizeMode, double maxBeats) const noexcept;

    struct Snapshot
    {
        std::array<LoopChordEvent, kMaxLoopEvents> events {};
        int count {0};
    };

    std::array<LoopChordEvent, kMaxLoopEvents> events_ {};
    int count_ {0};

    std::array<Snapshot, kMaxUndoLevels> undoStack_ {};
    int undoDepth_ {0};

    LooperMode mode_ {LooperMode::Stopped};
    bool waitingForFirstNote_ {false};
    double playheadBeats_ {0.0};

    // Currently open recorded note index (-1 if none)
    int openRecIndex_ {-1};
    int8_t openRecRoot_ {-1};

    // Playback state tracking
    int playingEventIdx_ {-1};
    double playingRemainingBeats_ {0.0};
    int8_t playingRoot_ {-1};
};

} // namespace GoldenOrchid
