#include "bass_synth.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

namespace {

struct BassPresetDef
{
    const char* name;
    float sawMix;
    float pulseMix;
    float subMix;
    float fmAmt;
    float detune;
    float baseCutoff;
    float reso;
    float drive;
    float attack;
    float decay;
    float sustain;
    float release;
    float fEnvAmt;
};

static constexpr BassPresetDef kBassPresets[12] = {
    // 0: Warm Sub
    {"Warm Sub",    0.12f, 0.00f, 0.92f, 0.00f, 0.000f, 0.28f, 0.12f, 0.12f, 0.006f, 0.28f, 0.85f, 0.12f, 0.20f},
    // 1: Analog Fat
    {"Analog Fat",  0.72f, 0.28f, 0.50f, 0.00f, 0.006f, 0.44f, 0.30f, 0.25f, 0.004f, 0.24f, 0.72f, 0.10f, 0.45f},
    // 2: FM Punch
    {"FM Punch",    0.00f, 0.00f, 0.65f, 0.85f, 0.000f, 0.58f, 0.15f, 0.18f, 0.002f, 0.20f, 0.40f, 0.09f, 0.65f},
    // 3: Pluck Bass
    {"Pluck Bass",  0.55f, 0.25f, 0.40f, 0.20f, 0.003f, 0.36f, 0.22f, 0.16f, 0.002f, 0.18f, 0.18f, 0.08f, 0.70f},
    // 4: Reed Bass
    {"Reed Bass",   0.25f, 0.40f, 0.55f, 0.18f, 0.002f, 0.42f, 0.18f, 0.35f, 0.005f, 0.32f, 0.62f, 0.14f, 0.35f},
    // 5: Organ Bass
    {"Organ Bass",  0.00f, 0.20f, 0.85f, 0.30f, 0.000f, 0.52f, 0.10f, 0.15f, 0.003f, 0.10f, 0.92f, 0.06f, 0.12f},
    // 6: Acid Reso
    {"Acid Reso",   0.85f, 0.00f, 0.25f, 0.00f, 0.000f, 0.38f, 0.78f, 0.42f, 0.002f, 0.22f, 0.28f, 0.09f, 0.85f},
    // 7: Fretless
    {"Fretless",    0.32f, 0.00f, 0.72f, 0.12f, 0.003f, 0.40f, 0.25f, 0.14f, 0.018f, 0.40f, 0.78f, 0.18f, 0.28f},
    // 8: Square Sub
    {"Square Sub",  0.00f, 0.72f, 0.62f, 0.00f, 0.004f, 0.34f, 0.20f, 0.22f, 0.004f, 0.24f, 0.76f, 0.10f, 0.32f},
    // 9: Brass Bass
    {"Brass Bass",  0.80f, 0.22f, 0.38f, 0.00f, 0.008f, 0.46f, 0.26f, 0.28f, 0.024f, 0.30f, 0.78f, 0.16f, 0.52f},
    // 10: Woody Bass
    {"Woody Bass",  0.22f, 0.15f, 0.80f, 0.28f, 0.001f, 0.30f, 0.18f, 0.22f, 0.006f, 0.26f, 0.35f, 0.12f, 0.42f},
    // 11: Deep Tape
    {"Deep Tape",   0.45f, 0.12f, 0.78f, 0.08f, 0.005f, 0.26f, 0.18f, 0.40f, 0.010f, 0.38f, 0.80f, 0.18f, 0.24f},
};

} // namespace

//------------------------------------------------------------------------
const char* BassSynth::presetName (int index) noexcept
{
    if (index < 0 || index >= 12) return kBassPresets[0].name;
    return kBassPresets[index].name;
}

//------------------------------------------------------------------------
void BassSynth::prepare (double sampleRate) noexcept
{
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    srF_ = static_cast<float> (sampleRate_);
    levelSm_.setSampleRate (sampleRate_, 10.0f);
    levelSm_.reset (0.62f);
    reset ();
}

//------------------------------------------------------------------------
void BassSynth::reset () noexcept
{
    active_ = false;
    pitch_ = -1;
    phase1_ = 0.0f;
    phase2_ = 0.0f;
    fmPhase_ = 0.0f;
    ampEnv_.reset ();
    filtEnv_.reset ();
    filter_.reset ();
}

