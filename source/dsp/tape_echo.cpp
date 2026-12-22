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

constexpr float kTwoPoleLpScale = 1.55377397f; // 1 / sqrt(sqrt(2) - 1) keeps cascade -3 dB at curLpCut
constexpr float kTapeInputHpHz = 40.0f;        // gentle sub-rumble filter on tape input only (dry untouched)
constexpr uint32_t kDefaultRngSeed = 0x6D2B79F5u;

// Unity small-signal asymmetric soft magnetic saturator with smooth linear bypass at zero drive.
inline float tapeSoftSaturate (float x, float drive, float gainScale, float biasScale) noexcept
{
    const float sx = dsp::sanitizeSample (x);
    const float d = dsp::clampf (drive, 0.0f, 1.6f);
    if (d <= 1.0e-5f) return sx;
    const float g = 1.0f + d * gainScale;
    const float bias = d * biasScale;
    const float tb = std::tanh (bias);
    const float slope = (std::max) (0.5f, g * (1.0f - tb * tb));
    const float sat = (std::tanh (sx * g + bias) - tb) / slope;
    const float blend = dsp::clampf (d * 4.0f, 0.0f, 1.0f);
    return sx + blend * (sat - sx);
}

inline void updateOuCoeffs (double sampleRate, double refLeak, double refNoise,
                            float& outLeak, float& outNoiseGain) noexcept
{
    constexpr double kRefSr = 44100.0;
    const double leakRate = -kRefSr * std::log (1.0 - refLeak);
    outLeak = static_cast<float> (1.0 - std::exp (-leakRate / sampleRate));
    const double refDenom = 2.0 * refLeak - refLeak * refLeak;
    const double curDenom = 2.0 * static_cast<double> (outLeak)
                          - static_cast<double> (outLeak) * static_cast<double> (outLeak);
    outNoiseGain = static_cast<float> (refNoise * std::sqrt ((std::max) (0.0, curDenom / refDenom)));
}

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
    lpCutSm_.setSampleRate (sampleRate_, 18.0f);
    hpCutSm_.setSampleRate (sampleRate_, 18.0f);
    lpCutSm_.reset (5848.0f);
    hpCutSm_.reset (182.2f);
    preGainSm_.setSampleRate (sampleRate_, 20.0f);
    preFreqSm_.setSampleRate (sampleRate_, 20.0f);
    preGainSm_.reset (3.5f);
    preFreqSm_.reset (2200.0f);
    bumpGainSm_.setSampleRate (sampleRate_, 20.0f);
    bumpFreqSm_.setSampleRate (sampleRate_, 20.0f);
    bumpQSm_.setSampleRate (sampleRate_, 20.0f);
    bumpGainSm_.reset (1.8f);
    bumpFreqSm_.reset (92.0f);
    bumpQSm_.reset (0.90f);
    hissCutSm_.setSampleRate (sampleRate_, 20.0f);
    hissCutSm_.reset (3200.0f);

    inHpL_.setCutoff (kTapeInputHpHz, srF_);
    inHpR_.setCutoff (kTapeInputHpHz, srF_);
    hissLpL_.setCutoff (3200.0f, srF_);
    hissLpR_.setCutoff (3200.0f, srF_);

    // Exact sample-rate normalization for dual Ornstein-Uhlenbeck capstan/tension drift (reference: 44.1 kHz)
    updateOuCoeffs (sampleRate_, 0.0004, 0.0018, driftLeak_, driftNoiseGain_);
    updateOuCoeffs (sampleRate_, 0.00008, 0.0008, tensionLeak_, tensionNoiseGain_);

    // Smooth hiss gate coefficients (~5 ms attack, ~80 ms release)
    hissAtkCoeff_ = static_cast<float> (1.0 - std::exp (-1.0 / (0.005 * sampleRate_)));
    hissRelCoeff_ = static_cast<float> (1.0 - std::exp (-1.0 / (0.080 * sampleRate_)));

    reset ();
}

