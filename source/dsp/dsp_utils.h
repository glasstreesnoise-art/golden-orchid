#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GoldenOrchid::dsp {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kPiF = 3.14159265358979323846f;
constexpr float kTwoPiF = 6.28318530717958647692f;

inline float clampf (float v, float lo, float hi) noexcept
{
    if (!std::isfinite (v)) return lo;
    return (v < lo) ? lo : (v > hi ? hi : v);
}

inline double clampd (double v, double lo, double hi) noexcept
{
    if (!std::isfinite (v)) return lo;
    return (v < lo) ? lo : (v > hi ? hi : v);
}

inline float midiToFreq (float midiNote) noexcept
{
    return 440.0f * std::pow (2.0f, (midiNote - 69.0f) / 12.0f);
}

inline double safeSampleRate (double sr) noexcept
{
    return (std::isfinite (sr) && sr > 8000.0 && sr <= 768000.0) ? sr : 44100.0;
}

inline float sanitizeSample (float x) noexcept
{
    if (!std::isfinite (x)) return 0.0f;
    // Flush subnormals
    if (std::fabs (x) < 1.0e-18f) return 0.0f;
    return x;
}

// Fast smooth magnetic tape soft saturation (asymmetric bias adds warm 2nd harmonics).
inline float tapeSaturate (float x, float drive) noexcept
{
    const float d = clampf (drive, 0.0f, 2.0f);
    const float g = 1.0f + d * 4.5f;
    const float bias = d * 0.08f;
    const float y = std::tanh (x * g + bias) - std::tanh (bias);
    return y / (1.0f + d * 0.35f);
}

// Unity-gain small-signal magnetic saturation for feedback loops (e.g. TapeEcho):
// preserves warm asymmetric 2nd-harmonic coloration & soft limiting without amplifying
// the noise floor / hiss into runaway self-oscillation at moderate feedback settings.
inline float tapeFeedbackSaturate (float x, float drive) noexcept
{
    const float d = clampf (drive, 0.0f, 1.6f);
    const float g = 1.0f + d * 1.4f;
    const float bias = d * 0.06f;
    const float tb = std::tanh (bias);
    const float slope = (std::max) (0.5f, g * (1.0f - tb * tb));
    return (std::tanh (x * g + bias) - tb) / slope;
}

inline float softLimit (float x) noexcept
{
    if (!std::isfinite (x)) return 0.0f;
    const float ax = std::fabs (x);
    if (ax <= 0.85f) return x;
    return std::copysign (0.85f + 0.15f * std::tanh ((ax - 0.85f) / 0.15f), x);
}

// Deterministic fast xorshift32 PRNG (real-time safe, zero locks).
struct FastRng
{
    uint32_t state {0x6D2B79F5u};

    void seed (uint32_t s) noexcept
    {
        state = (s == 0u) ? 0x6D2B79F5u : s;
    }

    uint32_t nextU32 () noexcept
    {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }

    // Returns uniform float in [-1, 1]
    float nextBipolar () noexcept
    {
        return (static_cast<float> (nextU32 () >> 8) * (1.0f / 8388608.0f)) - 1.0f;
    }

    // Returns uniform float in [0, 1)
    float nextUnipolar () noexcept
    {
        return static_cast<float> (nextU32 () >> 8) * (1.0f / 16777216.0f);
    }
};

// One-pole parameter smoother to eliminate zipper noise.
struct OnePoleSmoother
{
    float value {0.0f};
    float coeff {0.01f};

    void setSampleRate (double sr, float timeMs = 8.0f) noexcept
    {
        const double tau = (std::max) (0.0005, static_cast<double> (timeMs) * 0.001);
        coeff = static_cast<float> (1.0 - std::exp (-1.0 / (tau * safeSampleRate (sr))));
    }

    void reset (float v) noexcept { value = std::isfinite (v) ? v : 0.0f; }

    float process (float target) noexcept
    {
        if (!std::isfinite (target)) return value;
        value += coeff * (target - value);
        if (!std::isfinite (value)) value = 0.0f;
        return value;
    }
};

