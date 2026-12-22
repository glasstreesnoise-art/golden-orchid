#include "plate_reverb.h"

#include <algorithm>
#include <cstring>

namespace GoldenOrchid {

namespace {
// Prime-proportioned delay lengths (calibrated for 44.1 kHz, scaled cleanly for other SRs)
static constexpr int kCombLensL[4] = {1559, 1747, 1933, 2113};
static constexpr int kCombLensR[4] = {1583, 1777, 1973, 2143};
static constexpr int kApLensL[2]   = {263, 419};
static constexpr int kApLensR[2]   = {281, 443};
} // namespace

//------------------------------------------------------------------------
void PlateReverb::prepare (double sampleRate) noexcept
{
    const double safeSr = dsp::safeSampleRate (sampleRate);
    srF_ = static_cast<float> (safeSr);
    const float scale = srF_ / 44100.0f;

    for (int c = 0; c < kNumCombs; ++c)
    {
        combL_[c].len = std::clamp (static_cast<int> (kCombLensL[c] * scale), 64, 4090);
        combR_[c].len = std::clamp (static_cast<int> (kCombLensR[c] * scale), 64, 4090);
    }
    for (int a = 0; a < kNumAllpass; ++a)
    {
        apL_[a].len = std::clamp (static_cast<int> (kApLensL[a] * scale), 32, 1020);
        apR_[a].len = std::clamp (static_cast<int> (kApLensR[a] * scale), 32, 1020);
    }
    mixSm_.setSampleRate (sampleRate, 15.0f);
    mixSm_.reset (0.28f);
    reset ();
}

//------------------------------------------------------------------------
void PlateReverb::reset () noexcept
{
    for (int c = 0; c < kNumCombs; ++c)
    {
        std::memset (combL_[c].buf, 0, sizeof (combL_[c].buf));
        std::memset (combR_[c].buf, 0, sizeof (combR_[c].buf));
        combL_[c].pos = 0; combL_[c].lp = 0.0f;
        combR_[c].pos = 0; combR_[c].lp = 0.0f;
    }
    for (int a = 0; a < kNumAllpass; ++a)
    {
        std::memset (apL_[a].buf, 0, sizeof (apL_[a].buf));
        std::memset (apR_[a].buf, 0, sizeof (apR_[a].buf));
        apL_[a].pos = 0;
        apR_[a].pos = 0;
    }
}

//------------------------------------------------------------------------
void PlateReverb::processBlock (float* ioL, float* ioR, int numSamples,
                                const ReverbParams& params) noexcept
{
    const float fb = dsp::clampf (0.58f + params.decay * 0.36f, 0.35f, 0.94f);
    const float damp = dsp::clampf (0.12f + params.damp * 0.68f, 0.08f, 0.85f);
    const float oneMinusDamp = 1.0f - damp;
    const float targetMix = dsp::clampf (params.mix, 0.0f, 1.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        const float mix = mixSm_.process (targetMix);
        if (mix < 0.001f) continue;

        const float dryL = ioL[i];
        const float dryR = ioR[i];
        const float in = (dryL + dryR) * 0.085f;

        float outL = 0.0f;
        float outR = 0.0f;

        for (int c = 0; c < kNumCombs; ++c)
        {
            auto& cl = combL_[c];
            float yL = cl.buf[cl.pos];
            cl.lp = yL * oneMinusDamp + cl.lp * damp;
            cl.buf[cl.pos] = dsp::sanitizeSample (in + cl.lp * fb);
            if (++cl.pos >= cl.len) cl.pos = 0;
            outL += yL;

            auto& cr = combR_[c];
            float yR = cr.buf[cr.pos];
            cr.lp = yR * oneMinusDamp + cr.lp * damp;
            cr.buf[cr.pos] = dsp::sanitizeSample (in + cr.lp * fb);
            if (++cr.pos >= cr.len) cr.pos = 0;
            outR += yR;
        }

        // Allpass diffusion stages for smooth silky plate tail
        for (int a = 0; a < kNumAllpass; ++a)
        {
            auto& al = apL_[a];
            const float bL = al.buf[al.pos];
            const float yL = bL - outL * 0.5f;
            al.buf[al.pos] = dsp::sanitizeSample (outL + bL * 0.5f);
            if (++al.pos >= al.len) al.pos = 0;
            outL = yL;

            auto& ar = apR_[a];
            const float bR = ar.buf[ar.pos];
            const float yR = bR - outR * 0.5f;
            ar.buf[ar.pos] = dsp::sanitizeSample (outR + bR * 0.5f);
            if (++ar.pos >= ar.len) ar.pos = 0;
            outR = yR;
        }

        ioL[i] = dsp::sanitizeSample (dryL * (1.0f - mix * 0.30f) + outL * mix * 1.45f);
        ioR[i] = dsp::sanitizeSample (dryR * (1.0f - mix * 0.30f) + outR * mix * 1.45f);
    }
}

} // namespace GoldenOrchid
