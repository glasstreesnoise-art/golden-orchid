#pragma once

#include "../dsp/dsp_utils.h"
#include "../music/music_types.h"
#include <array>

namespace GoldenOrchid {

struct SynthParams
{
    SynthEngineType engine {SynthEngineType::VirtualAnalog};
    float cutoff {0.68f};
    float reso {0.20f};
    float attack {0.08f};
    float decay {0.45f};
    float sustain {0.72f};
    float release {0.42f};
    float filterEnv {0.38f};
    float detune {0.28f};
    float drive {0.18f};
    float chorus {0.35f};
    float level {0.78f};
    float tone {0.30f}; // Engine-specific character control
};

struct SynthVoice
{
    bool active {false};
    bool held {false};
    int8_t pitch {60};
    float velocity {0.8f};
    float freqHz {261.63f};
    uint64_t age {0};
    float pan {0.0f}; // -1..+1 gentle stereo spread across chord voices

    // Oscillator phases
    float phase1 {0.0f};
    float phase2 {0.0f};
    float phaseSub {0.0f};
    float driftPhase {0.0f};
    float driftRate {0.3f};
    float driftOffset {0.0f};

    // FM operator phases (radians)
    float fmPhase[4] {0.0f, 0.0f, 0.0f, 0.0f};
    float fmFbPrev {0.0f};

    // Reed Piano hammer noise burst
    float hammerEnv {0.0f};

    // Filters & envelopes
    dsp::Adsr ampEnv {};
    dsp::Adsr modEnv {};
    dsp::ZdfSvf filter {};
    dsp::ZdfSvf formantBp {};
};

class PolySynthEngine
{
public:
    PolySynthEngine () = default;

    void prepare (double sampleRate) noexcept;
    void reset () noexcept;
    void noteOn (int8_t pitch, float velocity, const SynthParams& params) noexcept;
    void noteOff (int8_t pitch) noexcept;
    void allNotesOff () noexcept;

    void processBlock (float* outL, float* outR, int numSamples, const SynthParams& params) noexcept;

    int activeVoiceCount () const noexcept;

private:
    static constexpr int kChorusDelayLen = 8192;

    float renderVoice (SynthVoice& v, const SynthParams& params) noexcept;
    float renderVA (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept;
    float renderFM (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept;
    float renderReed (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept;
    float renderTapeKeys (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept;

    double sampleRate_ {44100.0};
    float srF_ {44100.0f};
    uint64_t ageCounter_ {0};
    dsp::FastRng rng_ {};
    std::array<SynthVoice, kMaxSynthVoices> voices_ {};

    // Stereo chorus / vintage tremolo post-stage
    std::array<float, kChorusDelayLen> chorusL_ {};
    std::array<float, kChorusDelayLen> chorusR_ {};
    int chorusWrite_ {0};
    float chorusLfoPhase_ {0.0f};
    float tremPhase_ {0.0f};

    dsp::OnePoleSmoother cutoffSm_ {};
    dsp::OnePoleSmoother levelSm_ {};
};

} // namespace GoldenOrchid
