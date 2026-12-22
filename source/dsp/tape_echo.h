#pragma once

#include "dsp_utils.h"
#include "../music/music_types.h"
#include <vector>

namespace GoldenOrchid {

struct TapeEchoParams
{
    bool enabled {true};
    TapeEchoMode mode {TapeEchoMode::WarmRE201};
    int headCombo {4};       // 0..10 (11 classic Space Echo multi-head combinations)
    bool tempoSync {true};
    float timeNorm {0.4286f};// Free: 40ms..1200ms, Sync: musical divisions
    float feedback {0.44f};  // 0..1 -> up to gentle musical self-oscillation
    float saturation {0.35f};
    float wear {0.32f};      // Progressive darkening, wobble & aging
    float wow {0.24f};
    float flutter {0.18f};
    float stereoSpread {0.65f};
    float hiss {0.08f};
    float mix {0.32f};
    double bpm {110.0};
};

// Signature Golden Orchid Custom Stereo Tape Echo:
// - 3 playback heads with 11 classic Space Echo head combinations
// - Asymmetric magnetic tape saturation & bias compression
// - Progressive degradation inside feedback loop (LP/HP aging + subtle hiss)
// - Dual Wow (capstan) & Flutter (roller) modulation with Hermite cubic interpolation
// - 4 tape behavior modes (Studio Clean, Warm RE-201, Aged Cassette, Dub Drift)
// - Feedback safety limiter for lush self-oscillation without clipping/blowup
class TapeEcho
{
public:
    TapeEcho () = default;

    void prepare (double sampleRate) noexcept;
    void reset () noexcept;

    void processBlock (float* ioL, float* ioR, const float* extraSendL, const float* extraSendR,
                       int numSamples, const TapeEchoParams& params) noexcept;

    float activityLevel () const noexcept { return activity_; }
    static const char* headComboName (int idx) noexcept;

private:
    float readHermite (const std::vector<float>& buf, float delaySamples) const noexcept;
    float computeBaseDelayMs (const TapeEchoParams& params) const noexcept;

    double sampleRate_ {44100.0};
    float srF_ {44100.0f};

    std::vector<float> bufL_;
    std::vector<float> bufR_;
    int bufMask_ {0};
    int writePos_ {0};

    // Progressive degradation filters in feedback path
    dsp::OnePoleLP lpL_ {}, lpR_ {};
    dsp::OnePoleHP hpL_ {}, hpR_ {};
    dsp::OnePoleLP hissLp_ {};

    // Smooth delay time, filter cutoffs & wow/flutter modulators
    dsp::OnePoleSmoother delayMsSm_ {};
    dsp::OnePoleSmoother mixSm_ {};
    dsp::OnePoleSmoother lpCutSm_ {};
    dsp::OnePoleSmoother hpCutSm_ {};
    bool filterCutInit_ {false};
    float lastLpCut_ {-1.0f};
    float lastHpCut_ {-1.0f};

    dsp::FastRng rng_ {};
    float wowPhase_ {0.0f};
    float flutterPhase_ {0.0f};
    float driftState_ {0.0f};
    float driftLeak_ {0.0004f};
    float driftNoiseGain_ {0.0018f};

    // Tail-aware smooth hiss gating (preserves bit-exact idle silence without cutting tails)
    float echoEnv_ {0.0f};
    float hissGate_ {0.0f};
    float hissAtkCoeff_ {0.005f};
    float hissRelCoeff_ {0.0003f};

    float activity_ {0.0f};
};

} // namespace GoldenOrchid
