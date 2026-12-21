#pragma once

#include "music_types.h"

namespace GoldenOrchid {

struct HarmonyParams
{
    bool keyMode {true};
    int keyRoot {0};          // 0..11 (C..B)
    ScaleType scale {ScaleType::Major};
    ChordQuality quality {ChordQuality::Auto};
    bool ext6 {false};
    bool ext7 {false};
    bool extMaj7 {false};
    bool ext9 {false};
    PlayTier tier {PlayTier::Advanced};
    float voicingDial {0.25f}; // 0..1 continuous inversion/voicing wheel
    VoiceSpread spread {VoiceSpread::Open};
    int octaveShift {0};       // -2..+2
};

class HarmonyEngine
{
public:
    HarmonyEngine () = default;

    // Builds a voiced chord from a single root MIDI note and current harmonic settings.
    ChordSnapshot buildChord (int rootMidi, const HarmonyParams& params) const noexcept;

    // Helper: returns pitch class snapped to scale if keyMode is on.
    static int snapPitchToScale (int midiNote, int keyRoot, ScaleType scale, int& outDegree) noexcept;

    // Helper: determines diatonic triad quality for a given scale degree.
    static ChordQuality diatonicQuality (int keyRoot, ScaleType scale, int degree) noexcept;

    // Helper: builds a readable chord name string.
    static void formatChordName (char* out, int outSize, int rootPc, ChordQuality q,
                                 bool ext6, bool ext7, bool extMaj7, bool ext9) noexcept;

    // Helper: checks if a pitch class belongs to the scale.
    static bool isPitchInScale (int pitchClass, int keyRoot, ScaleType scale) noexcept;

    // Helper: returns the 5th or next diatonic scale tone above root.
    static int scaleDegreeOffset (ScaleType scale, int degree) noexcept;
    static int scaleLength (ScaleType scale) noexcept;
};

} // namespace GoldenOrchid
