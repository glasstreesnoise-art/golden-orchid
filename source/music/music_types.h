#pragma once

#include <array>
#include <cstdint>

namespace GoldenOrchid {

static constexpr int kMaxChordNotes = 8;
static constexpr int kMaxSynthVoices = 16;

enum class ScaleType : int
{
    Major = 0,
    NaturalMinor,
    Dorian,
    Phrygian,
    Lydian,
    Mixolydian,
    HarmonicMinor,
    MelodicMinor,
    PentatonicMinor,
    PentatonicMajor,
    Count
};

enum class ChordQuality : int
{
    Auto = 0, // Use diatonic chord from Key Mode scale
    Diminished,
    Minor,
    Major,
    Sus4,
    Augmented,
    Power5,
    Count
};

enum class PlayTier : int
{
    Simple = 0,
    Advanced,
    Free,
    Direct, // Bypass chord generator so external MIDI chords pass straight through
    Count
};

enum class VoiceSpread : int
{
    Closed = 0, // Packed tightly inside one octave (classic ORC-1 feel)
    Open,       // Musical open spacing across ~1.5 octaves
    Wide,       // Spread up to 2 octaves with wide bass-top breathing room
    Drop2,      // Drop-2 jazz voicing
    Count
};

enum class PerfMode : int
{
    Off = 0,
    Strum,
    Slop,
    Arpeggiator,
    Pattern,
    Harp,
    Count
};

enum class PerfDirection : int
{
    Up = 0,
    Down,
    UpDown,
    Random,
    Count
};

enum class BassMode : int
{
    Off = 0,
    Follow,
    Fifth,
    Walk,
    Solo,
    Count
};

enum class SynthEngineType : int
{
    VirtualAnalog = 0,
    FM,
    ReedPiano,
    TapeKeys,
    Count
};

enum class TapeEchoMode : int
{
    StudioClean = 0,
    WarmRE201,
    AgedCassette,
    DubDrift,
    Count
};

enum class LooperMode : int
{
    Stopped = 0,
    Playing,
    Recording,
    Overdubbing
};

struct ChordSnapshot
{
    int8_t rootMidi {-1};           // Original root MIDI note (0..127)
    int8_t bassMidi {-1};           // Suggested bass MIDI note
    uint8_t noteCount {0};
    std::array<int8_t, kMaxChordNotes> notes {};       // Voiced MIDI notes sorted low->high
    std::array<uint8_t, kMaxChordNotes> isExtension {}; // 1 if extension tone (6,7,9,11,13)
    char name[24] {"---"};
    bool valid {false};
};

// Event passed from Harmony/Looper -> Performance -> Synth/Bass.
struct MusicNoteEvent
{
    int32_t sampleOffset {0};
    int8_t pitch {60};
    float velocity {0.8f};
    bool isNoteOn {false};
    bool isBass {false};
    uint32_t tag {0}; // Distinguishes chord vs arp vs bass voices
};

// Compact real-time chord trigger snapshot for the MIDI Chord Looper (zero heap alloc).
struct LoopChordEvent
{
    double beatOffset {0.0}; // Position inside loop in quarter notes (beats)
    double durationBeats {1.0};
    int8_t rootMidi {60};
    float velocity {0.8f};
    uint8_t chordQuality {0};
    uint8_t extMask {0}; // bit0=6, bit1=m7, bit2=M7, bit3=9
    uint8_t active {0};
};

// Lock-free telemetry snapshot pushed from Processor -> Controller/GUI.
struct UiTelemetry
{
    float peakL {0.0f};
    float peakR {0.0f};
    float echoActivity {0.0f};
    float bpm {110.0f};
    int8_t rootMidi {-1};
    int8_t bassMidi {-1};
    uint8_t chordNoteCount {0};
    std::array<int8_t, kMaxChordNotes> chordNotes {};
    char chordName[24] {"---"};
    uint8_t activeDrumStep {0};
    uint8_t drumRunning {0};
    uint8_t loopState {0};
    float loopProgress {0.0f};
    uint16_t loopEventCount {0};
    uint8_t loopUndoDepth {0};
    uint8_t activeVoices {0};
    uint8_t chordMatrixQuality {0};
    uint8_t chordMatrixExtMask {0};
};

inline const char* noteName (int pitchClass)
{
    static constexpr const char* kNames[12] = {
        "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"
    };
    return kNames[((pitchClass % 12) + 12) % 12];
}

inline const char* scaleName (int idx)
{
    static constexpr const char* kNames[10] = {
        "Major", "Natural Min", "Dorian", "Phrygian", "Lydian",
        "Mixolydian", "Harmonic Min", "Melodic Min", "Pent Minor", "Pent Major"
    };
    if (idx < 0 || idx >= 10) return "Major";
    return kNames[idx];
}

inline const char* perfModeName (int idx)
{
    static constexpr const char* kNames[6] = {
        "Off", "Strum", "Slop", "Arp", "Pattern", "Harp"
    };
    if (idx < 0 || idx >= 6) return "Off";
    return kNames[idx];
}

inline const char* synthEngineName (int idx)
{
    static constexpr const char* kNames[4] = {
        "Virtual Analog", "4-Op FM", "Reed Piano", "Tape Keys"
    };
    if (idx < 0 || idx >= 4) return "Virtual Analog";
    return kNames[idx];
}

inline const char* bassModeName (int idx)
{
    static constexpr const char* kNames[5] = {
        "Off", "Follow", "Fifth", "Walk", "Solo"
    };
    if (idx < 0 || idx >= 5) return "Off";
    return kNames[idx];
}

inline const char* tapeModeName (int idx)
{
    static constexpr const char* kNames[4] = {
        "Studio Clean", "Warm RE-201", "Aged Cassette", "Dub Drift"
    };
    if (idx < 0 || idx >= 4) return "Warm RE-201";
    return kNames[idx];
}

} // namespace GoldenOrchid
