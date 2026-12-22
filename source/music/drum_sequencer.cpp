#include "drum_sequencer.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

namespace {

// Compact 16-step bitmasks for 20 expressive, distinct drum grooves.
// Each row: Kick, Snare, CH, OH, Clap/Rim, Shaker (16 bits MSB=step 0 or LSB=step 0 -> use LSB=step 0).
struct DrumPatternDef
{
    const char* name;
    uint16_t kick;
    uint16_t snare;
    uint16_t ch;
    uint16_t oh;
    uint16_t rim;
    uint16_t shaker;
};

static constexpr uint16_t b (const char* s) noexcept
{
    uint16_t m = 0;
    int bit = 0;
    for (int i = 0; s[i] != '\0' && bit < 16; ++i)
    {
        if (s[i] == 'x' || s[i] == 'X') { m |= static_cast<uint16_t> (1u << bit); ++bit; }
        else if (s[i] == '.' || s[i] == '-') { ++bit; }
    }
    return m;
}

static constexpr DrumPatternDef kPatterns[20] = {
    {"Lo-Fi Chill",    b("x..x....x.x....."), b("....x.......x..."), b("x.x.x.x.x.x.x.x."), b("..............x."), b("........x......."), b("..x...x...x...x.")},
    {"Boom Bap",       b("x..x...x..x....."), b("....x.......x..."), b("x.x.x.x.x.x.x.x."), b("..........x....."), b("....x.......x..."), b("................")},
    {"Indie Pop",      b("x...x...x...x..."), b("....x.......x..."), b("x.x.x.x.x.x.x.x."), b("..x...x...x...x."), b("................"), b("x.x.x.x.x.x.x.x.")},
    {"Dream Psych",    b("x..x..x...x..x.."), b("....x..x....x..."), b("x.x.x.x.x.x.x.x."), b("......x.......x."), b("..x.......x....."), b(".x.x.x.x.x.x.x.x")},
    {"Bossa Tape",     b("x..x..x.x..x..x."), b("................"), b("x.x.x.x.x.x.x.x."), b("................"), b("x..x..x...x..x.."), b(".x.xx.x..x.xx.x.")},
    {"Neo-Soul",       b("x.....x..x.x...."), b("....x..x....x..."), b("x.xxx.xxx.xxx.x."), b("..............x."), b("....x.......x.x."), b("..x...x...x...x.")},
    {"Motorik",        b("x.x.x...x.x.x..."), b("....x.......x..."), b("xxxxxxxxxxxxxxxx"), b("..............x."), b("................"), b("................")},
    {"Synthwave",      b("x...x...x...x..."), b("....x.......x..."), b("x.x.x.x.x.x.x.x."), b("..x...x...x...x."), b("....x.......x..."), b("................")},
    {"Half-Time",      b("x.........x....."), b("........x......."), b("x.x.x.x.x.x.x.x."), b("......x.......x."), b("....x.......x..."), b("..x...x...x...x.")},
    {"Afro-Pop",       b("x...x...x...x..."), b("....x..x..x...x."), b("x.x.x.x.x.x.x.x."), b("..x.......x....."), b("x..x..x...x..x.."), b("x.xxx.xxx.xxx.xx")},
    {"Golden House",   b("x...x...x...x..."), b("....x.......x..."), b("..x...x...x...x."), b("..x...x...x...x."), b("....x.......x..."), b("x.x.x.x.x.x.x.x.")},
    {"Breakbeat",      b("x..x..x...x....."), b("....x..x.x..x..."), b("x.x.x.x.x.x.x.x."), b("..x.......x...x."), b(".......x........"), b("................")},
    {"Waltz Pulse",    b("x.....x.....x..."), b("...x.....x.....x"), b("x.x.x.x.x.x.x.x."), b("................"), b("..x.....x.....x."), b("................")},
    {"Ambient Pulse",  b("x.......x......."), b("................"), b("....x.......x..."), b("........x......."), b("..x.......x...x."), b("x...x...x...x...")},
    {"Tape Shuffle",   b("x..x....x..x..x."), b("....x..x....x..."), b("x.xx.xx.x.xx.xx."), b("..........x....."), b("..x...x...x...x."), b(".x.x.x.x.x.x.x.x")},
    {"Funk Pocket",    b("x.x...x..x.x..x."), b("....x..x....x..x"), b("x.x.xxx.x.x.xxx."), b("..x.......x....."), b("....x.......x..."), b("................")},
    {"Dub Echo Beat",  b("x.....x.x......."), b("........x......."), b("..x...x...x...x."), b("....x.......x..."), b("....x..x....x..."), b("x.x.x.x.x.x.x.x.")},
    {"Minimal Pulse",  b("x...x...x...x..."), b("................"), b("..x...x...x...x."), b("..............x."), b("......x...x....."), b("x.x.x.x.x.x.x.x.")},
    {"UK Garage",      b("x..x......x..x.."), b("....x..x....x..x"), b("..x.x.x...x.x.x."), b("..x...x...x...x."), b(".......x..x....."), b(".x.x.x.x.x.x.x.x")},
    {"Golden Groove",  b("x..x..x.x...x..."), b("....x..x....x.x."), b("x.x.x.xxx.x.x.x."), b("......x.......x."), b("....x...x...x..."), b(".x.x.x.x.x.x.x.x")},
};

} // namespace

