#include "synth_voice.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid::dsp {
// Intentionally empty, helpers live in dsp_utils.h
}

namespace GoldenOrchid {

//------------------------------------------------------------------------
void PolySynthEngine::prepare (double sampleRate) noexcept
{
    sampleRate_ = dsp::safeSampleRate (sampleRate);
    srF_ = static_cast<float> (sampleRate_);
    cutoffSm_.setSampleRate (sampleRate_, 10.0f);
    levelSm_.setSampleRate (sampleRate_, 10.0f);
    cutoffSm_.reset (0.68f);
    levelSm_.reset (0.78f);
    reset ();
}

//------------------------------------------------------------------------
void PolySynthEngine::reset () noexcept
{
    for (auto& v : voices_)
    {
        v = SynthVoice {};
    }
    chorusL_.fill (0.0f);
    chorusR_.fill (0.0f);
    chorusWrite_ = 0;
    chorusLfoPhase_ = 0.0f;
    tremPhase_ = 0.0f;
}

//------------------------------------------------------------------------
void PolySynthEngine::noteOn (int8_t pitch, float velocity, const SynthParams& params) noexcept
{
    const float vel = dsp::clampf (velocity, 0.05f, 1.0f);

    // Reuse existing voice with same pitch to avoid phasing pile-ups
    SynthVoice* chosen = nullptr;
    for (auto& v : voices_)
    {
        if (v.active && v.pitch == pitch)
        {
            chosen = &v;
            break;
        }
    }

    // Otherwise grab free voice
    if (!chosen)
    {
        for (auto& v : voices_)
        {
            if (!v.active)
            {
                chosen = &v;
                break;
            }
        }
    }

    // Otherwise steal oldest released voice, or oldest active voice
    if (!chosen)
    {
        SynthVoice* oldest = &voices_[0];
        for (auto& v : voices_)
        {
            if (!v.held && oldest->held) oldest = &v;
            else if (v.held == oldest->held && v.age < oldest->age) oldest = &v;
        }
        chosen = oldest;
    }

    auto& v = *chosen;
    v.active = true;
    v.held = true;
    v.pitch = pitch;
    v.velocity = vel;
    v.freqHz = dsp::midiToFreq (static_cast<float> (pitch));
    v.age = ++ageCounter_;

    // Organic pan distribution across chord voices
    v.pan = ((pitch % 12) - 5.5f) * 0.075f;

    // Slight random free-running start phase for warm analog chorus effect
    v.phase1 = rng_.nextUnipolar () * 0.15f;
    v.phase2 = rng_.nextUnipolar () * 0.25f;
    v.phaseSub = 0.0f;
    v.driftPhase = rng_.nextUnipolar () * dsp::kTwoPiF;
    v.driftRate = 0.22f + rng_.nextUnipolar () * 0.35f;
    v.driftOffset = rng_.nextBipolar () * 0.004f; // subtle analog calibration offset
    for (int o = 0; o < 4; ++o) v.fmPhase[o] = 0.0f;
    v.fmFbPrev = 0.0f;
    v.hammerEnv = 1.0f;

    const float atkSec = dsp::normToExp (params.attack, 0.0015f, 2.2f);
    const float decSec = dsp::normToExp (params.decay, 0.025f, 4.0f);
    const float relSec = dsp::normToExp (params.release, 0.015f, 4.2f);
    v.ampEnv.setParameters (atkSec, decSec, params.sustain, relSec, srF_);
    v.modEnv.setParameters (std::max (0.001f, atkSec * 0.5f),
                            std::max (0.03f, decSec * 0.75f),
                            params.sustain * 0.35f,
                            std::max (0.02f, relSec * 0.8f), srF_);
    v.ampEnv.noteOn ();
    v.modEnv.noteOn ();
}

//------------------------------------------------------------------------
void PolySynthEngine::noteOff (int8_t pitch) noexcept
{
    for (auto& v : voices_)
    {
        if (v.active && v.pitch == pitch && v.held)
        {
            v.held = false;
            v.ampEnv.noteOff ();
            v.modEnv.noteOff ();
        }
    }
}

//------------------------------------------------------------------------
void PolySynthEngine::allNotesOff () noexcept
{
    for (auto& v : voices_)
    {
        if (v.active)
        {
            v.held = false;
            v.ampEnv.noteOff ();
            v.modEnv.noteOff ();
        }
    }
}

//------------------------------------------------------------------------
int PolySynthEngine::activeVoiceCount () const noexcept
{
    int c = 0;
    for (const auto& v : voices_)
        if (v.active) ++c;
    return c;
}

//------------------------------------------------------------------------
float PolySynthEngine::renderVA (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept
{
    // Organic analog pitch drift
    v.driftPhase += (dsp::kTwoPiF * v.driftRate) / srF_;
    if (v.driftPhase > dsp::kTwoPiF) v.driftPhase -= dsp::kTwoPiF;
    const float drift = 1.0f + (std::sin (v.driftPhase) * 0.0035f + v.driftOffset) * (0.2f + params.detune * 1.4f);

    const float detuneRatio = 1.0f + params.detune * 0.011f;
    const float f1 = v.freqHz * drift;
    const float f2 = v.freqHz * drift * detuneRatio;
    const float fSub = v.freqHz * 0.5f * drift;

    const float dt1 = dsp::clampf (f1 / srF_, 0.0001f, 0.45f);
    const float dt2 = dsp::clampf (f2 / srF_, 0.0001f, 0.45f);
    const float dtSub = dsp::clampf (fSub / srF_, 0.0001f, 0.45f);

    v.phase1 += dt1; if (v.phase1 >= 1.0f) v.phase1 -= 1.0f;
    v.phase2 += dt2; if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;
    v.phaseSub += dtSub; if (v.phaseSub >= 1.0f) v.phaseSub -= 1.0f;

    // Tone blends saw -> warm pulse/PWM-like richness
    const float pwm = 0.5f + 0.22f * std::sin (v.driftPhase * 1.7f) * params.detune;
    const float osc1 = (1.0f - params.tone * 0.55f) * dsp::blepSaw (v.phase1, dt1)
                     + (params.tone * 0.55f) * dsp::blepPulse (v.phase1, dt1, pwm);
    const float osc2 = dsp::blepSaw (v.phase2, dt2);
    const float sub = std::sin (v.phaseSub * dsp::kTwoPiF) * 0.34f;

    float sig = (osc1 * 0.52f + osc2 * 0.44f + sub) * (0.65f + v.velocity * 0.35f);
    if (params.drive > 0.01f)
    {
        sig = dsp::tapeSaturate (sig, params.drive * 0.85f);
    }

    // ZDF SVF filter with key tracking + envelope modulation
    const float baseCut = dsp::normToExp (params.cutoff, 90.0f, 13500.0f);
    const float envOctaves = params.filterEnv * envM * 4.5f;
    const float keyTrack = std::pow (2.0f, (static_cast<float> (v.pitch) - 60.0f) / 24.0f);
    const float fc = dsp::clampf (baseCut * std::pow (2.0f, envOctaves) * keyTrack, 60.0f, srF_ * 0.44f);
    const float q = 0.7f + params.reso * 6.5f;

    v.filter.setCoeffs (fc, q, srF_);
    return v.filter.processLP (sig) * envA * v.velocity * 0.72f;
}

//------------------------------------------------------------------------
float PolySynthEngine::renderFM (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept
{
    // Subtle stereo/organic pitch drift
    v.driftPhase += (dsp::kTwoPiF * v.driftRate) / srF_;
    if (v.driftPhase > dsp::kTwoPiF) v.driftPhase -= dsp::kTwoPiF;
    const float drift = 1.0f + std::sin (v.driftPhase) * 0.002f * params.detune;
    const float f0 = v.freqHz * drift;
    const float baseInc = (dsp::kTwoPiF * f0) / srF_;

    // Select 1 of 4 classic FM algorithms from Tone parameter
    const float safeTone = dsp::clampf (params.tone, 0.0f, 1.0f);
    const int algo = std::clamp (static_cast<int> (safeTone * 3.99f), 0, 3);
    const float bright = 0.35f + params.cutoff * 2.2f;
    const float idxScale = (0.4f + params.reso * 2.4f + params.filterEnv * envM * 2.0f) * v.velocity * bright;

    // Ratios
    float r1 = 1.0f, r2 = 1.0f, r3 = 2.0f, r4 = 7.0f;
    if (algo == 0)      { r1 = 1.0f; r2 = 1.0f; r3 = 1.0f; r4 = 14.0f; } // DX Classic Electric Piano tine!
    else if (algo == 1) { r1 = 1.0f; r2 = 2.0f; r3 = 1.0f; r4 = 3.0f;  } // Warm Pad / Brass stack
    else if (algo == 2) { r1 = 1.0f; r2 = 2.0f; r3 = 3.0f; r4 = 5.0f;  } // Glass Bells / Organ
    else                { r1 = 1.0f; r2 = 1.5f; r3 = 2.0f; r4 = 4.0f;  } // Complex Golden Metallic

    // Advance operator phases
    v.fmPhase[0] += baseInc * r1;
    v.fmPhase[1] += baseInc * r2;
    v.fmPhase[2] += baseInc * r3 * (1.0f + params.detune * 0.004f);
    v.fmPhase[3] += baseInc * r4;
    for (int o = 0; o < 4; ++o)
        if (v.fmPhase[o] > dsp::kTwoPiF) v.fmPhase[o] -= dsp::kTwoPiF;

    float sig = 0.0f;
    if (algo == 0)
    {
        // Classic 2-branch EP: (4->3 bell tine) + (2->1 warm body)
        const float op4 = std::sin (v.fmPhase[3]);
        const float tineEnv = envM * envM;
        const float op3 = std::sin (v.fmPhase[2] + op4 * (0.45f * idxScale * tineEnv));
        const float op2 = std::sin (v.fmPhase[1]);
        const float op1 = std::sin (v.fmPhase[0] + op2 * (0.85f * idxScale * envM));
        sig = op1 * 0.72f + op3 * 0.28f;
    }
    else if (algo == 1)
    {
        // Stacked 4->3->2->1 warm FM brass/pad
        const float op4 = std::sin (v.fmPhase[3]);
        const float op3 = std::sin (v.fmPhase[2] + op4 * (0.35f * idxScale * envM));
        const float op2 = std::sin (v.fmPhase[1] + op3 * (0.55f * idxScale * envM));
        const float op1 = std::sin (v.fmPhase[0] + op2 * (0.85f * idxScale * (0.25f + 0.75f * envM)));
        sig = op1 * 0.85f;
    }
    else if (algo == 2)
    {
        // Parallel glass organ/bells modulated by op4
        const float op4 = std::sin (v.fmPhase[3]) * (0.4f * idxScale * envM);
        const float op1 = std::sin (v.fmPhase[0] + op4 * 0.5f);
        const float op2 = std::sin (v.fmPhase[1] + op4 * 0.7f);
        const float op3 = std::sin (v.fmPhase[2] + op4 * 0.4f);
        sig = op1 * 0.52f + op2 * 0.30f + op3 * 0.22f * envM;
    }
    else
    {
        // Feedback op4 -> op3 -> op2 + op1
        const float fb = v.fmFbPrev * (0.2f + params.detune * 0.65f);
        const float op4 = std::sin (v.fmPhase[3] + fb);
        v.fmFbPrev = op4;
        const float op3 = std::sin (v.fmPhase[2] + op4 * (0.5f * idxScale * envM));
        const float op2 = std::sin (v.fmPhase[1] + op3 * (0.7f * idxScale * envM));
        const float op1 = std::sin (v.fmPhase[0] + op3 * 0.35f * idxScale);
        sig = op1 * 0.58f + op2 * 0.42f;
    }

    if (params.drive > 0.01f)
    {
        sig = dsp::tapeSaturate (sig, params.drive * 0.75f);
    }

    // Gentle output LP filter keeps FM silky & warm
    const float fc = dsp::clampf (dsp::normToExp (params.cutoff, 300.0f, 15500.0f), 120.0f, srF_ * 0.44f);
    v.filter.setCoeffs (fc, 0.72f, srF_);
    return v.filter.processLP (sig) * envA * v.velocity * 0.68f;
}

//------------------------------------------------------------------------
float PolySynthEngine::renderReed (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept
{
    // Vintage Wurlitzer/EP physical-inspired reed model
    v.driftPhase += (dsp::kTwoPiF * (0.4f + v.driftRate)) / srF_;
    if (v.driftPhase > dsp::kTwoPiF) v.driftPhase -= dsp::kTwoPiF;

    const float f0 = v.freqHz * (1.0f + std::sin (v.driftPhase) * 0.0012f * params.detune);
    const float inc = f0 / srF_;
    v.phase1 += inc; if (v.phase1 >= 1.0f) v.phase1 -= 1.0f;

    const float p = v.phase1 * dsp::kTwoPiF;

    // Characteristic reed harmonics: strong fundamental, gentle even 2nd, woody 3rd, bell-like 5.4x transient
    const float h1 = std::sin (p);
    const float h2 = std::sin (2.0f * p) * (0.14f + v.velocity * 0.22f + params.tone * 0.20f) * (0.35f + 0.65f * envM);
    const float h3 = std::sin (3.0f * p) * (0.08f + params.reso * 0.16f) * envM;
    const float tineRatio = 5.42f;
    v.phase2 += (f0 * tineRatio) / srF_;
    if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;
    const float bell = std::sin (v.phase2 * dsp::kTwoPiF) * (0.08f + params.tone * 0.22f) * (envM * envM * envM) * v.velocity;

    // Felt hammer strike noise burst (~7 ms, sample-rate independent)
    const float hammerDecay = std::exp (-1.0f / (0.007f * srF_));
    v.hammerEnv *= hammerDecay;
    const float hammer = rng_.nextBipolar () * v.hammerEnv * (0.09f + params.tone * 0.14f) * v.velocity;

    float sig = (h1 * 0.78f + h2 + h3 + bell + hammer);

    // Classic electric reed bark (velocity-dependent asymmetric overdrive!)
    const float barkDrive = params.drive * 0.95f + v.velocity * v.velocity * 0.32f;
    sig = dsp::tapeSaturate (sig, barkDrive);

    const float fc = dsp::clampf (dsp::normToExp (params.cutoff, 280.0f, 11000.0f) * (0.65f + 0.7f * envM), 150.0f, srF_ * 0.42f);
    v.filter.setCoeffs (fc, 0.75f + params.reso * 1.2f, srF_);
    return v.filter.processLP (sig) * envA * v.velocity * 0.76f;
}

//------------------------------------------------------------------------
float PolySynthEngine::renderTapeKeys (SynthVoice& v, const SynthParams& params, float envA, float envM) noexcept
{
    // Golden Orchid Signature Engine: dreamy Mellotron / tape-organ / vintage string-synth
    v.driftPhase += (dsp::kTwoPiF * (0.65f + v.driftRate * 0.8f)) / srF_;
    if (v.driftPhase > dsp::kTwoPiF) v.driftPhase -= dsp::kTwoPiF;

    // Authentic subtle tape wow & flutter pitch wobble
    const float wow = std::sin (v.driftPhase) * 0.0045f * (0.35f + params.detune * 1.6f);
    const float flutter = std::sin (v.driftPhase * 6.3f) * 0.0014f * params.detune;
    const float f1 = v.freqHz * (1.0f + wow + flutter);
    const float f2 = f1 * (1.0f + 0.0055f + params.detune * 0.009f); // chorus tape track
    const float fOct = f1 * 2.0f;

    const float dt1 = dsp::clampf (f1 / srF_, 0.0001f, 0.45f);
    const float dt2 = dsp::clampf (f2 / srF_, 0.0001f, 0.45f);
    const float dtO = dsp::clampf (fOct / srF_, 0.0001f, 0.45f);

    v.phase1 += dt1; if (v.phase1 >= 1.0f) v.phase1 -= 1.0f;
    v.phase2 += dt2; if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;
    v.phaseSub += dtO; if (v.phaseSub >= 1.0f) v.phaseSub -= 1.0f;

    // Warm hollow organ/flute-strings blend
    const float saw1 = dsp::blepSaw (v.phase1, dt1);
    const float saw2 = dsp::blepSaw (v.phase2, dt2);
    const float flute = std::sin (v.phase1 * dsp::kTwoPiF);
    const float oct = std::sin (v.phaseSub * dsp::kTwoPiF) * (0.18f + params.tone * 0.30f);

    float raw = (saw1 * 0.32f + saw2 * 0.32f + flute * 0.42f + oct);

    // Subtle vintage tape breath/hiss
    raw += rng_.nextBipolar () * 0.004f * (0.3f + params.detune);

    // Formant band-pass blends nostalgic choir/reed body
    const float formantHz = 450.0f + params.tone * 1450.0f;
    v.formantBp.setCoeffs (formantHz, 1.35f + params.reso * 2.2f, srF_);
    const float body = v.formantBp.processBP (raw);
    float sig = raw * 0.62f + body * 0.58f;

    // Tape compression warmth
    sig = dsp::tapeSaturate (sig, 0.25f + params.drive * 0.85f);

    const float fc = dsp::clampf (dsp::normToExp (params.cutoff, 180.0f, 8200.0f) * (0.7f + 0.55f * envM), 140.0f, srF_ * 0.40f);
    v.filter.setCoeffs (fc, 0.72f + params.reso * 1.4f, srF_);
    return v.filter.processLP (sig) * envA * v.velocity * 0.74f;
}

//------------------------------------------------------------------------
float PolySynthEngine::renderVoice (SynthVoice& v, const SynthParams& params) noexcept
{
    const float envA = v.ampEnv.process ();
    const float envM = v.modEnv.process ();

    if (!v.ampEnv.isActive ())
    {
        v.active = false;
        return 0.0f;
    }

    switch (params.engine)
    {
        case SynthEngineType::VirtualAnalog: return renderVA (v, params, envA, envM);
        case SynthEngineType::FM:            return renderFM (v, params, envA, envM);
        case SynthEngineType::ReedPiano:     return renderReed (v, params, envA, envM);
        case SynthEngineType::TapeKeys:      return renderTapeKeys (v, params, envA, envM);
        default:                             return renderVA (v, params, envA, envM);
    }
}

//------------------------------------------------------------------------
void PolySynthEngine::processBlock (float* outL, float* outR, int numSamples,
                                    const SynthParams& params) noexcept
{
    const float chorusDepth = dsp::clampf (params.chorus, 0.0f, 1.0f);
    const float lfoInc = (dsp::kTwoPiF * 0.68f) / srF_;
    const float tremInc = (dsp::kTwoPiF * 4.4f) / srF_;
    const bool isReed = (params.engine == SynthEngineType::ReedPiano);

    for (int i = 0; i < numSamples; ++i)
    {
        const float level = levelSm_.process (params.level);
        SynthParams smoothed = params;
        smoothed.cutoff = cutoffSm_.process (dsp::clampf (params.cutoff, 0.0f, 1.0f));
        float sumL = 0.0f;
        float sumR = 0.0f;

        for (auto& v : voices_)
        {
            if (!v.active) continue;
            const float s = renderVoice (v, smoothed);
            const float panR = 0.5f * (1.0f + v.pan);
            const float panL = 1.0f - panR;
            sumL += s * panL * 1.4f;
            sumR += s * panR * 1.4f;
        }

        // Normalize polyphonic headroom gently so thick 6-note chords never harsh-clip
        sumL *= 0.44f;
        sumR *= 0.44f;

        // Post modulation: Stereo Tremolo for Reed Piano, lush Analog Chorus for others
        if (isReed && chorusDepth > 0.01f)
        {
            tremPhase_ += tremInc;
            if (tremPhase_ > dsp::kTwoPiF) tremPhase_ -= dsp::kTwoPiF;
            const float trem = std::sin (tremPhase_) * chorusDepth * 0.42f;
            sumL *= (1.0f + trem);
            sumR *= (1.0f - trem);
        }
        else if (chorusDepth > 0.01f)
        {
            chorusL_[chorusWrite_] = sumL;
            chorusR_[chorusWrite_] = sumR;

            chorusLfoPhase_ += lfoInc;
            if (chorusLfoPhase_ > dsp::kTwoPiF) chorusLfoPhase_ -= dsp::kTwoPiF;

            const float baseDelay = srF_ * 0.012f; // 12 ms Juno-style stereo chorus
            const float modAmp = srF_ * 0.0045f * chorusDepth;
            const float dL = baseDelay + std::sin (chorusLfoPhase_) * modAmp;
            const float dR = baseDelay + std::cos (chorusLfoPhase_) * modAmp;

            auto readDelay = [&] (const std::array<float, kChorusDelayLen>& buf, float d) -> float {
                const float safeD = dsp::clampf (d, 2.0f, static_cast<float> (kChorusDelayLen - 4));
                float readPos = static_cast<float> (chorusWrite_) - safeD;
                if (readPos < 0.0f) readPos += static_cast<float> (kChorusDelayLen);
                const int i1 = static_cast<int> (readPos) & (kChorusDelayLen - 1);
                const int i0 = (i1 - 1) & (kChorusDelayLen - 1);
                const int i2 = (i1 + 1) & (kChorusDelayLen - 1);
                const int i3 = (i1 + 2) & (kChorusDelayLen - 1);
                const float frac = readPos - std::floor (readPos);
                return dsp::hermiteInterpolate (buf[i0], buf[i1], buf[i2], buf[i3], frac);
            };

            const float wetL = readDelay (chorusL_, dL);
            const float wetR = readDelay (chorusR_, dR);
            const float mix = chorusDepth * 0.48f;
            sumL = sumL * (1.0f - mix * 0.4f) + wetL * mix;
            sumR = sumR * (1.0f - mix * 0.4f) + wetR * mix;

            chorusWrite_ = (chorusWrite_ + 1) & (kChorusDelayLen - 1);
        }

        outL[i] += dsp::sanitizeSample (sumL * level);
        outR[i] += dsp::sanitizeSample (sumR * level);
    }
}

} // namespace GoldenOrchid
