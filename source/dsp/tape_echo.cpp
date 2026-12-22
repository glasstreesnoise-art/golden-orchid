#include "tape_echo.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

namespace {

// 11 classic Space-Echo-inspired 3-head playback combinations
// Ratios are relative to base tape loop period (Head 1 = short, Head 2 = med, Head 3 = long)
struct HeadComboDef
{
    const char* name;
    float h1Gain;
    float h2Gain;
    float h3Gain;
    float h1Ratio;
    float h2Ratio;
    float h3Ratio;
};

static constexpr HeadComboDef kHeadCombos[11] = {
    {"H1 Short",       1.00f, 0.00f, 0.00f, 0.50f, 0.75f, 1.00f},
    {"H2 Medium",      0.00f, 1.00f, 0.00f, 0.50f, 0.75f, 1.00f},
    {"H3 Long",        0.00f, 0.00f, 1.00f, 0.50f, 0.75f, 1.00f},
    {"H1+H2 Slap",     0.72f, 0.72f, 0.00f, 0.45f, 0.75f, 1.00f},
    {"H1+H2+H3 Lush",  0.55f, 0.58f, 0.62f, 0.48f, 0.74f, 1.00f},
    {"H1+H3 Wide",     0.68f, 0.00f, 0.75f, 0.50f, 0.75f, 1.00f},
    {"H2+H3 Swell",    0.00f, 0.68f, 0.72f, 0.50f, 0.72f, 1.00f},
    {"Dotted Triple",  0.60f, 0.62f, 0.48f, 0.375f, 0.75f, 1.125f},
    {"Golden Ratio",   0.58f, 0.64f, 0.55f, 0.382f, 0.618f, 1.00f},
    {"Triplet Cascade",0.65f, 0.55f, 0.50f, 0.333f, 0.667f, 1.00f},
    {"Dub Cloud",      0.52f, 0.58f, 0.74f, 0.25f, 0.75f, 1.333f},
};

static constexpr float kSyncBeats[8] = {
    0.125f, 0.25f, 0.3333f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f
};

} // namespace

//------------------------------------------------------------------------
const char* TapeEcho::headComboName (int idx) noexcept
{
    if (idx < 0 || idx >= 11) return kHeadCombos[4].name;
    return kHeadCombos[idx].name;
}

//------------------------------------------------------------------------
void TapeEcho::prepare (double sampleRate) noexcept
{
    sampleRate_ = dsp::safeSampleRate (sampleRate);
    srF_ = static_cast<float> (sampleRate_);

    // Allocate power-of-2 delay buffer >= 2.6 seconds (max 96k/192k safe)
    const int minSamples = static_cast<int> (sampleRate_ * 2.6);
    int size = 131072;
    while (size < minSamples && size < 1048576) size <<= 1;

    bufL_.assign (static_cast<size_t> (size), 0.0f);
    bufR_.assign (static_cast<size_t> (size), 0.0f);
    bufMask_ = size - 1;

    delayMsSm_.setSampleRate (sampleRate_, 55.0f); // smooth tape-speed pitch glide!
    delayMsSm_.reset (360.0f);
    mixSm_.setSampleRate (sampleRate_, 12.0f);
    mixSm_.reset (0.32f);
    hissLp_.setCutoff (3200.0f, srF_);
    reset ();
}

//------------------------------------------------------------------------
void TapeEcho::reset () noexcept
{
    std::fill (bufL_.begin (), bufL_.end (), 0.0f);
    std::fill (bufR_.begin (), bufR_.end (), 0.0f);
    writePos_ = 0;
    lpL_.reset (); lpR_.reset ();
    hpL_.reset (); hpR_.reset ();
    hissLp_.reset ();
    wowPhase_ = 0.0f;
    flutterPhase_ = 0.0f;
    driftState_ = 0.0f;
    activity_ = 0.0f;
}

//------------------------------------------------------------------------
float TapeEcho::readHermite (const std::vector<float>& buf, float delaySamples) const noexcept
{
    const float maxD = static_cast<float> (bufMask_ - 4);
    const float d = dsp::clampf (delaySamples, 4.0f, maxD);
    float pos = static_cast<float> (writePos_) - d;
    if (pos < 0.0f) pos += static_cast<float> (bufMask_ + 1);

    const int i1 = static_cast<int> (pos) & bufMask_;
    const int i0 = (i1 - 1) & bufMask_;
    const int i2 = (i1 + 1) & bufMask_;
    const int i3 = (i1 + 2) & bufMask_;
    const float frac = pos - std::floor (pos);
    return dsp::hermiteInterpolate (buf[i0], buf[i1], buf[i2], buf[i3], frac);
}

