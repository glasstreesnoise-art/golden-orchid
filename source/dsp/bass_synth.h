#pragma once

#include "../dsp/dsp_utils.h"

namespace GoldenOrchid {

struct BassSynthParams
{
    int preset {0};     // 0..11 distinct bass timbres
    float glide {0.15f};
    float cutoff {0.48f};
    float level {0.62f};
};

// Dedicated monophonic bass synthesizer with 12 crafted bass timbres & portamento glide.
class BassSynth
{
public:
    BassSynth () = default;

    void prepare (double sampleRate) noexcept;
    void reset () noexcept;
    void noteOn (int8_t pitch, float velocity, const BassSynthParams& params) noexcept;
    void noteOff (int8_t pitch) noexcept;
    void allNotesOff () noexcept;

    void processBlock (float* outL, float* outR, int numSamples, const BassSynthParams& params) noexcept;

    static const char* presetName (int index) noexcept;

private:
    double sampleRate_ {44100.0};
    float srF_ {44100.0f};
    bool active_ {false};
    int8_t pitch_ {-1};
    float currentFreq_ {65.41f};
    float targetFreq_ {65.41f};
    float velocity_ {0.8f};

    float phase1_ {0.0f};
    float phase2_ {0.0f};
    float fmPhase_ {0.0f};

    dsp::Adsr ampEnv_ {};
    dsp::Adsr filtEnv_ {};
    dsp::ZdfSvf filter_ {};
    dsp::OnePoleSmoother levelSm_ {};
};

} // namespace GoldenOrchid