//------------------------------------------------------------------------
const char* DrumSequencer::patternName (int idx) noexcept
{
    if (idx < 0 || idx >= 20) return kPatterns[0].name;
    return kPatterns[idx].name;
}

//------------------------------------------------------------------------
void DrumSequencer::reset () noexcept
{
    stepPhase_ = 0.0;
    step_ = 15;
    barCount_ = 0;
    started_ = false;
}

//------------------------------------------------------------------------
int DrumSequencer::process (double sampleRate, int numSamples, bool enabled, int patternIdx,
                            int variation, float swing, double bpm,
                            DrumTrigger* outTriggers, int maxTriggers) noexcept
{
    if (!enabled)
    {
        started_ = false;
        return 0;
    }

    int written = 0;
    const auto& pat = kPatterns[std::clamp (patternIdx, 0, 19)];
    const double sr = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    const double safeBpm = std::clamp (bpm, 40.0, 240.0);
    const double inc = ((safeBpm / 60.0) * 4.0) / sr;

    if (!started_)
    {
        stepPhase_ = 1.0; // Fire step 0 immediately on start
        step_ = 15;
        barCount_ = -1;
        started_ = true;
    }

    auto emitStep = [&] (int offset, int st) {
        const uint16_t bit = static_cast<uint16_t> (1u << st);
        const bool isAccent = ((st & 3) == 0);
        const float velBase = isAccent ? 0.96f : 0.74f;
        const bool isFillBar = (variation == 2 && (barCount_ & 3) == 3 && st >= 12);
        const bool isVarB = (variation == 1);

        auto push = [&] (DrumVoiceId v, float vel) {
            if (written < maxTriggers)
            {
                outTriggers[written++] = {offset, static_cast<uint8_t> (v), std::clamp (vel, 0.1f, 1.0f)};
            }
        };

        // Kick (Var B drops extra syncopated hit on step 10 or 14)
        if ((pat.kick & bit) || (isVarB && st == 10))
            push (kDrumKick, isAccent ? 1.0f : 0.85f);

        // Snare (Fill adds rolling snare/tom fill on last beat)
        if ((pat.snare & bit) || (isFillBar && (st == 12 || st == 14 || st == 15)))
            push (kDrumSnare, isFillBar ? (0.65f + (st - 12) * 0.1f) : velBase);

        // Closed / Open Hat
        if (pat.oh & bit)
            push (kDrumOpenHat, velBase * 0.82f);
        else if ((pat.ch & bit) || (isVarB && (st & 1)))
            push (kDrumClosedHat, ((st & 1) ? 0.56f : 0.78f));

        // Clap / Rim
        if ((pat.rim & bit) || (isFillBar && st == 13))
            push (kDrumClapRim, velBase * 0.85f);

        // Shaker
        if (pat.shaker & bit)
            push (kDrumShaker, ((st & 1) ? 0.45f : 0.65f));
    };

    const float safeSwing = std::isfinite (swing) ? std::clamp (swing, 0.0f, 1.0f) : 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const double swingMul = (step_ & 1)
                                    ? (1.0 / (1.0 - safeSwing * 0.34))
                                    : (1.0 / (1.0 + safeSwing * 0.34));
        stepPhase_ += inc * swingMul;
        if (stepPhase_ >= 1.0)
        {
            stepPhase_ -= 1.0;
            step_ = (step_ + 1) & 15;
            if (step_ == 0) ++barCount_;
            emitStep (i, step_);
        }
    }

    return written;
}

} // namespace GoldenOrchid