//------------------------------------------------------------------------
void BassSynth::noteOn (int8_t pitch, float velocity, const BassSynthParams& params) noexcept
{
    const auto& p = kBassPresets[std::clamp (params.preset, 0, 11)];
    const bool legato = active_ && ampEnv_.isActive ();

    pitch_ = pitch;
    targetFreq_ = dsp::midiToFreq (static_cast<float> (pitch));
    if (!legato || params.glide < 0.02f)
    {
        currentFreq_ = targetFreq_;
    }
    velocity_ = dsp::clampf (velocity, 0.1f, 1.0f);
    active_ = true;

    ampEnv_.setParameters (p.attack, p.decay, p.sustain, p.release, srF_);
    filtEnv_.setParameters (std::max (0.001f, p.attack * 0.6f), p.decay * 0.78f,
                            p.sustain * 0.25f, p.release * 0.8f, srF_);
    ampEnv_.noteOn ();
    filtEnv_.noteOn ();
}

//------------------------------------------------------------------------
void BassSynth::noteOff (int8_t pitch) noexcept
{
    if (pitch == pitch_ || pitch < 0)
    {
        ampEnv_.noteOff ();
        filtEnv_.noteOff ();
    }
}

//------------------------------------------------------------------------
void BassSynth::allNotesOff () noexcept
{
    ampEnv_.noteOff ();
    filtEnv_.noteOff ();
}

//------------------------------------------------------------------------
void BassSynth::processBlock (float* outL, float* outR, int numSamples,
                              const BassSynthParams& params) noexcept
{
    if (!active_ && !ampEnv_.isActive ()) return;

    const auto& p = kBassPresets[std::clamp (params.preset, 0, 11)];
    const float glideTimeSec = 0.002f + params.glide * 0.22f;
    const float glideCoeff = 1.0f - std::exp (-1.0f / (glideTimeSec * srF_));

    for (int i = 0; i < numSamples; ++i)
    {
        const float envA = ampEnv_.process ();
        const float envF = filtEnv_.process ();
        if (!ampEnv_.isActive ())
        {
            active_ = false;
            continue;
        }

        currentFreq_ += glideCoeff * (targetFreq_ - currentFreq_);
        const float dt1 = dsp::clampf (currentFreq_ / srF_, 0.0001f, 0.45f);
        const float dt2 = dsp::clampf ((currentFreq_ * (1.0f + p.detune)) / srF_, 0.0001f, 0.45f);
        const float dtFm = dsp::clampf ((currentFreq_ * 2.0f) / srF_, 0.0001f, 0.45f);

        phase1_ += dt1; if (phase1_ >= 1.0f) phase1_ -= 1.0f;
        phase2_ += dt2; if (phase2_ >= 1.0f) phase2_ -= 1.0f;
        fmPhase_ += dtFm; if (fmPhase_ >= 1.0f) fmPhase_ -= 1.0f;

        const float saw = dsp::blepSaw (phase1_, dt1) * p.sawMix;
        const float pulse = dsp::blepPulse (phase2_, dt2, 0.5f) * p.pulseMix;
        const float fmMod = std::sin (fmPhase_ * dsp::kTwoPiF) * p.fmAmt * envF * 2.2f;
        const float sub = std::sin (phase1_ * dsp::kTwoPiF + fmMod) * p.subMix;

        float sig = (saw + pulse + sub) * 0.65f;
        sig = dsp::tapeSaturate (sig, p.drive);

        // Cutoff combines preset base + user bass cutoff knob
        const float cutNorm = dsp::clampf (p.baseCutoff * 0.5f + params.cutoff * 0.72f, 0.04f, 0.98f);
        const float fc = dsp::clampf (dsp::normToExp (cutNorm, 55.0f, 5200.0f)
                                          * std::pow (2.0f, p.fEnvAmt * envF * 3.8f),
                                      45.0f, srF_ * 0.42f);
        const float q = 0.72f + p.reso * 6.0f;
        filter_.setCoeffs (fc, q, srF_);
        sig = filter_.processLP (sig);

        const float lvl = levelSm_.process (params.level);
        const float sample = dsp::sanitizeSample (sig * envA * velocity_ * lvl * 0.68f);

        // Bass stays centered & punchy in stereo field
        outL[i] += sample;
        outR[i] += sample;
    }
}

} // namespace GoldenOrchid
