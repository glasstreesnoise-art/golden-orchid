#include "bass_engine.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

namespace {

// 8 musical 16-step bass patterns.
// 0 = rest, 1 = root, 2 = 5th, 3 = octave up, 4 = passing 7th/approach, 5 = hold tie
static constexpr uint8_t kBassPatterns[8][16] = {
    // 0: Sustain
    {1, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5},
    // 1: 8th Pulse
    {1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0},
    // 2: Syncopated Groove
    {1, 5, 0, 1, 5, 0, 2, 0, 1, 5, 0, 3, 0, 2, 0, 1},
    // 3: Octave Pump (disco/indie psych)
    {1, 0, 3, 0, 1, 0, 3, 0, 1, 0, 3, 0, 1, 0, 3, 0},
    // 4: Walking 4
    {1, 5, 5, 0, 2, 5, 5, 0, 3, 5, 5, 0, 4, 5, 5, 0},
    // 5: Dotted Feel
    {1, 5, 5, 2, 5, 5, 1, 5, 0, 1, 5, 5, 2, 5, 4, 0},
    // 6: Punch Stabs
    {1, 0, 0, 1, 0, 0, 1, 0, 2, 0, 0, 1, 0, 2, 0, 0},
    // 7: Acid / Synthwave 16ths
    {1, 1, 3, 1, 1, 2, 1, 3, 1, 1, 3, 1, 4, 1, 2, 3},
};

} // namespace

//------------------------------------------------------------------------
void BassEngine::reset () noexcept
{
    active_ = false;
    stepPhase_ = 0.0;
    currentStep_ = 0;
    currentPitch_ = -1;
    noteSounding_ = false;
    soloPitch_ = -1;
}

//------------------------------------------------------------------------
int8_t BassEngine::computePatternPitch (int step16, const BassParams& params) const noexcept
{
    int root = (params.mode == BassMode::Solo && soloPitch_ >= 0) ? soloPitch_ : chord_.bassMidi;
    root += (params.octaveOffset + 1) * 12; // octaveOffset=-1 is neutral center
    root = std::clamp (root, 24, 60);

    const int patIdx = std::clamp (params.pattern, 0, 7);
    const uint8_t code = kBassPatterns[patIdx][step16 & 15];

    if (params.mode == BassMode::Solo)
    {
        return static_cast<int8_t> (root);
    }
    if (params.mode == BassMode::Fifth)
    {
        return static_cast<int8_t> (std::clamp (root + ((step16 & 8) ? 7 : 0), 24, 67));
    }
    if (params.mode == BassMode::Walk)
    {
        if (code == 2) return static_cast<int8_t> (std::clamp (root + 7, 24, 67));
        if (code == 3) return static_cast<int8_t> (std::clamp (root + 12, 24, 67));
        if (code == 4) return static_cast<int8_t> (std::clamp (root + 10, 24, 67));
        const int walkStep = (step16 / 4) & 3;
        static constexpr int kWalkOff[4] = {0, 4, 7, 5};
        return static_cast<int8_t> (std::clamp (root + kWalkOff[walkStep], 24, 67));
    }

    // Follow mode
    if (code == 2) return static_cast<int8_t> (std::clamp (root + 7, 24, 67));
    if (code == 3) return static_cast<int8_t> (std::clamp (root + 12, 24, 67));
    if (code == 4) return static_cast<int8_t> (std::clamp (root + 10, 24, 67));
    return static_cast<int8_t> (root);
}

//------------------------------------------------------------------------
void BassEngine::setChord (const ChordSnapshot& chord, float velocity, bool noteHeld,
                           const BassParams& params) noexcept
{
    chord_ = chord;
    soloPitch_ = chord.bassMidi;
    velocity_ = velocity;
    const bool wasActive = active_;
    active_ = noteHeld && chord.valid && (params.mode != BassMode::Off);
    if (active_ && !wasActive)
    {
        stepPhase_ = 0.0;
        currentStep_ = 0;
    }
}

//------------------------------------------------------------------------
void BassEngine::noteOff () noexcept
{
    active_ = false;
}

//------------------------------------------------------------------------
int BassEngine::process (double sampleRate, int numSamples, bool /*hostPlaying*/,
                         const BassParams& params,
                         MusicNoteEvent* outEvents, int maxEvents) noexcept
{
    int written = 0;
    auto push = [&] (int32_t offset, int8_t pitch, float vel, bool on) {
        if (written >= maxEvents) return;
        outEvents[written++] = {offset, pitch, vel, on, true, 0xBA55u};
    };

    if (!active_ || params.mode == BassMode::Off)
    {
        if (noteSounding_ && currentPitch_ >= 0)
        {
            push (0, currentPitch_, 0.0f, false);
            noteSounding_ = false;
            currentPitch_ = -1;
        }
        return written;
    }

    const int patIdx = std::clamp (params.pattern, 0, 7);
    const double safeSr = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    const double bpm = std::clamp (params.bpm, 40.0, 240.0);
    const double stepsPerSec = (bpm / 60.0) * 4.0; // 16th notes
    const double inc = stepsPerSec / safeSr;

    // Trigger initial step cleanly on note start
    if (!noteSounding_)
    {
        const uint8_t code = kBassPatterns[patIdx][0];
        if (code != 0)
        {
            const int8_t p = computePatternPitch (0, params);
            push (0, p, velocity_, true);
            currentPitch_ = p;
            noteSounding_ = true;
        }
        currentStep_ = 0;
        stepPhase_ = 0.0;
    }

    const float safeSwing = std::isfinite (params.swing) ? std::clamp (params.swing, 0.0f, 1.0f) : 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        // Apply subtle swing to odd 16th boundaries
        const double swingMul = (currentStep_ & 1)
                                    ? (1.0 / (1.0 - safeSwing * 0.32))
                                    : (1.0 / (1.0 + safeSwing * 0.32));
        stepPhase_ += inc * swingMul;
        if (stepPhase_ >= 1.0)
        {
            stepPhase_ -= 1.0;
            currentStep_ = (currentStep_ + 1) & 15;
            const uint8_t code = kBassPatterns[patIdx][currentStep_];

            if (code == 0)
            {
                if (noteSounding_ && currentPitch_ >= 0)
                {
                    push (i, currentPitch_, 0.0f, false);
                    noteSounding_ = false;
                    currentPitch_ = -1;
                }
            }
            else if (code == 5)
            {
                // Hold/tie: keep sounding, update pitch only if chord root changed
                const int8_t p = computePatternPitch (currentStep_, params);
                if (noteSounding_ && p != currentPitch_)
                {
                    push (i, currentPitch_, 0.0f, false);
                    push (i, p, velocity_ * 0.92f, true);
                    currentPitch_ = p;
                }
                else if (!noteSounding_)
                {
                    push (i, p, velocity_, true);
                    currentPitch_ = p;
                    noteSounding_ = true;
                }
            }
            else
            {
                const int8_t p = computePatternPitch (currentStep_, params);
                if (noteSounding_ && currentPitch_ >= 0)
                {
                    push (i, currentPitch_, 0.0f, false);
                }
                const float accent = ((currentStep_ & 3) == 0) ? 1.0f : 0.84f;
                push (i, p, velocity_ * accent, true);
                currentPitch_ = p;
                noteSounding_ = true;
            }
        }
    }

    return written;
}

} // namespace GoldenOrchid
