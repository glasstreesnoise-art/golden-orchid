#include "harmony_engine.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace GoldenOrchid {

namespace {

struct ScaleDef
{
    int len;
    int intervals[7];
};

static constexpr ScaleDef kScales[10] = {
    {7, {0, 2, 4, 5, 7, 9, 11}}, // Major (Ionian)
    {7, {0, 2, 3, 5, 7, 8, 10}}, // Natural Minor (Aeolian)
    {7, {0, 2, 3, 5, 7, 9, 10}}, // Dorian
    {7, {0, 1, 3, 5, 7, 8, 10}}, // Phrygian
    {7, {0, 2, 4, 6, 7, 9, 11}}, // Lydian
    {7, {0, 2, 4, 5, 7, 9, 10}}, // Mixolydian
    {7, {0, 2, 3, 5, 7, 8, 11}}, // Harmonic Minor
    {7, {0, 2, 3, 5, 7, 9, 11}}, // Melodic Minor
    {5, {0, 3, 5, 7, 10, 0, 0}}, // Pentatonic Minor
    {5, {0, 2, 4, 7, 9, 0, 0}},  // Pentatonic Major
};

int clampMidi (int n) noexcept
{
    return std::clamp (n, 24, 108);
}

int wrapPc (int n) noexcept
{
    return ((n % 12) + 12) % 12;
}

} // namespace

//------------------------------------------------------------------------
int HarmonyEngine::scaleLength (ScaleType scale) noexcept
{
    const int idx = std::clamp (static_cast<int> (scale), 0, 9);
    return kScales[idx].len;
}

//------------------------------------------------------------------------
int HarmonyEngine::scaleDegreeOffset (ScaleType scale, int degree) noexcept
{
    const int idx = std::clamp (static_cast<int> (scale), 0, 9);
    const auto& s = kScales[idx];
    const int d = ((degree % s.len) + s.len) % s.len;
    return s.intervals[d];
}

//------------------------------------------------------------------------
bool HarmonyEngine::isPitchInScale (int pitchClass, int keyRoot, ScaleType scale) noexcept
{
    const int idx = std::clamp (static_cast<int> (scale), 0, 9);
    const auto& s = kScales[idx];
    const int rel = wrapPc (pitchClass - keyRoot);
    for (int i = 0; i < s.len; ++i)
    {
        if (s.intervals[i] == rel) return true;
    }
    return false;
}

//------------------------------------------------------------------------
int HarmonyEngine::snapPitchToScale (int midiNote, int keyRoot, ScaleType scale, int& outDegree) noexcept
{
    const int idx = std::clamp (static_cast<int> (scale), 0, 9);
    const auto& s = kScales[idx];
    const int rel = wrapPc (midiNote - keyRoot);

    int bestDeg = 0;
    int bestDist = 12;
    int bestSemi = 0;

    for (int i = 0; i < s.len; ++i)
    {
        int d = rel - s.intervals[i];
        int ad = (d < 0) ? -d : d;
        // Prefer snapping downward on ties for intuitive harmony feel.
        if (ad < bestDist || (ad == bestDist && d > 0))
        {
            bestDist = ad;
            bestDeg = i;
            bestSemi = s.intervals[i];
        }
    }

    outDegree = bestDeg;
    const int octaveBase = midiNote - rel;
    return octaveBase + bestSemi;
}

//------------------------------------------------------------------------
ChordQuality HarmonyEngine::diatonicQuality (int keyRoot, ScaleType scale, int degree) noexcept
{
    const int idx = std::clamp (static_cast<int> (scale), 0, 9);
    const auto& s = kScales[idx];

    if (s.len == 5)
    {
        // Pentatonic harmonized gracefully using parent Major/Minor triads.
        const ScaleType parent = (scale == ScaleType::PentatonicMajor)
                                     ? ScaleType::Major
                                     : ScaleType::NaturalMinor;
        const int semi = s.intervals[((degree % 5) + 5) % 5];
        int parentDeg = 0;
        snapPitchToScale (keyRoot + semi, keyRoot, parent, parentDeg);
        return diatonicQuality (keyRoot, parent, parentDeg);
    }

    const int d0 = ((degree % s.len) + s.len) % s.len;
    const int root = s.intervals[d0];
    const int third = s.intervals[(d0 + 2) % s.len];
    const int fifth = s.intervals[(d0 + 4) % s.len];

    const int i3 = wrapPc (third - root);
    const int i5 = wrapPc (fifth - root);

    if (i3 == 3 && i5 == 6) return ChordQuality::Diminished;
    if (i3 == 4 && i5 == 8) return ChordQuality::Augmented;
    if (i3 == 3) return ChordQuality::Minor;
    return ChordQuality::Major;
}