//------------------------------------------------------------------------
float TapeEcho::computeBaseDelayMs (const TapeEchoParams& params) const noexcept
{
    const float safeTime = dsp::clampf (params.timeNorm, 0.0f, 1.0f);
    if (params.tempoSync)
    {
        const double bpm = std::isfinite (params.bpm) ? std::clamp (params.bpm, 40.0, 240.0) : 110.0;
        const int idx = std::clamp (static_cast<int> (safeTime * 7.99f), 0, 7);
        const double ms = (60000.0 / bpm) * static_cast<double> (kSyncBeats[idx]);
        return dsp::clampf (static_cast<float> (ms), 40.0f, 1650.0f);
    }
    return dsp::normToExp (safeTime, 45.0f, 1250.0f);
}

//------------------------------------------------------------------------
void TapeEcho::processBlock (float* ioL, float* ioR, const float* extraSendL, const float* extraSendR,
                             int numSamples, const TapeEchoParams& params) noexcept
{
    if (!ioL || !ioR || numSamples <= 0 || bufL_.empty () || bufMask_ <= 0) return;

    const bool active = params.enabled;
    const auto& hc = kHeadCombos[std::clamp (params.headCombo, 0, 10)];
    const float targetMs = computeBaseDelayMs (params);

    // Tape behavior mode profiles
    float modeLpScale = 1.0f;
    float modeHpHz = 90.0f;
    float modeSatBias = 1.0f;
    float modeModScale = 1.0f;
    float modeMaxFb = 0.94f;
    float modeCross = 0.25f;

    switch (params.mode)
    {
        case TapeEchoMode::StudioClean:
            modeLpScale = 1.45f; modeHpHz = 65.0f;  modeSatBias = 0.45f; modeModScale = 0.45f; modeMaxFb = 0.92f; modeCross = 0.18f;
            break;
        case TapeEchoMode::WarmRE201:
            modeLpScale = 1.00f; modeHpHz = 115.0f; modeSatBias = 1.00f; modeModScale = 1.00f; modeMaxFb = 0.96f; modeCross = 0.30f;
            break;
        case TapeEchoMode::AgedCassette:
            modeLpScale = 0.58f; modeHpHz = 185.0f; modeSatBias = 1.38f; modeModScale = 1.75f; modeMaxFb = 0.94f; modeCross = 0.38f;
            break;
        case TapeEchoMode::DubDrift:
            modeLpScale = 0.80f; modeHpHz = 140.0f; modeSatBias = 1.45f; modeModScale = 1.55f; modeMaxFb = 1.04f; modeCross = 0.52f;
            break;
        default:
            break;
    }

    // Progressive degradation filter cutoffs (higher wear -> darker, narrower vintage echo tails)
    const float wear = dsp::clampf (params.wear, 0.0f, 1.0f);
    const float lpCut = dsp::clampf ((7800.0f - wear * 6100.0f) * modeLpScale, 650.0f, 13000.0f);
    const float hpCut = modeHpHz + wear * 210.0f;
    lpL_.setCutoff (lpCut, srF_);
    lpR_.setCutoff (lpCut * 0.96f, srF_);
    hpL_.setCutoff (hpCut, srF_);
    hpR_.setCutoff (hpCut, srF_);

    const float safeFb = dsp::clampf (params.feedback, 0.0f, 1.0f);
    const float safeSat = dsp::clampf (params.saturation, 0.0f, 1.0f);
    const float safeWow = dsp::clampf (params.wow, 0.0f, 1.0f);
    const float safeFlutter = dsp::clampf (params.flutter, 0.0f, 1.0f);
    const float safeHiss = dsp::clampf (params.hiss, 0.0f, 1.0f);

    const float fb = dsp::clampf (safeFb * modeMaxFb, 0.0f, 1.06f);
    const float satDrive = dsp::clampf ((safeSat * 0.95f + wear * 0.25f) * modeSatBias, 0.0f, 1.6f);
    const float wowInc = (dsp::kTwoPiF * 0.42f) / srF_;
    const float flutterInc = (dsp::kTwoPiF * 5.8f) / srF_;
    const float wowDepthSamples = srF_ * 0.0038f * safeWow * modeModScale;
    const float flutterDepthSamples = srF_ * 0.00085f * safeFlutter * modeModScale;
    const float spread = dsp::clampf (params.stereoSpread, 0.0f, 1.0f);
    const float hissAmp = safeHiss * 0.0045f * (0.4f + wear * 1.2f);
    const float targetMix = active ? dsp::clampf (params.mix, 0.0f, 1.0f) : 0.0f;

    float blockPeak = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const float dryL = dsp::sanitizeSample (ioL[i]);
        const float dryR = dsp::sanitizeSample (ioR[i]);
        const float inL = dryL + (extraSendL ? dsp::sanitizeSample (extraSendL[i]) : 0.0f);
        const float inR = dryR + (extraSendR ? dsp::sanitizeSample (extraSendR[i]) : 0.0f);

        // Smooth tape transport speed glide
        const float curMs = delayMsSm_.process (targetMs);
        const float baseSamples = curMs * 0.001f * srF_;

        // Dual LFO + organic random capstan drift
        wowPhase_ += wowInc;
        if (wowPhase_ > dsp::kTwoPiF) wowPhase_ -= dsp::kTwoPiF;
        flutterPhase_ += flutterInc;
        if (flutterPhase_ > dsp::kTwoPiF) flutterPhase_ -= dsp::kTwoPiF;

        driftState_ += (rng_.nextBipolar () * 0.0018f - driftState_ * 0.0004f);
        const float modSamples = std::sin (wowPhase_) * wowDepthSamples
                               + std::sin (flutterPhase_) * flutterDepthSamples
                               + driftState_ * srF_ * 0.002f * wear;

        // Read all 3 tape heads with subtle stereo offset
        const float stereoOff = spread * 0.045f; // creates rich moving tape width
        const float d1L = baseSamples * hc.h1Ratio + modSamples;
        const float d1R = baseSamples * hc.h1Ratio * (1.0f + stereoOff) + modSamples * 0.92f;
        const float d2L = baseSamples * hc.h2Ratio * (1.0f + stereoOff * 0.7f) + modSamples * 1.06f;
        const float d2R = baseSamples * hc.h2Ratio + modSamples * 0.95f;
        const float d3L = baseSamples * hc.h3Ratio + modSamples * 1.12f;
        const float d3R = baseSamples * hc.h3Ratio * (1.0f - stereoOff * 0.5f) + modSamples;

        float h1L = (hc.h1Gain > 0.0f) ? readHermite (bufL_, d1L) * hc.h1Gain : 0.0f;
        float h1R = (hc.h1Gain > 0.0f) ? readHermite (bufR_, d1R) * hc.h1Gain : 0.0f;
        float h2L = (hc.h2Gain > 0.0f) ? readHermite (bufL_, d2L) * hc.h2Gain : 0.0f;
        float h2R = (hc.h2Gain > 0.0f) ? readHermite (bufR_, d2R) * hc.h2Gain : 0.0f;
        float h3L = (hc.h3Gain > 0.0f) ? readHermite (bufL_, d3L) * hc.h3Gain : 0.0f;
        float h3R = (hc.h3Gain > 0.0f) ? readHermite (bufR_, d3R) * hc.h3Gain : 0.0f;

        // Pan multi-heads gently across the stereo image (normalized <= 1.0 so multi-head combos never runaway)
        const float headSum = hc.h1Gain + hc.h2Gain + hc.h3Gain;
        const float headNorm = (headSum > 1.0f) ? (1.0f / headSum) : 1.0f;
        const float h1Lpan = h1L * (1.0f - spread * 0.25f);
        const float h1Rpan = h1R * (1.0f - spread * 0.25f) + h1L * (spread * 0.25f);
        const float wetL = (h1Lpan + h2R * (spread * 0.40f) + h2L * (1.0f - spread * 0.40f) + h3L) * headNorm;
        const float wetR = (h1Rpan + h2R * (1.0f - spread * 0.20f) + h2L * (spread * 0.20f) + h3R) * headNorm;

        // Feedback signal undergoes progressive tape degradation + unity-gain magnetic saturation + hiss
        float fbL = lpL_.process (hpL_.process (wetL * (1.0f - modeCross) + wetR * modeCross));
        float fbR = lpR_.process (hpR_.process (wetR * (1.0f - modeCross) + wetL * modeCross));

        const bool hasInput = (std::fabs (inL) > 1.0e-6f || std::fabs (inR) > 1.0e-6f);
        if (hissAmp > 0.00001f && active && hasInput)
        {
            const float hiss = hissLp_.process (rng_.nextBipolar ()) * hissAmp;
            fbL += hiss;
            fbR -= hiss * 0.85f;
        }
        else if (!hasInput)
        {
            hissLp_.reset ();
        }

        // Unity small-signal tape saturation keeps feedback strictly controlled (no idle acople)
        // while preserving warm 2nd-harmonic saturation & bounded Dub Drift self-oscillation.
        const float fbSatL = dsp::tapeFeedbackSaturate (fbL, satDrive);
        const float fbSatR = dsp::tapeFeedbackSaturate (fbR, satDrive);
        const float recordL = dsp::softLimit (inL * 0.78f + fbSatL * fb);
        const float recordR = dsp::softLimit (inR * 0.78f + fbSatR * fb);

        bufL_[writePos_] = dsp::sanitizeSample (recordL);
        bufR_[writePos_] = dsp::sanitizeSample (recordR);
        writePos_ = (writePos_ + 1) & bufMask_;

        const float mix = mixSm_.process (targetMix);
        // Equal-power-feeling wet blend keeps dry punch clear
        ioL[i] = dsp::sanitizeSample (dryL * (1.0f - mix * 0.42f) + wetL * mix * 0.88f);
        ioR[i] = dsp::sanitizeSample (dryR * (1.0f - mix * 0.42f) + wetR * mix * 0.88f);

        const float wp = std::max (std::fabs (wetL), std::fabs (wetR));
        if (wp > blockPeak) blockPeak = wp;
    }

    activity_ = activity_ * 0.80f + dsp::clampf (blockPeak * 1.4f, 0.0f, 1.0f) * 0.20f;
}

} // namespace GoldenOrchid
