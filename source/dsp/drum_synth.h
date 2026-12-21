#pragma once

#include "../dsp/dsp_utils.h"
#include "../music/drum_sequencer.h"
#include <array>

namespace GoldenOrchid {

struct DrumSynthParams
{
    float drive {0.25f};
    float reverb {0.22f};
    float level {0.65f};
};

// 6-voice analog / lo-fi synthesized percussion engine (zero external samples).
class DrumSynth
{
public:
    DrumSynth () = default;

    void prepare (double sampleRate) noexcept;
    void reset () noexcept;
    void trigger (uint8_t voice, float velocity) noexcept;

    // Adds drum mix into outL/outR (and optionally echoSendL/echoSendR).
    void processBlock (float* outL, float* outR, float* echoSendL, float* echoSendR,
                       int numSamples, float echoSendAmt, const DrumSynthParams& params) noexcept;

private:
    struct VoiceState
    {
        bool active {false};
        float phase {0.0f};
        float env {0.0f};
        float env2 {0.0f};
        float vel {0.8f};
        dsp::ZdfSvf filter {};
    };

    float srF_ {44100.0f};
    dsp::FastRng rng_ {};
    std::array<VoiceState, kDrumVoiceCount> v_ {};

    // Lightweight built-in stereo room reverb (2 parallel combs + damping) for drums
    static constexpr int kRoomLenL = 1789;
    static constexpr int kRoomLenR = 1993;
    std::array<float, kRoomLenL> roomL_ {};
    std::array<float, kRoomLenR> roomR_ {};
    int rPosL_ {0}, rPosR_ {0};
    float rLpL_ {0.0f}, rLpR_ {0.0f};
};

} // namespace GoldenOrchid
