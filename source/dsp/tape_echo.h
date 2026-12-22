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

// Lightweight 1st-order high-shelf filter used as an exact pre-emphasis / de-emphasis pair.
struct TapeShelf
{
    double b0 {1.0};
    double b1 {0.0};
    double a1 {0.0};
    double z1 {0.0};

    void reset () noexcept { z1 = 0.0; }

    void setCoeffs (double freqHz, double gainDb, double sampleRate, bool inverse) noexcept
    {
        const double sr = dsp::safeSampleRate (sampleRate);
        const double fc = dsp::clampd (freqHz, 120.0, sr * 0.42);
        const double g = std::pow (10.0, dsp::clampd (gainDb, -12.0, 12.0) / 20.0);
        const double k = std::tan (dsp::kPi * fc / sr);
        if (!inverse)
        {
            const double invA0 = 1.0 / (k + 1.0);
            b0 = (k + g) * invA0;
            b1 = (k - g) * invA0;
            a1 = (k - 1.0) * invA0;
        }
        else
        {
            const double invA0 = 1.0 / (k + g);
            b0 = (k + 1.0) * invA0;
            b1 = (k - 1.0) * invA0;
            a1 = (k - g) * invA0;
        }
    }

    float process (float x) noexcept
    {
        const double sx = static_cast<double> (dsp::sanitizeSample (x));
        double y = b0 * sx + z1;
        double nz = b1 * sx - a1 * y;
        if (!std::isfinite (y) || std::fabs (y) < 1.0e-18) y = 0.0;
        if (!std::isfinite (nz) || std::fabs (nz) < 1.0e-18) nz = 0.0;
        z1 = nz;
        return static_cast<float> (y);
    }
};

// Double-precision RBJ peaking biquad for subtle tape head bump (stable up to 384/768 kHz).
struct TapePeakingEq
{
    double b0 {1.0};
    double b1 {0.0};
    double b2 {0.0};
    double a1 {0.0};
    double a2 {0.0};
    double z1 {0.0};
    double z2 {0.0};

    void reset () noexcept
    {
        z1 = 0.0;
        z2 = 0.0;
    }

    void setCoeffs (double freqHz, double q, double gainDb, double sampleRate) noexcept
    {
        const double sr = dsp::safeSampleRate (sampleRate);
        const double fc = dsp::clampd (freqHz, 20.0, sr * 0.42);
        const double safeQ = dsp::clampd (q, 0.3, 4.0);
        const double a = std::pow (10.0, dsp::clampd (gainDb, -6.0, 6.0) / 40.0);
        const double w0 = dsp::kTwoPi * fc / sr;
        const double cosw0 = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * safeQ);
        const double invA0 = 1.0 / (1.0 + alpha / a);

        b0 = (1.0 + alpha * a) * invA0;
        b1 = (-2.0 * cosw0) * invA0;
        b2 = (1.0 - alpha * a) * invA0;
        a1 = b1;
        a2 = (1.0 - alpha / a) * invA0;
    }

    float process (float x) noexcept
    {
        const double sx = static_cast<double> (dsp::sanitizeSample (x));
        double y = b0 * sx + z1;
        double nz1 = b1 * sx - a1 * y + z2;
        double nz2 = b2 * sx - a2 * y;
        if (!std::isfinite (y) || std::fabs (y) < 1.0e-18) y = 0.0;
        if (!std::isfinite (nz1) || std::fabs (nz1) < 1.0e-18) nz1 = 0.0;
        if (!std::isfinite (nz2) || std::fabs (nz2) < 1.0e-18) nz2 = 0.0;
        z1 = nz1;
        z2 = nz2;
        return static_cast<float> (y);
    }
};

// Signature Golden Orchid Custom Stereo Tape Echo:
// - 3 playback heads with 11 classic Space Echo head combinations & RMS level compensation
// - Dedicated feedback tap (longest active head) for authentic circulating tape-loop echoes
// - Soft record & feedback magnetic saturation with coherent pre-emphasis / de-emphasis
// - Gentle tape-input HPF to prevent sub-bass saturation buildup without thinning bass/chords
// - Progressive degradation inside feedback loop (2-pole LP / HP aging + subtle head bump + hiss)
// - Organic non-periodic Wow/Flutter & OU drift modulation with per-head phase offsets
// - Symmetric stereo distribution preserving mono compatibility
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

    // Gentle HPF on tape circuit input (dry signal bypasses this)
    dsp::OnePoleHP inHpL_ {}, inHpR_ {};

    // Coherent pre-emphasis (record) & per-head de-emphasis (playback)
    TapeShelf preEmphL_ {}, preEmphR_ {};
    TapeShelf deEmph1L_ {}, deEmph1R_ {};
    TapeShelf deEmph2L_ {}, deEmph2R_ {};
    TapeShelf deEmph3L_ {}, deEmph3R_ {};

    // Subtle playback/feedback head bump EQ
    TapePeakingEq wetBumpL_ {}, wetBumpR_ {};
    TapePeakingEq fbBumpL_ {}, fbBumpR_ {};

    // Progressive degradation filters in feedback path (gentle 2-pole LP + 1-pole HP)
    dsp::OnePoleLP lp1L_ {}, lp2L_ {}, lp1R_ {}, lp2R_ {};
    dsp::OnePoleHP hpL_ {}, hpR_ {};
    dsp::OnePoleLP hissLpL_ {}, hissLpR_ {};

    // Smooth delay time, mix, and filter cutoffs/gains
    dsp::OnePoleSmoother delayMsSm_ {};
    dsp::OnePoleSmoother mixSm_ {};
    dsp::OnePoleSmoother lpCutSm_ {};
    dsp::OnePoleSmoother hpCutSm_ {};
    dsp::OnePoleSmoother preGainSm_ {};
    dsp::OnePoleSmoother preFreqSm_ {};
    dsp::OnePoleSmoother bumpGainSm_ {};
    dsp::OnePoleSmoother bumpFreqSm_ {};
    dsp::OnePoleSmoother bumpQSm_ {};
    dsp::OnePoleSmoother hissCutSm_ {};
    bool filterCutInit_ {false};
    float lastLpCut_ {-1.0f};
    float lastHpCut_ {-1.0f};
    float lastPreGain_ {-99.0f};
    float lastPreFreq_ {-1.0f};
    float lastBumpGain_ {-99.0f};
    float lastBumpFreq_ {-1.0f};
    float lastBumpQ_ {-1.0f};
    float lastHissCut_ {-1.0f};

    // Organic non-periodic mechanical modulation (incommensurate dual wow/flutter + dual OU drift)
    dsp::FastRng rng_ {};
    float wowPhase1_ {0.0f};
    float wowPhase2_ {0.0f};
    float flutterPhase1_ {0.0f};
    float flutterPhase2_ {0.0f};
    float driftState_ {0.0f};
    float driftLeak_ {0.0004f};
    float driftNoiseGain_ {0.0018f};
    float tensionState_ {0.0f};
    float tensionLeak_ {0.00008f};
    float tensionNoiseGain_ {0.0008f};

    // Tail-aware smooth hiss gating (preserves bit-exact idle silence without cutting tails)
    float echoEnv_ {0.0f};
    float hissGate_ {0.0f};
    float hissAtkCoeff_ {0.005f};
    float hissRelCoeff_ {0.0003f};

    float activity_ {0.0f};
};

} // namespace GoldenOrchid