//------------------------------------------------------------------------
void HarmonyEngine::formatChordName (char* out, int outSize, int rootPc, ChordQuality q,
                                     bool ext6, bool ext7, bool extMaj7, bool ext9) noexcept
{
    if (!out || outSize <= 0) return;

    const char* rn = noteName (rootPc);
    const char* qStr = "";
    const char* eStr = "";

    const bool hasAnyExt = ext6 || ext7 || extMaj7 || ext9;

    switch (q)
    {
        case ChordQuality::Diminished:
            if (ext7)      { qStr = "m7b5"; eStr = ext9 ? "(9)" : ""; }
            else if (ext6) { qStr = "dim7"; eStr = ""; }
            else           { qStr = "dim";  eStr = extMaj7 ? "(M7)" : ""; }
            break;

        case ChordQuality::Minor:
            if (ext6 && ext7 && ext9)      { qStr = "m13"; eStr = ""; }
            else if (ext6 && ext7)         { qStr = "m13"; eStr = ""; }
            else if (ext6 && extMaj7)      { qStr = "mM13"; eStr = ""; }
            else if (ext6 && ext9)         { qStr = "m6/9"; eStr = ""; }
            else if (extMaj7 && ext9)      { qStr = "mM9"; eStr = ""; }
            else if (ext7 && ext9)         { qStr = "m9"; eStr = ""; }
            else if (extMaj7)              { qStr = "mM7"; eStr = ""; }
            else if (ext7)                 { qStr = "m7"; eStr = ""; }
            else if (ext6)                 { qStr = "m6"; eStr = ""; }
            else if (ext9)                 { qStr = "m"; eStr = "add9"; }
            else                           { qStr = "m"; eStr = ""; }
            break;

        case ChordQuality::Sus4:
            if (ext7 && ext9)              { qStr = "9sus4"; eStr = ""; }
            else if (ext7)                 { qStr = "7sus4"; eStr = ""; }
            else if (extMaj7)              { qStr = "M7sus4"; eStr = ""; }
            else if (ext9)                 { qStr = "sus2/4"; eStr = ""; }
            else                           { qStr = "sus4"; eStr = ""; }
            break;

        case ChordQuality::Augmented:
            if (extMaj7)                   { qStr = "+M7"; eStr = ""; }
            else if (ext7)                 { qStr = "+7"; eStr = ""; }
            else                           { qStr = "aug"; eStr = ext9 ? "9" : ""; }
            break;

        case ChordQuality::Power5:
            if (ext9)                      { qStr = "sus2"; eStr = ""; }
            else if (ext7)                 { qStr = "7"; eStr = "no3"; }
            else                           { qStr = "5"; eStr = ""; }
            break;

        case ChordQuality::Major:
        case ChordQuality::Auto:
        default:
            if (ext6 && ext7)              { qStr = "13"; eStr = ""; }
            else if (ext6 && extMaj7)      { qStr = "M13"; eStr = ""; }
            else if (ext6 && ext9)         { qStr = "6/9"; eStr = ""; }
            else if (extMaj7 && ext9)      { qStr = "M9"; eStr = ""; }
            else if (ext7 && ext9)         { qStr = "9"; eStr = ""; }
            else if (ext7 && extMaj7)      { qStr = "7M7"; eStr = ""; }
            else if (extMaj7)              { qStr = "M7"; eStr = ""; }
            else if (ext7)                 { qStr = "7"; eStr = ""; }
            else if (ext6)                 { qStr = "6"; eStr = ""; }
            else if (ext9)                 { qStr = "add9"; eStr = ""; }
            else                           { qStr = hasAnyExt ? "" : "maj"; eStr = ""; }
            break;
    }

    std::snprintf (out, static_cast<size_t> (outSize), "%s%s%s", rn, qStr, eStr);
}

