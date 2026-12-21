#pragma once

#include "../dsp/dsp_utils.h"
#include "music_types.h"
#include <array>

namespace GoldenOrchid {

struct PerfParams
{
    PerfMode mode {PerfMode::Strum};
    int rateIndex {4};       // 0..7 -> 1/1..1/32
    float amount {0.35f};    // Strum spread / Slop randomness / Harp speed / Arp gate
    bool twoOctaves {false};
    PerfDirection direction {PerfDirection::Up};
    int patternIndex {0};    // 0..11 rhythmic chord patterns
    float swing {0.15f};     // 0..1
    bool densitySync {true}; // Arp timing scales with chord note count (Orchid ORC-1 feel)
    bool latch {false};
    double bpm {110.0};
};

// Transforms active ChordSnapshot into articulated MusicNoteEvents across
// Off, Strum, Slop, Arpeggiator, Pattern, and Harp performance modes.
class PerformanceEngine
{
public:
    PerformanceEngine () = default;

    void reset () noexcept;

    // Called when a chord starts or changes.
    void triggerChord (const ChordSnapshot& chord, float velocity, const PerfParams& params,
                       double sampleRate) noexcept;

    // Called when user releases chord (ignored if latch is active).
    void releaseChord (bool latchActive, MusicNoteEvent* outEvents, int& outCount, int maxEvents) noexcept;

    // Forces release of all currently sounding notes (e.g. panic or latch turned off).
    void forceReleaseAll (MusicNoteEvent* outEvents, int& outCount, int maxEvents) noexcept;

    // Renders sample-accurate scheduled events for [0, numSamples).
    int process (double sampleRate, int numSamples, const PerfParams& params,
                 MusicNoteEvent* outEvents, int maxEvents) noexcept;

    bool isChordActive () const noexcept { return active_; }

private:
    static constexpr int kMaxPending = 32;
    static constexpr int kMaxSounding = 24;

    struct ScheduledNote
    {
        int32_t samplesRemaining {0};
        int8_t pitch {60};
        float velocity {0.8f};
        bool isNoteOn {true};
        bool active {false};
    };

    void clearSounding (MusicNoteEvent* outEvents, int& outCount, int maxEvents) noexcept;
    void trackNoteOn (int8_t pitch) noexcept;
    void trackNoteOff (int8_t pitch) noexcept;
    void scheduleNote (int32_t delaySamples, int8_t pitch, float vel, bool isOn) noexcept;
    int buildSequenceNotes (int8_t* outSeq, int maxOut, const PerfParams& params) const noexcept;

    dsp::FastRng rng_ {};
    ChordSnapshot chord_ {};
    float velocity_ {0.8f};
    bool active_ {false};
    PerfMode activeMode_ {PerfMode::Off};

    std::array<ScheduledNote, kMaxPending> pending_ {};
    std::array<int8_t, kMaxSounding> sounding_ {};
    int soundingCount_ {0};

    // Arp / Pattern state
    double stepPhase_ {0.0};
    int stepIndex_ {0};
    int arpPos_ {0};
    int arpDir_ {1};
    int8_t lastArpPitch_ {-1};
    bool arpGateOpen_ {false};
    bool patternGateOpen_ {false};
};

} // namespace GoldenOrchid
