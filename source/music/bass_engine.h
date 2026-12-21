#pragma once

#include "music_types.h"

namespace GoldenOrchid {

struct BassParams
{
    BassMode mode {BassMode::Follow};
    int pattern {0};     // 0..7
    int octaveOffset {-1}; // -2..0 relative to default bass register
    float swing {0.15f};
    double bpm {110.0};
};

// Independent musical bass pattern generator (runs parallel to chord harmony).
class BassEngine
{
public:
    BassEngine () = default;

    void reset () noexcept;
    void setChord (const ChordSnapshot& chord, float velocity, bool noteHeld,
                   const BassParams& params) noexcept;
    void noteOff () noexcept;

    // Generates sample-accurate bass note events for [0, numSamples).
    int process (double sampleRate, int numSamples, bool hostPlaying,
                 const BassParams& params,
                 MusicNoteEvent* outEvents, int maxEvents) noexcept;

    int8_t currentBassNote () const noexcept { return currentPitch_; }

private:
    int8_t computePatternPitch (int step16, const BassParams& params) const noexcept;

    ChordSnapshot chord_ {};
    bool active_ {false};
    float velocity_ {0.8f};
    double stepPhase_ {0.0}; // 16th-note step accumulator
    int currentStep_ {0};
    int8_t currentPitch_ {-1};
    bool noteSounding_ {false};
    int8_t soloPitch_ {-1};
};

} // namespace GoldenOrchid