//------------------------------------------------------------------------
ChordSnapshot HarmonyEngine::buildChord (int rootMidi, const HarmonyParams& params) const noexcept
{
    ChordSnapshot snap {};
    const int baseRoot = clampMidi (rootMidi + params.octaveShift * 12);

    // Direct mode: single note passthrough (caller handles polyphonic direct chords separately).
    if (params.tier == PlayTier::Direct)
    {
        snap.rootMidi = static_cast<int8_t> (baseRoot);
        snap.bassMidi = static_cast<int8_t> (clampMidi (baseRoot - 12));
        snap.noteCount = 1;
        snap.notes[0] = static_cast<int8_t> (baseRoot);
        snap.isExtension[0] = 0;
        std::snprintf (snap.name, sizeof (snap.name), "%s", noteName (wrapPc (baseRoot)));
        snap.valid = true;
        return snap;
    }

    int degree = 0;
    int effectiveRoot = baseRoot;
    ChordQuality q = params.quality;

    if (params.keyMode)
    {
        effectiveRoot = snapPitchToScale (baseRoot, params.keyRoot, params.scale, degree);
        if (q == ChordQuality::Auto)
        {
            q = diatonicQuality (params.keyRoot, params.scale, degree);
        }
    }
    else
    {
        if (q == ChordQuality::Auto)
        {
            q = ChordQuality::Major;
        }
    }

    // Play Tier extension shaping
    bool ext6 = params.ext6;
    bool ext7 = params.ext7;
    bool extMaj7 = params.extMaj7;
    bool ext9 = params.ext9;

    if (params.tier == PlayTier::Simple)
    {
        // Keep chords ultra-consonant: prevent clashing m7+M7
        if (ext7 && extMaj7) extMaj7 = false;
    }
    else if (params.tier == PlayTier::Advanced)
    {
        // Automatically flavor diatonic 7ths gracefully when Key Mode is active and
        // user picks only 7th or 9th without conflicting quality.
        if (params.keyMode && params.quality == ChordQuality::Auto && (ext7 || extMaj7))
        {
            // Keep explicit user extension choices; harmonic logic handles voicing below.
        }
    }

    // Assemble intervals relative to root
    int intervals[kMaxChordNotes];
    uint8_t isExt[kMaxChordNotes];
    int count = 0;

    auto pushInterval = [&] (int semi, bool extension) {
        if (count >= kMaxChordNotes) return;
        // Deduplicate pitch classes within initial stack
        for (int i = 0; i < count; ++i)
        {
            if (intervals[i] == semi) return;
        }
        intervals[count] = semi;
        isExt[count] = extension ? 1 : 0;
        ++count;
    };

    // Root
    pushInterval (0, false);

    // Core Triad
    switch (q)
    {
        case ChordQuality::Diminished:
            pushInterval (3, false);
            pushInterval (6, false);
            break;
        case ChordQuality::Minor:
            pushInterval (3, false);
            pushInterval (7, false);
            break;
        case ChordQuality::Sus4:
            pushInterval (5, false);
            pushInterval (7, false);
            break;
        case ChordQuality::Augmented:
            pushInterval (4, false);
            pushInterval (8, false);
            break;
        case ChordQuality::Power5:
            pushInterval (7, false);
            pushInterval (12, false);
            break;
        case ChordQuality::Major:
        case ChordQuality::Auto:
        default:
            pushInterval (4, false);
            pushInterval (7, false);
            break;
    }

    // Extensions
    if (ext6)
    {
        // Classic Orchid feel: 6th becomes 13th (octave up) when combined with a 7th.
        const bool raise13 = (ext7 || extMaj7);
        if (q == ChordQuality::Diminished && !ext7)
            pushInterval (9, true); // dim7
        else
            pushInterval (raise13 ? 21 : 9, true);
    }
    if (ext7)
    {
        pushInterval (10, true);
    }
    if (extMaj7)
    {
        pushInterval (11, true);
    }
    if (ext9)
    {
        // If Power5 + 9 -> sus2; otherwise lush 9th on top (or 2nd in closed)
        pushInterval (q == ChordQuality::Power5 ? 2 : 14, true);
    }

    // In Advanced mode with Key Mode active and no manual extensions, add subtle musical warmth?
    // Keep exact intervals user selected so harmony stays predictable and accurate!

    // Map intervals to absolute MIDI notes anchored near middle register (C3..C5 sweet spot)
    int voicedRoot = effectiveRoot;
    while (voicedRoot < 48) voicedRoot += 12;
    while (voicedRoot > 72) voicedRoot -= 12;

    int midiNotes[kMaxChordNotes];
    for (int i = 0; i < count; ++i)
    {
        midiNotes[i] = voicedRoot + intervals[i];
    }

    // Apply Voice Spread strategy BEFORE inversion wheel so each mode feels distinct
    if (params.spread == VoiceSpread::Closed)
    {
        // Keep everything neatly inside 1 octave (classic ORC-1 behavior)
        for (int i = 1; i < count; ++i)
        {
            while (midiNotes[i] >= midiNotes[0] + 12) midiNotes[i] -= 12;
            while (midiNotes[i] < midiNotes[0]) midiNotes[i] += 12;
        }
    }
    else if (params.spread == VoiceSpread::Open)
    {
        // Lift 3rd/middle inner note gently for airy neo-soul spacing
        if (count >= 3)
        {
            midiNotes[1] += 12;
        }
    }
    else if (params.spread == VoiceSpread::Wide)
    {
        // Cinematic two-octave distribution: double fifth or open inner voices
        if (count >= 3) midiNotes[1] += 12;
        if (count >= 4) midiNotes[3] += 12;
        if (count < kMaxChordNotes && q != ChordQuality::Diminished)
        {
            midiNotes[count] = voicedRoot + 19; // high 5th shimmer
            isExt[count] = 0;
            ++count;
        }
    }
    else if (params.spread == VoiceSpread::Drop2)
    {
        // Sort first, then drop the 2nd-highest voice down one octave
        for (int i = 0; i < count - 1; ++i)
        {
            for (int j = i + 1; j < count; ++j)
            {
                if (midiNotes[j] < midiNotes[i])
                {
                    std::swap (midiNotes[i], midiNotes[j]);
                    std::swap (isExt[i], isExt[j]);
                }
            }
        }
        if (count >= 4)
        {
            midiNotes[count - 2] -= 12;
        }
    }

    // Apply continuous Voicing Dial (0..1 -> inversions & register shifts)
    // Dial divided into clean tactile detents across inversions + octave spread
    const float vd = std::clamp (params.voicingDial, 0.0f, 1.0f);
    const int maxSteps = std::max (4, count * 2);
    const int voicingStep = static_cast<int> (vd * static_cast<float> (maxSteps) + 0.001f);

    // First sort ascending before rotating inversions
    for (int i = 0; i < count - 1; ++i)
    {
        for (int j = i + 1; j < count; ++j)
        {
            if (midiNotes[j] < midiNotes[i])
            {
                std::swap (midiNotes[i], midiNotes[j]);
                std::swap (isExt[i], isExt[j]);
            }
        }
    }

    const int inversions = voicingStep % count;
    const int octaveLift = (voicingStep >= count) ? 1 : 0;

    for (int inv = 0; inv < inversions; ++inv)
    {
        midiNotes[0] += 12;
        // Re-sort ascending
        for (int i = 0; i < count - 1; ++i)
        {
            if (midiNotes[i] > midiNotes[i + 1])
            {
                std::swap (midiNotes[i], midiNotes[i + 1]);
                std::swap (isExt[i], isExt[i + 1]);
            }
        }
    }

    // Keep chord inside pleasant musical range (C3..G6)
    for (int i = 0; i < count; ++i)
    {
        if (octaveLift > 0 && i == count - 1)
        {
            midiNotes[i] += 12;
        }
        while (midiNotes[i] > 91) midiNotes[i] -= 12;
        while (midiNotes[i] < 36) midiNotes[i] += 12;
    }

    // Final ascending sort and deduplicate
    for (int i = 0; i < count - 1; ++i)
    {
        for (int j = i + 1; j < count; ++j)
        {
            if (midiNotes[j] < midiNotes[i])
            {
                std::swap (midiNotes[i], midiNotes[j]);
                std::swap (isExt[i], isExt[j]);
            }
        }
    }

    int finalCount = 0;
    for (int i = 0; i < count; ++i)
    {
        if (finalCount > 0 && midiNotes[i] == snap.notes[finalCount - 1])
            continue;
        snap.notes[finalCount] = static_cast<int8_t> (clampMidi (midiNotes[i]));
        snap.isExtension[finalCount] = isExt[i];
        ++finalCount;
    }

    // Bass note sits cleanly below chord (MIDI 28..52 range)
    int bassNote = effectiveRoot - 12;
    while (bassNote > 52) bassNote -= 12;
    while (bassNote < 28) bassNote += 12;

    snap.rootMidi = static_cast<int8_t> (effectiveRoot);
    snap.bassMidi = static_cast<int8_t> (bassNote);
    snap.noteCount = static_cast<uint8_t> (finalCount);
    formatChordName (snap.name, static_cast<int> (sizeof (snap.name)),
                     wrapPc (effectiveRoot), q, ext6, ext7, extMaj7, ext9);
    snap.valid = (finalCount > 0);
    return snap;
}

} // namespace GoldenOrchid
