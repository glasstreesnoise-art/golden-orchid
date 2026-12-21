#pragma once

#include <cstdint>

namespace GoldenOrchid {

// Voice indices for the 6-voice synthesized analog/lo-fi drum kit.
enum DrumVoiceId : int
{
    kDrumKick = 0,
    kDrumSnare,
    kDrumClosedHat,
    kDrumOpenHat,
    kDrumClapRim,
    kDrumShaker,
    kDrumVoiceCount
};

struct DrumTrigger
{
    int32_t sampleOffset {0};
    uint8_t voice {0};
    float velocity {0.8f};
};

class DrumSequencer
{
public:
    DrumSequencer () = default;

    void reset () noexcept;

    int process (double sampleRate, int numSamples, bool enabled, int patternIdx,
                 int variation, float swing, double bpm,
                 DrumTrigger* outTriggers, int maxTriggers) noexcept;

    uint8_t currentStep () const noexcept { return static_cast<uint8_t> (step_); }
    static const char* patternName (int idx) noexcept;

private:
    double stepPhase_ {0.0};
    int step_ {15};
    int barCount_ {0};
    bool started_ {false};
};

} // namespace GoldenOrchid