// Band-limited PolyBLEP correction for sawtooth and pulse waves.
inline float polyBlep (float t, float dt) noexcept
{
    if (t < dt)
    {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt)
    {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

inline float blepSaw (float phase, float dt) noexcept
{
    float y = 2.0f * phase - 1.0f;
    y -= polyBlep (phase, dt);
    return y;
}

inline float blepPulse (float phase, float dt, float width) noexcept
{
    float y = (phase < width) ? 1.0f : -1.0f;
    y += polyBlep (phase, dt);
    float p2 = phase + (1.0f - width);
    if (p2 >= 1.0f) p2 -= 1.0f;
    y -= polyBlep (p2, dt);
    return y;
}

// 4-point Hermite cubic interpolation for smooth tape wow/flutter & time changes.
inline float hermiteInterpolate (float y0, float y1, float y2, float y3, float frac) noexcept
{
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

// Zero-Delay Feedback State Variable Filter (ZDF SVF) - musical, rock-solid resonance.
struct ZdfSvf
{
    float ic1eq {0.0f};
    float ic2eq {0.0f};
    float g {0.1f};
    float k {1.5f};
    float a1 {0.0f}, a2 {0.0f}, a3 {0.0f};

    void reset () noexcept
    {
        ic1eq = 0.0f;
        ic2eq = 0.0f;
    }

    void setCoeffs (float cutoffHz, float q, float sampleRate) noexcept
    {
        const float sr = static_cast<float> (safeSampleRate (sampleRate));
        const float fc = clampf (cutoffHz, 20.0f, sr * 0.45f);
        g = std::tan (kPiF * fc / sr);
        k = 1.0f / clampf (q, 0.5f, 12.0f);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void process (float x, float& lp, float& bp, float& hp) noexcept
    {
        const float v3 = x - ic2eq;
        const float v1 = a1 * ic1eq + a2 * v3;
        const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = 2.0f * v1 - ic1eq;
        ic2eq = 2.0f * v2 - ic2eq;
        lp = v2;
        bp = v1;
        hp = x - k * v1 - v2;
    }

    float processLP (float x) noexcept
    {
        float lp, bp, hp;
        process (x, lp, bp, hp);
        return lp;
    }

    float processBP (float x) noexcept
    {
        float lp, bp, hp;
        process (x, lp, bp, hp);
        return bp;
    }

    float processHP (float x) noexcept
    {
        float lp, bp, hp;
        process (x, lp, bp, hp);
        return hp;
    }
};

// Simple 1-pole low-pass and high-pass filters for tape loops & tone shaping.
struct OnePoleLP
{
    float z {0.0f};
    float a {0.2f};

    void reset () noexcept { z = 0.0f; }

    void setCutoff (float cutoffHz, float sampleRate) noexcept
    {
        const float sr = static_cast<float> (safeSampleRate (sampleRate));
        const float fc = clampf (cutoffHz, 40.0f, sr * 0.45f);
        const float x = std::exp (-kTwoPiF * fc / sr);
        a = 1.0f - x;
    }

    float process (float x) noexcept
    {
        z = sanitizeSample (z + a * (sanitizeSample (x) - z));
        return z;
    }
};

struct OnePoleHP
{
    float xPrev {0.0f};
    float yPrev {0.0f};
    float r {0.995f};

    void reset () noexcept { xPrev = 0.0f; yPrev = 0.0f; }

    void setCutoff (float cutoffHz, float sampleRate) noexcept
    {
        const float sr = static_cast<float> (safeSampleRate (sampleRate));
        const float fc = clampf (cutoffHz, 15.0f, sr * 0.35f);
        r = std::exp (-kTwoPiF * fc / sr);
    }

    float process (float x) noexcept
    {
        const float sx = sanitizeSample (x);
        const float y = sanitizeSample (sx - xPrev + r * yPrev);
        xPrev = sx;
        yPrev = y;
        return y;
    }
};

// Click-free ADSR envelope generator with exponential decay/release curves.
struct Adsr
{
    enum class Stage : uint8_t { Idle = 0, Attack, Decay, Sustain, Release };

    Stage stage {Stage::Idle};
    float level {0.0f};
    float attackRate {0.01f};
    float decayCoeff {0.999f};
    float sustainLevel {0.7f};
    float releaseCoeff {0.999f};

    void setParameters (float attackSec, float decaySec, float sustain, float releaseSec, float sr) noexcept
    {
        const float safeSr = (sr > 8000.0f) ? sr : 44100.0f;
        const float aSec = clampf (attackSec, 0.001f, 4.0f);
        const float dSec = clampf (decaySec, 0.008f, 6.0f);
        const float rSec = clampf (releaseSec, 0.006f, 6.0f);
        sustainLevel = clampf (sustain, 0.0f, 1.0f);
        attackRate = 1.0f / (aSec * safeSr);
        decayCoeff = std::exp (-4.6f / (dSec * safeSr));   // ~99% settle in dSec
        releaseCoeff = std::exp (-5.2f / (rSec * safeSr)); // smooth natural tail
    }

    void noteOn () noexcept { stage = Stage::Attack; }

    void noteOff () noexcept
    {
        if (stage != Stage::Idle) stage = Stage::Release;
    }

    void reset () noexcept
    {
        stage = Stage::Idle;
        level = 0.0f;
    }

    bool isActive () const noexcept { return stage != Stage::Idle; }

    float process () noexcept
    {
        switch (stage)
        {
            case Stage::Idle:
                return 0.0f;
            case Stage::Attack:
                level += attackRate * (1.15f - level * 0.15f);
                if (level >= 1.0f)
                {
                    level = 1.0f;
                    stage = Stage::Decay;
                }
                return level;
            case Stage::Decay:
                level = sustainLevel + (level - sustainLevel) * decayCoeff;
                if (std::fabs (level - sustainLevel) < 0.0005f)
                {
                    level = sustainLevel;
                    stage = Stage::Sustain;
                }
                return level;
            case Stage::Sustain:
                level = sustainLevel;
                return level;
            case Stage::Release:
                level *= releaseCoeff;
                if (level < 0.0004f)
                {
                    level = 0.0f;
                    stage = Stage::Idle;
                }
                return level;
        }
        return 0.0f;
    }
};

// Map normalized knob [0..1] to exponential frequency range.
inline float normToExp (float norm, float minVal, float maxVal) noexcept
{
    const float n = clampf (norm, 0.0f, 1.0f);
    return minVal * std::pow (maxVal / minVal, n);
}

inline float rateIndexToBeats (int index) noexcept
{
    // 0=1/1, 1=1/2, 2=1/4, 3=1/8, 4=1/8T, 5=1/16, 6=1/16T, 7=1/32
    static constexpr float kBeats[8] = {
        4.0f, 2.0f, 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f
    };
    if (index < 0) return kBeats[0];
    if (index >= 8) return kBeats[7];
    return kBeats[index];
}

} // namespace GoldenOrchid::dsp
