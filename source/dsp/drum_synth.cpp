#include "drum_synth.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

//------------------------------------------------------------------------
void DrumSynth::prepare (double sampleRate) noexcept
{
    srF_ = static_cast<float> (dsp::safeSampleRate (sampleRate));
    reset ();
}

//------------------------------------------------------------------------
void DrumSynth::reset () noexcept
{
    for (auto& vs : v_) vs = VoiceState {};
    roomL_.fill (0.0f);
    roomR_.fill (0.0f);
    rPosL_ = 0; rPosR_ = 0;
    rLpL_ = 0.0f; rLpR_ = 0.0f;
}

//------------------------------------------------------------------------
void DrumSynth::trigger (uint8_t voice, float velocity) noexcept
{
    if (voice >= kDrumVoiceCount) return;
    auto& vs = v_[voice];
    vs.active = true;
    vs.phase = 0.0f;
    vs.env = 1.0f;
    vs.env2 = 1.0f;
    vs.vel = dsp::clampf (velocity, 0.1f, 1.0f);
    vs.filter.reset ();
}

//------------------------------------------------------------------------
void DrumSynth::processBlock (float* outL, float* outR, float* echoSendL, float* echoSendR,
                              int numSamples, float echoSendAmt, const DrumSynthParams& params) noexcept
{
    const float kDecay = std::exp (-1.0f / (0.16f * srF_));
    const float kPitchDec = std::exp (-1.0f / (0.028f * srF_));
    const float sDecay = std::exp (-1.0f / (0.11f * srF_));
    const float sBodyDec = std::exp (-1.0f / (0.055f * srF_));
    const float chDecay = std::exp (-1.0f / (0.036f * srF_));
    const float ohDecay = std::exp (-1.0f / (0.24f * srF_));
    const float rimDecay = std::exp (-1.0f / (0.068f * srF_));
    const float shDecay = std::exp (-1.0f / (0.042f * srF_));

    for (int i = 0; i < numSamples; ++i)
    {
        float mixL = 0.0f;
        float mixR = 0.0f;
        float sendRev = 0.0f;

        // 0: Warm Analog Kick
        if (v_[kDrumKick].active)
        {
            auto& k = v_[kDrumKick];
            k.env *= kDecay;
            k.env2 *= kPitchDec;
            const float f = 49.0f + 135.0f * k.env2;
            k.phase += (dsp::kTwoPiF * f) / srF_;
            if (k.phase > dsp::kTwoPiF) k.phase -= dsp::kTwoPiF;
            const float click = rng_.nextBipolar () * k.env2 * k.env2 * 0.22f;
            float s = (std::sin (k.phase) * 1.15f + click) * k.env * k.vel;
            s = dsp::tapeSaturate (s, 0.35f + params.drive * 0.6f);
            mixL += s * 0.72f;
            mixR += s * 0.72f;
            sendRev += s * 0.08f;
            if (k.env < 0.001f) k.active = false;
        }

        // 1: Vintage Snare (woody body + filtered noise)
        if (v_[kDrumSnare].active)
        {
            auto& sn = v_[kDrumSnare];
            sn.env *= sDecay;
            sn.env2 *= sBodyDec;
            const float f = 178.0f + 70.0f * sn.env2;
            sn.phase += (dsp::kTwoPiF * f) / srF_;
            if (sn.phase > dsp::kTwoPiF) sn.phase -= dsp::kTwoPiF;
            const float body = std::sin (sn.phase) * sn.env2 * 0.58f;
            sn.filter.setCoeffs (2100.0f, 0.9f, srF_);
            const float noise = sn.filter.processHP (rng_.nextBipolar ()) * sn.env * 0.56f;
            const float s = (body + noise) * sn.vel;
            mixL += s * 0.52f;
            mixR += s * 0.52f;
            sendRev += s * 0.45f;
            if (sn.env < 0.001f && sn.env2 < 0.001f) sn.active = false;
        }

        // 2: Closed Hi-Hat (crisp band-passed metallic noise)
        if (v_[kDrumClosedHat].active)
        {
            auto& h = v_[kDrumClosedHat];
            h.env *= chDecay;
            h.filter.setCoeffs (7600.0f, 1.4f, srF_);
            const float s = h.filter.processHP (rng_.nextBipolar ()) * h.env * h.vel * 0.32f;
            mixL += s * 0.85f;
            mixR += s * 1.15f;
            sendRev += s * 0.14f;
            if (h.env < 0.002f) h.active = false;
        }

        // 3: Open Hi-Hat
        if (v_[kDrumOpenHat].active)
        {
            auto& h = v_[kDrumOpenHat];
            h.env *= ohDecay;
            h.filter.setCoeffs (6900.0f, 1.1f, srF_);
            const float s = h.filter.processHP (rng_.nextBipolar ()) * h.env * h.vel * 0.28f;
            mixL += s * 0.85f;
            mixR += s * 1.15f;
            sendRev += s * 0.25f;
            if (h.env < 0.002f) h.active = false;
        }

        // 4: Clap / Rimshot
        if (v_[kDrumClapRim].active)
        {
            auto& r = v_[kDrumClapRim];
            r.env *= rimDecay;
            r.phase += (dsp::kTwoPiF * 485.0f) / srF_;
            if (r.phase > dsp::kTwoPiF) r.phase -= dsp::kTwoPiF;
            r.filter.setCoeffs (1450.0f, 2.2f, srF_);
            const float snap = r.filter.processBP (rng_.nextBipolar () * 1.8f + std::sin (r.phase) * 0.65f);
            const float s = snap * r.env * r.vel * 0.50f;
            mixL += s * 1.08f;
            mixR += s * 0.92f;
            sendRev += s * 0.42f;
            if (r.env < 0.001f) r.active = false;
        }

        // 5: Lo-Fi Shaker
        if (v_[kDrumShaker].active)
        {
            auto& sh = v_[kDrumShaker];
            sh.env *= shDecay;
            sh.filter.setCoeffs (5200.0f, 1.9f, srF_);
            const float s = sh.filter.processBP (rng_.nextBipolar ()) * sh.env * sh.vel * 0.30f;
            mixL += s * 1.15f;
            mixR += s * 0.82f;
            sendRev += s * 0.16f;
            if (sh.env < 0.002f) sh.active = false;
        }

        // Drum bus tape warmth
        if (params.drive > 0.02f)
        {
            mixL = dsp::tapeSaturate (mixL, params.drive * 0.9f);
            mixR = dsp::tapeSaturate (mixR, params.drive * 0.9f);
        }

        // Built-in compact drum room reverb (sample-rate independent damping)
        if (params.reverb > 0.01f)
        {
            const float fb = 0.52f;
            const float dampCoeff = 1.0f - std::exp (-dsp::kTwoPiF * 3100.0f / srF_);
            const float rl = roomL_[rPosL_];
            const float rr = roomR_[rPosR_];
            rLpL_ += dampCoeff * (rl - rLpL_);
            rLpR_ += dampCoeff * (rr - rLpR_);
            roomL_[rPosL_] = dsp::sanitizeSample (sendRev * 0.6f + rLpR_ * fb);
            roomR_[rPosR_] = dsp::sanitizeSample (sendRev * 0.6f + rLpL_ * fb);
            if (++rPosL_ >= kRoomLenL) rPosL_ = 0;
            if (++rPosR_ >= kRoomLenR) rPosR_ = 0;

            mixL += rLpL_ * params.reverb * 0.55f;
            mixR += rLpR_ * params.reverb * 0.55f;
        }

        const float outGain = params.level * 0.72f;
        const float dl = dsp::sanitizeSample (mixL * outGain);
        const float dr = dsp::sanitizeSample (mixR * outGain);

        outL[i] += dl;
        outR[i] += dr;

        if (echoSendL && echoSendR && echoSendAmt > 0.005f)
        {
            echoSendL[i] += dl * echoSendAmt;
            echoSendR[i] += dr * echoSendAmt;
        }
    }
}

} // namespace GoldenOrchid