//------------------------------------------------------------------------
void TapeEcho::reset () noexcept
{
    std::fill (bufL_.begin (), bufL_.end (), 0.0f);
    std::fill (bufR_.begin (), bufR_.end (), 0.0f);
    writePos_ = 0;

    inHpL_.reset (); inHpR_.reset ();
    preEmphL_.reset (); preEmphR_.reset ();
    deEmph1L_.reset (); deEmph1R_.reset ();
    deEmph2L_.reset (); deEmph2R_.reset ();
    deEmph3L_.reset (); deEmph3R_.reset ();
    wetBumpL_.reset (); wetBumpR_.reset ();
    fbBumpL_.reset (); fbBumpR_.reset ();
    lp1L_.reset (); lp2L_.reset ();
    lp1R_.reset (); lp2R_.reset ();
    hpL_.reset (); hpR_.reset ();
    hissLpL_.reset (); hissLpR_.reset ();

    filterCutInit_ = false;
    lastLpCut_ = -1.0f;
    lastHpCut_ = -1.0f;
    lastPreGain_ = -99.0f;
    lastPreFreq_ = -1.0f;
    lastBumpGain_ = -99.0f;
    lastBumpFreq_ = -1.0f;
    lastBumpQ_ = -1.0f;
    lastHissCut_ = -1.0f;

    rng_.seed (kDefaultRngSeed);
    wowPhase1_ = 0.0f;
    wowPhase2_ = 0.0f;
    flutterPhase1_ = 0.0f;
    flutterPhase2_ = 0.0f;
    driftState_ = 0.0f;
    tensionState_ = 0.0f;
    echoEnv_ = 0.0f;
    hissGate_ = 0.0f;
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
    float modeHpHz = 115.0f;
    float modeSatBias = 1.0f;
    float modeModScale = 1.0f;
    float modeMaxFb = 0.96f;
    float modeCross = 0.30f;
    float modePreDb = 3.5f;
    float modePreHz = 2200.0f;
    float modeBumpDb = 1.8f;
    float modeBumpHz = 92.0f;
    float modeBumpQ = 0.90f;
    float modeHissScale = 1.0f;
    float modeHissBaseHz = 3400.0f;
    float modeHissWearCut = 650.0f;

    switch (params.mode)
    {
        case TapeEchoMode::StudioClean:
            modeLpScale = 1.45f; modeHpHz = 65.0f;  modeSatBias = 0.45f; modeModScale = 0.45f;
            modeMaxFb = 0.92f;   modeCross = 0.18f;
            modePreDb = 1.5f;    modePreHz = 2800.0f;
            modeBumpDb = 0.8f;   modeBumpHz = 72.0f; modeBumpQ = 0.85f;
            modeHissScale = 0.35f; modeHissBaseHz = 5200.0f; modeHissWearCut = 1000.0f;
            break;
        case TapeEchoMode::WarmRE201:
            modeLpScale = 1.00f; modeHpHz = 115.0f; modeSatBias = 1.00f; modeModScale = 1.00f;
            modeMaxFb = 0.96f;   modeCross = 0.30f;
            modePreDb = 3.5f;    modePreHz = 2200.0f;
            modeBumpDb = 1.8f;   modeBumpHz = 92.0f; modeBumpQ = 0.90f;
            modeHissScale = 1.00f; modeHissBaseHz = 3400.0f; modeHissWearCut = 650.0f;
            break;
        case TapeEchoMode::AgedCassette:
            modeLpScale = 0.58f; modeHpHz = 185.0f; modeSatBias = 1.38f; modeModScale = 1.55f;
            modeMaxFb = 0.94f;   modeCross = 0.38f;
            modePreDb = 4.5f;    modePreHz = 1900.0f;
            modeBumpDb = 2.2f;   modeBumpHz = 108.0f; modeBumpQ = 0.95f;
            modeHissScale = 1.45f; modeHissBaseHz = 2600.0f; modeHissWearCut = 600.0f;
            break;
        case TapeEchoMode::DubDrift:
            modeLpScale = 0.80f; modeHpHz = 140.0f; modeSatBias = 1.45f; modeModScale = 1.45f;
            modeMaxFb = 1.04f;   modeCross = 0.52f;
            modePreDb = 3.5f;    modePreHz = 2000.0f;
            modeBumpDb = 2.0f;   modeBumpHz = 84.0f; modeBumpQ = 0.85f;
            modeHissScale = 1.15f; modeHissBaseHz = 2900.0f; modeHissWearCut = 500.0f;
            break;
        default:
            break;
    }

    // Progressive degradation filter cutoffs (higher wear -> darker, narrower vintage echo tails)
    const float wear = dsp::clampf (params.wear, 0.0f, 1.0f);
    const float targetLpCut = dsp::clampf ((7800.0f - wear * 6100.0f) * modeLpScale, 650.0f, 13000.0f);
    const float targetHpCut = modeHpHz + wear * 210.0f;
    const float targetHissCut = dsp::clampf (modeHissBaseHz - wear * modeHissWearCut, 1200.0f, 7500.0f);

    if (!filterCutInit_)
    {
        lpCutSm_.reset (targetLpCut);
        hpCutSm_.reset (targetHpCut);
        preGainSm_.reset (modePreDb);
        preFreqSm_.reset (modePreHz);
        bumpGainSm_.reset (modeBumpDb);
        bumpFreqSm_.reset (modeBumpHz);
        bumpQSm_.reset (modeBumpQ);
        hissCutSm_.reset (targetHissCut);

        const float poleLp = targetLpCut * kTwoPoleLpScale;
        lp1L_.setCutoff (poleLp, srF_);
        lp2L_.setCutoff (poleLp, srF_);
        lp1R_.setCutoff (poleLp, srF_);
        lp2R_.setCutoff (poleLp, srF_);
        hpL_.setCutoff (targetHpCut, srF_);
        hpR_.setCutoff (targetHpCut, srF_);

        preEmphL_.setCoeffs (modePreHz, modePreDb, sampleRate_, false);
        preEmphR_.setCoeffs (modePreHz, modePreDb, sampleRate_, false);
        deEmph1L_.setCoeffs (modePreHz, modePreDb, sampleRate_, true);
        deEmph1R_.setCoeffs (modePreHz, modePreDb, sampleRate_, true);
        deEmph2L_.setCoeffs (modePreHz, modePreDb, sampleRate_, true);
        deEmph2R_.setCoeffs (modePreHz, modePreDb, sampleRate_, true);
        deEmph3L_.setCoeffs (modePreHz, modePreDb, sampleRate_, true);
        deEmph3R_.setCoeffs (modePreHz, modePreDb, sampleRate_, true);

        wetBumpL_.setCoeffs (modeBumpHz, modeBumpQ, modeBumpDb, sampleRate_);
        wetBumpR_.setCoeffs (modeBumpHz, modeBumpQ, modeBumpDb, sampleRate_);
        fbBumpL_.setCoeffs (modeBumpHz, modeBumpQ, modeBumpDb, sampleRate_);
        fbBumpR_.setCoeffs (modeBumpHz, modeBumpQ, modeBumpDb, sampleRate_);

        hissLpL_.setCutoff (targetHissCut, srF_);
        hissLpR_.setCutoff (targetHissCut, srF_);

        lastLpCut_ = targetLpCut;
        lastHpCut_ = targetHpCut;
        lastPreGain_ = modePreDb;
        lastPreFreq_ = modePreHz;
        lastBumpGain_ = modeBumpDb;
        lastBumpFreq_ = modeBumpHz;
        lastBumpQ_ = modeBumpQ;
        lastHissCut_ = targetHissCut;
        filterCutInit_ = true;
    }

    const float safeFb = dsp::clampf (params.feedback, 0.0f, 1.0f);
    const float safeSat = dsp::clampf (params.saturation, 0.0f, 1.0f);
    const float safeWow = dsp::clampf (params.wow, 0.0f, 1.0f);
    const float safeFlutter = dsp::clampf (params.flutter, 0.0f, 1.0f);
    const float safeHiss = dsp::clampf (params.hiss, 0.0f, 1.0f);
    const float spread = dsp::clampf (params.stereoSpread, 0.0f, 1.0f);

    const float fb = dsp::clampf (safeFb * modeMaxFb, 0.0f, 1.06f);
    const float recDrive = dsp::clampf ((safeSat * 0.65f + wear * 0.14f) * modeSatBias, 0.0f, 1.35f);
    const float fbDrive = dsp::clampf ((safeSat * 0.95f + wear * 0.25f) * modeSatBias, 0.0f, 1.6f);

    // Incommensurate dual wow & flutter rates prevent audible cyclic repetition
    const float wowInc1 = (dsp::kTwoPiF * 0.37f) / srF_;
    const float wowInc2 = (dsp::kTwoPiF * 0.613f) / srF_;
    const float flutterInc1 = (dsp::kTwoPiF * 5.31f) / srF_;
    const float flutterInc2 = (dsp::kTwoPiF * 8.73f) / srF_;
    const float wowDepthSamples = srF_ * 0.0028f * safeWow * modeModScale;
    const float flutterDepthSamples = srF_ * 0.00028f * safeFlutter * modeModScale;
    const float driftDepthSamples = srF_ * 0.0018f * wear;
    const float tensionDepthSamples = srF_ * 0.0010f * wear;

    const float hissAmp = safeHiss * 0.0042f * (0.35f + wear * 1.25f) * modeHissScale;
    const float targetMix = active ? dsp::clampf (params.mix, 0.0f, 1.0f) : 0.0f;
    const float effCross = modeCross * (0.35f + 0.65f * spread);

    // Head activation mask, RMS level compensation, symmetric pan, and dedicated feedback tap
    const bool h1On = hc.h1Gain > 0.0f;
    const bool h2On = hc.h2Gain > 0.0f;
    const bool h3On = hc.h3Gain > 0.0f;
    const int activeHeads = (h1On ? 1 : 0) + (h2On ? 1 : 0) + (h3On ? 1 : 0);

    const float rmsSum = std::sqrt (hc.h1Gain * hc.h1Gain + hc.h2Gain * hc.h2Gain + hc.h3Gain * hc.h3Gain);
    const float headNorm = (rmsSum > 1.0f) ? (1.0f / rmsSum) : 1.0f;

    float pan1 = 0.0f, pan2 = 0.0f, pan3 = 0.0f;
    if (activeHeads == 3)
    {
        pan1 = -0.45f * spread;
        pan2 = 0.45f * spread;
        pan3 = 0.0f;
    }
    else if (activeHeads == 2)
    {
        bool assignedFirst = false;
        auto assignPan = [&] () -> float {
            if (!assignedFirst) { assignedFirst = true; return -0.45f * spread; }
            return 0.45f * spread;
        };
        if (h1On) pan1 = assignPan ();
        if (h2On) pan2 = assignPan ();
        if (h3On) pan3 = assignPan ();
    }
    // Single-head combos use a tiny fixed-time symmetric micro-width (+/-0.09 ms -> notch >2.7 kHz)
    // Multi-head combos rely on phase-coherent symmetric panning for zero mono cancellation.
    const float singleMicroSamples = (activeHeads == 1) ? (srF_ * 0.00009f * spread) : 0.0f;

    // Dedicated feedback tap matches longest active head (authentic RE-201 tape-loop behavior)
    int fbTapIdx = 1;
    float fbTapRatio = hc.h1Ratio;
    if (h3On)      { fbTapIdx = 3; fbTapRatio = hc.h3Ratio; }
    else if (h2On) { fbTapIdx = 2; fbTapRatio = hc.h2Ratio; }

    // Input-driven echo tail decay estimator for smooth, non-self-latching hiss gating
    const float activeLoopSec = std::max (0.04f, targetMs * 0.001f * fbTapRatio);
    const float safeEffFb = std::clamp (fb, 0.0f, 0.99f);
    const float envTauSec = (safeEffFb > 0.05f)
        ? std::clamp (activeLoopSec / -std::log (safeEffFb), 0.06f, 4.0f)
        : activeLoopSec;
    const float envDecayCoeff = std::exp (-1.0f / (envTauSec * srF_));

    float blockPeak = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const float dryL = dsp::sanitizeSample (ioL[i]);
        const float dryR = dsp::sanitizeSample (ioR[i]);
        const float inL = dryL + (extraSendL ? dsp::sanitizeSample (extraSendL[i]) : 0.0f);
        const float inR = dryR + (extraSendR ? dsp::sanitizeSample (extraSendR[i]) : 0.0f);

        // Gentle HPF on the tape record input only (preserves dry bass/chord weight)
        const float tapeInL = inHpL_.process (inL);
        const float tapeInR = inHpR_.process (inR);

        // Smooth degradation, emphasis, head bump, and hiss filter transitions
        const float curLpCut = lpCutSm_.process (targetLpCut);
        if (std::fabs (curLpCut - lastLpCut_) > 0.1f)
        {
            const float poleLp = curLpCut * kTwoPoleLpScale;
            lp1L_.setCutoff (poleLp, srF_);
            lp2L_.setCutoff (poleLp, srF_);
            lp1R_.setCutoff (poleLp, srF_);
            lp2R_.setCutoff (poleLp, srF_);
            lastLpCut_ = curLpCut;
        }
        const float curHpCut = hpCutSm_.process (targetHpCut);
        if (std::fabs (curHpCut - lastHpCut_) > 0.1f)
        {
            hpL_.setCutoff (curHpCut, srF_);
            hpR_.setCutoff (curHpCut, srF_);
            lastHpCut_ = curHpCut;
        }
        const float curPreGain = preGainSm_.process (modePreDb);
        const float curPreFreq = preFreqSm_.process (modePreHz);
        if (std::fabs (curPreGain - lastPreGain_) > 0.01f || std::fabs (curPreFreq - lastPreFreq_) > 0.5f)
        {
            preEmphL_.setCoeffs (curPreFreq, curPreGain, sampleRate_, false);
            preEmphR_.setCoeffs (curPreFreq, curPreGain, sampleRate_, false);
            deEmph1L_.setCoeffs (curPreFreq, curPreGain, sampleRate_, true);
            deEmph1R_.setCoeffs (curPreFreq, curPreGain, sampleRate_, true);
            deEmph2L_.setCoeffs (curPreFreq, curPreGain, sampleRate_, true);
            deEmph2R_.setCoeffs (curPreFreq, curPreGain, sampleRate_, true);
            deEmph3L_.setCoeffs (curPreFreq, curPreGain, sampleRate_, true);
            deEmph3R_.setCoeffs (curPreFreq, curPreGain, sampleRate_, true);
            lastPreGain_ = curPreGain;
            lastPreFreq_ = curPreFreq;
        }
        const float curBumpGain = bumpGainSm_.process (modeBumpDb);
        const float curBumpFreq = bumpFreqSm_.process (modeBumpHz);
        const float curBumpQ = bumpQSm_.process (modeBumpQ);
        if (std::fabs (curBumpGain - lastBumpGain_) > 0.01f ||
            std::fabs (curBumpFreq - lastBumpFreq_) > 0.1f ||
            std::fabs (curBumpQ - lastBumpQ_) > 0.005f)
        {
            wetBumpL_.setCoeffs (curBumpFreq, curBumpQ, curBumpGain, sampleRate_);
            wetBumpR_.setCoeffs (curBumpFreq, curBumpQ, curBumpGain, sampleRate_);
            fbBumpL_.setCoeffs (curBumpFreq, curBumpQ, curBumpGain, sampleRate_);
            fbBumpR_.setCoeffs (curBumpFreq, curBumpQ, curBumpGain, sampleRate_);
            lastBumpGain_ = curBumpGain;
            lastBumpFreq_ = curBumpFreq;
            lastBumpQ_ = curBumpQ;
        }
        const float curHissCut = hissCutSm_.process (targetHissCut);
        if (std::fabs (curHissCut - lastHissCut_) > 0.5f)
        {
            hissLpL_.setCutoff (curHissCut, srF_);
            hissLpR_.setCutoff (curHissCut, srF_);
            lastHissCut_ = curHissCut;
        }

        // Smooth tape transport speed glide
        const float curMs = delayMsSm_.process (targetMs);
        const float baseSamples = curMs * 0.001f * srF_;

        // Dual SR-normalized OU drift (capstan + slower tape tension)
        driftState_ = dsp::sanitizeSample (driftState_ + rng_.nextBipolar () * driftNoiseGain_ - driftState_ * driftLeak_);
        tensionState_ = dsp::sanitizeSample (tensionState_ + rng_.nextBipolar () * tensionNoiseGain_ - tensionState_ * tensionLeak_);

        // Organic motor speed breathing: slow drift subtly warps the incommensurate wow/flutter oscillators
        const float speedWarp = 1.0f + dsp::clampf (driftState_ * 0.18f + tensionState_ * 0.12f, -0.15f, 0.15f);
        wowPhase1_ += wowInc1 * speedWarp;
        if (wowPhase1_ > dsp::kTwoPiF) wowPhase1_ -= dsp::kTwoPiF;
        wowPhase2_ += wowInc2 * (1.0f - (speedWarp - 1.0f) * 0.5f);
        if (wowPhase2_ > dsp::kTwoPiF) wowPhase2_ -= dsp::kTwoPiF;
        flutterPhase1_ += flutterInc1 * speedWarp;
        if (flutterPhase1_ > dsp::kTwoPiF) flutterPhase1_ -= dsp::kTwoPiF;
        flutterPhase2_ += flutterInc2;
        if (flutterPhase2_ > dsp::kTwoPiF) flutterPhase2_ -= dsp::kTwoPiF;

        const float flutterEnv = 0.78f + 0.22f * std::sin (wowPhase2_);
        const float driftTerm = driftState_ * driftDepthSamples + tensionState_ * tensionDepthSamples;

        auto computeHeadMod = [&] (float wOff, float fOff, float dScale) noexcept -> float {
            const float wow = (0.68f * std::sin (wowPhase1_ + wOff)
                             + 0.32f * std::sin (wowPhase2_ + wOff * 1.37f)) * wowDepthSamples;
            const float flut = (0.65f * std::sin (flutterPhase1_ + fOff)
                              + 0.35f * std::sin (flutterPhase2_ + fOff * 1.29f)) * flutterDepthSamples * flutterEnv;
            return wow + flut + driftTerm * dScale;
        };

        const float mod1 = h1On ? computeHeadMod (0.00f, 0.00f, 0.94f) : 0.0f;
        const float mod2 = h2On ? computeHeadMod (2.094f, 1.72f, 1.00f) : 0.0f;
        const float mod3 = h3On ? computeHeadMod (4.189f, 3.89f, 1.06f) : 0.0f;

        // Read active playback heads and apply coherent per-head de-emphasis
        float raw1L = 0.0f, raw1R = 0.0f;
        float raw2L = 0.0f, raw2R = 0.0f;
        float raw3L = 0.0f, raw3R = 0.0f;

        if (h1On)
        {
            const float d1 = baseSamples * hc.h1Ratio + mod1;
            raw1L = deEmph1L_.process (readHermite (bufL_, d1 - singleMicroSamples));
            raw1R = deEmph1R_.process (readHermite (bufR_, d1 + singleMicroSamples));
        }
        else
        {
            deEmph1L_.reset ();
            deEmph1R_.reset ();
        }

        if (h2On)
        {
            const float d2 = baseSamples * hc.h2Ratio + mod2;
            raw2L = deEmph2L_.process (readHermite (bufL_, d2 - singleMicroSamples));
            raw2R = deEmph2R_.process (readHermite (bufR_, d2 + singleMicroSamples));
        }
        else
        {
            deEmph2L_.reset ();
            deEmph2R_.reset ();
        }

        if (h3On)
        {
            const float d3 = baseSamples * hc.h3Ratio + mod3;
            raw3L = deEmph3L_.process (readHermite (bufL_, d3 - singleMicroSamples));
            raw3R = deEmph3R_.process (readHermite (bufR_, d3 + singleMicroSamples));
        }
        else
        {
            deEmph3L_.reset ();
            deEmph3R_.reset ();
        }

        // Symmetric stereo distribution preserving exact mono sum (L+R) across all head combos
        float wetSumL = 0.0f;
        float wetSumR = 0.0f;
        if (h1On)
        {
            const float hL = raw1L * hc.h1Gain;
            const float hR = raw1R * hc.h1Gain;
            const float mid = 0.5f * (hL + hR);
            const float side = 0.5f * (hL - hR);
            wetSumL += mid * (1.0f - pan1) + side;
            wetSumR += mid * (1.0f + pan1) - side;
        }
        if (h2On)
        {
            const float hL = raw2L * hc.h2Gain;
            const float hR = raw2R * hc.h2Gain;
            const float mid = 0.5f * (hL + hR);
            const float side = 0.5f * (hL - hR);
            wetSumL += mid * (1.0f - pan2) + side;
            wetSumR += mid * (1.0f + pan2) - side;
        }
        if (h3On)
        {
            const float hL = raw3L * hc.h3Gain;
            const float hR = raw3R * hc.h3Gain;
            const float mid = 0.5f * (hL + hR);
            const float side = 0.5f * (hL - hR);
            wetSumL += mid * (1.0f - pan3) + side;
            wetSumR += mid * (1.0f + pan3) - side;
        }

        // RMS-compensated multi-head output + subtle playback head bump
        const float wetL = wetBumpL_.process (wetSumL * headNorm);
        const float wetR = wetBumpR_.process (wetSumR * headNorm);

        // Dedicated feedback tap (un-scaled longest active head) for authentic circulating echoes
        const float fbTapL = (fbTapIdx == 3) ? raw3L : ((fbTapIdx == 2) ? raw2L : raw1L);
        const float fbTapR = (fbTapIdx == 3) ? raw3R : ((fbTapIdx == 2) ? raw2R : raw1R);

        // Symmetric cross-feedback + head bump + HPF + gentle 2-pole LP progressive degradation
        const float fbCrossL = fbTapL * (1.0f - effCross) + fbTapR * effCross;
        const float fbCrossR = fbTapR * (1.0f - effCross) + fbTapL * effCross;
        float fbL = lp2L_.process (lp1L_.process (hpL_.process (fbBumpL_.process (fbCrossL))));
        float fbR = lp2R_.process (lp1R_.process (hpR_.process (fbBumpR_.process (fbCrossR))));

        // Smooth hiss gating follows input activity + decaying feedback tail (bit-exact silent at idle, no self-latching)
        const float inPeak = std::max (std::fabs (inL), std::fabs (inR));
        echoEnv_ = std::max (inPeak, echoEnv_ * envDecayCoeff);
        if (echoEnv_ < 1.0e-7f) echoEnv_ = 0.0f;

        const bool hissEnabled = (hissAmp > 0.00001f && active);
        const float targetGate = hissEnabled ? dsp::clampf (echoEnv_ / 0.01f, 0.0f, 1.0f) : 0.0f;
        const float gCoeff = (targetGate > hissGate_) ? hissAtkCoeff_ : hissRelCoeff_;
        hissGate_ += gCoeff * (targetGate - hissGate_);
        if (targetGate == 0.0f && hissGate_ < 1.0e-5f) hissGate_ = 0.0f;

        if (hissGate_ > 0.0f && hissEnabled)
        {
            const float hissL = hissLpL_.process (rng_.nextBipolar ()) * hissAmp * hissGate_;
            const float hissR = hissLpR_.process (rng_.nextBipolar ()) * hissAmp * hissGate_;
            fbL += hissL;
            fbR += hissR;
        }
        else if (hissGate_ == 0.0f)
        {
            hissLpL_.reset ();
            hissLpR_.reset ();
        }

        // Soft magnetic saturation in feedback path + pre-emphasized soft record saturation
        const float fbSatL = tapeSoftSaturate (fbL, fbDrive, 1.4f, 0.055f);
        const float fbSatR = tapeSoftSaturate (fbR, fbDrive, 1.4f, 0.055f);
        const float preRecL = preEmphL_.process (tapeInL * 0.78f + fbSatL * fb);
        const float preRecR = preEmphR_.process (tapeInR * 0.78f + fbSatR * fb);
        const float recordL = dsp::softLimit (tapeSoftSaturate (preRecL, recDrive, 1.15f, 0.045f));
        const float recordR = dsp::softLimit (tapeSoftSaturate (preRecR, recDrive, 1.15f, 0.045f));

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
