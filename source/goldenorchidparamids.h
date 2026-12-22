#pragma once

#include <array>
#include <cmath>
#include <cstdint>

#ifndef GOLDEN_ORCHID_NO_VST3
#include "pluginterfaces/vst/vsttypes.h"
#endif

namespace GoldenOrchid {

#ifdef GOLDEN_ORCHID_NO_VST3
using ParamIdType = uint32_t;
#else
using ParamIdType = Steinberg::Vst::ParamID;
#endif

// Immutable VST3 parameter IDs. Never renumber existing IDs so DAW automation remains intact.
enum ParamIds : ParamIdType
{
    // Master / Global (0..9)
    kGainId = 0,          // Master output gain (preserved from Milestone 1)
    kPresetId = 1,        // Factory patch index
    kBpmId = 2,           // Internal BPM (40..220) when host transport inactive / Sync Off
    kHostSyncId = 3,      // 0 = Internal BPM, 1 = Follow Host Tempo
    kPanicId = 4,         // Trigger all-notes-off / clear tails

    // Harmony Engine (10..29)
    kKeyModeId = 10,      // 0 = Chromatic/Manual, 1 = Key Mode locked to scale
    kKeyRootId = 11,      // 0..11 (C..B)
    kScaleId = 12,        // 0..9 (Major, Minor, Dorian, Phrygian, Lydian, Mixolydian, HarmMin, MelMin, PentMin, PentMaj)
    kChordQualityId = 13, // 0=Auto(Key), 1=Dim, 2=Min, 3=Maj, 4=Sus4, 5=Aug, 6=Power5
    kExt6Id = 14,         // 0/1 toggle 6th
    kExt7Id = 15,         // 0/1 toggle m7
    kExtMaj7Id = 16,      // 0/1 toggle M7
    kExt9Id = 17,         // 0/1 toggle 9th
    kPlayTierId = 18,     // 0=Simple, 1=Advanced, 2=Free, 3=Direct (raw MIDI passthrough)
    kVoicingDialId = 19,  // 0..1 continuous inversion + drop voicing wheel
    kVoiceSpreadId = 20,  // 0=Closed(1oct), 1=Open, 2=Wide(2oct), 3=Drop2
    kOctaveShiftId = 21,  // -2..+2 octaves (discrete 4 steps, center 0)
    kMidiVelCurveId = 22, // 0=Soft, 1=Linear, 2=Hard, 3=Fixed
    kLatchId = 23,        // 0/1 Hold/Latch for chord & performance modes

    // Performance Modes (30..39)
    kPerfModeId = 30,     // 0=Off, 1=Strum, 2=Slop, 3=Arp, 4=Pattern, 5=Harp
    kPerfRateId = 31,     // Division index (1/1, 1/2, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32) or speed
    kPerfAmountId = 32,   // Strum time / Slop randomness / Harp speed / Arp gate
    kPerfOctavesId = 33,  // 0=1 Oct, 1=2 Oct
    kPerfDirectionId = 34,// 0=Up, 1=Down, 2=UpDown, 3=Random
    kPerfPatternId = 35,  // 0..11 rhythmic chord patterns
    kPerfSwingId = 36,    // 0..1 swing (0%..66%)
    kPerfDensitySyncId = 37, // 0/1 Arp timing scales with note count (Orchid ORC-1 feel)
    kPerfLockId = 38,     // 0/1 lock performance settings across preset changes

    // Chord Sound Engines (40..59)
    kSynthEngineId = 40,  // 0=VA, 1=FM, 2=Reed Piano, 3=Tape Keys
    kChordPresetId = 41,  // 0..15 engine timbre preset variations
    kSynthCutoffId = 42,  // Filter cutoff / brightness (0..1 -> 80Hz..16kHz)
    kSynthResoId = 43,    // Filter resonance / FM index / Bark (0..1)
    kSynthAttackId = 44,  // Amp attack (0..1 -> 1ms..2.5s)
    kSynthDecayId = 45,   // Amp/Filter decay (0..1 -> 20ms..4s)
    kSynthSustainId = 46, // Amp sustain (0..1)
    kSynthReleaseId = 47, // Amp release (0..1 -> 10ms..4.5s)
    kSynthFilterEnvId = 48,// Filter / Mod envelope depth (0..1)
    kSynthDetuneId = 49,  // Unison / Analog Drift / Wow (0..1)
    kSynthDriveId = 50,   // Warm preamp drive / reed bark (0..1)
    kSynthChorusId = 51,  // Stereo chorus / tremolo depth (0..1)
    kSynthLevelId = 52,   // Chord synth bus level (0..1)
    kSynthToneId = 53,    // Engine-specific character (VA shape / FM algo / Reed bell / Tape formant)

    // Independent Bass Engine (60..69)
    kBassModeId = 60,     // 0=Off, 1=Follow, 2=Fifth, 3=Walk, 4=Solo
    kBassPresetId = 61,   // 0..11 bass sound presets
    kBassPatternId = 62,  // 0..7 (Sustain, 8th Pulse, Syncopated, Octave Pump, Walking, Dotted, Stabs, Acid)
    kBassOctaveId = 63,   // -2..0 octaves relative (discrete 2 steps: -2, -1, 0)
    kBassGlideId = 64,    // Portamento time (0..1 -> 0..250ms)
    kBassCutoffId = 65,   // Bass filter cutoff (0..1)
    kBassLevelId = 66,    // Bass bus level (0..1)

    // MIDI Chord Looper (70..79)
    kLoopStateId = 70,    // 0=Stop, 1=Play, 2=Rec, 3=Overdub
    kLoopLengthId = 71,   // 0=1 Bar, 1=2 Bars, 2=4 Bars, 3=8 Bars
    kLoopQuantizeId = 72, // 0=Off, 1=1/8, 2=1/16
    kLoopUndoId = 73,     // Momentary trigger (1 fires undo)
    kLoopClearId = 74,    // Momentary trigger (1 fires clear)
    kLoopLevelId = 75,    // Looper playback velocity scale (0..1)

    // Drum Machine (80..89)
    kDrumEnableId = 80,   // 0=Off, 1=On
    kDrumPatternId = 81,  // 0..19 (20 musical patterns)
    kDrumVariationId = 82,// 0=A, 1=B, 2=A+Fill
    kDrumSwingId = 83,    // 0..1 drum swing
    kDrumDriveId = 84,    // Drum bus tape saturation (0..1)
    kDrumReverbId = 85,   // Drum room reverb send (0..1)
    kDrumLevelId = 86,    // Drum bus level (0..1)
    kDrumSendEchoId = 87, // Drum send to Golden Tape Echo (0..1)

    // Golden Tape Echo & Reverb (90..109)
    kEchoEnableId = 90,   // 0=Off, 1=On
    kEchoModeId = 91,     // 0=Studio Clean, 1=Warm RE-201, 2=Aged Cassette, 3=Dub Drift
    kEchoHeadModeId = 92, // 0..10 (11 classic Space Echo multi-head combinations)
    kEchoSyncId = 93,     // 0=Free ms, 1=Tempo Sync
    kEchoTimeId = 94,     // Base delay time (0..1 -> 40ms..1200ms) or sync division
    kEchoFeedbackId = 95, // Repeats / intensity (0..1 -> 0%..110% musical self-osc)
    kEchoSatId = 96,      // Magnetic tape saturation (0..1)
    kEchoWearId = 97,     // Progressive degradation / aging (0..1)
    kEchoWowId = 98,      // Slow capstan pitch drift (0..1)
    kEchoFlutterId = 99,  // Fast roller modulation (0..1)
    kEchoSpreadId = 100,  // Stereo head spread / ping-pong (0..1)
    kEchoHissId = 101,    // Analog tape hiss floor (0..1)
    kEchoMixId = 102,     // Wet/Dry tape echo mix (0..1)
    kEchoLockId = 103,    // 0/1 lock FX across preset changes

    kReverbMixId = 104,   // Stereo plate/spring reverb mix (0..1)
    kReverbDecayId = 105, // Reverb decay time (0..1)
    kReverbDampId = 106,  // Reverb high-frequency damping (0..1)

    kParamCountSentinel
};

constexpr double kDefaultGain = 0.72;
constexpr int32_t kNumFactoryPresets = 24;
constexpr int32_t kNumChordPresets = 16;
constexpr int32_t kNumBassPresets = 12;
constexpr int32_t kNumPerfPatterns = 12;
constexpr int32_t kNumDrumPatterns = 20;
constexpr int32_t kNumScales = 10;
constexpr int32_t kNumEchoHeadCombos = 11;

struct ParamSpec
{
    ParamIdType id;
    const char* name;
    const char* units;
    double defaultNorm;
    int32_t stepCount; // 0 = continuous
    bool canAutomate;
};

// Normalized parameter metadata table (single source of truth for defaults & state v2).
inline constexpr std::array<ParamSpec, 80> kParamSpecs {{
    // Master / Global
    {kGainId,            "Master Gain",      "%",    0.72, 0,  true},
    {kPresetId,          "Preset",           "",     0.0,  23, false},
    {kBpmId,             "Tempo",            "BPM",  0.3889, 0, true}, // ~110 BPM
    {kHostSyncId,        "Host Sync",        "",     1.0,  1,  false},
    {kPanicId,           "Panic",            "",     0.0,  1,  false},

    // Harmony Engine
    {kKeyModeId,         "Key Mode",         "",     1.0,  1,  true},
    {kKeyRootId,         "Key Root",         "",     0.0,  11, true}, // C
    {kScaleId,           "Scale",            "",     0.0,  9,  true}, // Major
    {kChordQualityId,    "Chord Type",       "",     0.0,  6,  true}, // Auto (Key)
    {kExt6Id,            "Ext 6th",          "",     0.0,  1,  true},
    {kExt7Id,            "Ext m7",           "",     0.0,  1,  true},
    {kExtMaj7Id,         "Ext Maj7",         "",     0.0,  1,  true},
    {kExt9Id,            "Ext 9th",          "",     0.0,  1,  true},
    {kPlayTierId,        "Play Tier",        "",     0.3334, 3, true}, // Advanced
    {kVoicingDialId,     "Voicing Dial",     "",     0.25, 0,  true},
    {kVoiceSpreadId,     "Voice Spread",     "",     0.3334, 3, true}, // Open
    {kOctaveShiftId,     "Octave Shift",     "oct",  0.5,  4,  true}, // 0
    {kMidiVelCurveId,    "Vel Curve",        "",     0.3334, 3, false},
    {kLatchId,           "Latch Hold",       "",     0.0,  1,  true},

    // Performance Modes
    {kPerfModeId,        "Perf Mode",        "",     0.2,  5,  true}, // Strum
    {kPerfRateId,        "Perf Rate",        "",     0.5715, 7, true}, // 1/8T or 1/16
    {kPerfAmountId,      "Perf Amount",      "%",    0.35, 0,  true},
    {kPerfOctavesId,     "Perf Octaves",     "",     0.0,  1,  true},
    {kPerfDirectionId,   "Perf Direction",   "",     0.0,  3,  true},
    {kPerfPatternId,     "Perf Pattern",     "",     0.0,  11, true},
    {kPerfSwingId,       "Perf Swing",       "%",    0.15, 0,  true},
    {kPerfDensitySyncId, "Arp Density Sync", "",     1.0,  1,  false},
    {kPerfLockId,        "Perf Lock",        "",     0.0,  1,  false},

    // Chord Sound Engines
    {kSynthEngineId,     "Sound Engine",     "",     0.0,  3,  true}, // VA
    {kChordPresetId,     "Timbre Preset",    "",     0.0,  15, true},
    {kSynthCutoffId,     "Cutoff",           "%",    0.68, 0,  true},
    {kSynthResoId,       "Resonance",        "%",    0.20, 0,  true},
    {kSynthAttackId,     "Attack",           "%",    0.08, 0,  true},
    {kSynthDecayId,      "Decay",            "%",    0.45, 0,  true},
    {kSynthSustainId,    "Sustain",          "%",    0.72, 0,  true},
    {kSynthReleaseId,    "Release",          "%",    0.42, 0,  true},
    {kSynthFilterEnvId,  "Filter Env",       "%",    0.38, 0,  true},
    {kSynthDetuneId,     "Analog Drift",     "%",    0.28, 0,  true},
    {kSynthDriveId,      "Drive",            "%",    0.18, 0,  true},
    {kSynthChorusId,     "Chorus / Trem",    "%",    0.35, 0,  true},
    {kSynthLevelId,      "Chord Level",      "%",    0.78, 0,  true},
    {kSynthToneId,       "Character",        "%",    0.30, 0,  true},

    // Independent Bass Engine
    {kBassModeId,        "Bass Mode",        "",     0.25, 4,  true}, // Follow
    {kBassPresetId,      "Bass Sound",       "",     0.0,  11, true},
    {kBassPatternId,     "Bass Pattern",     "",     0.0,  7,  true},
    {kBassOctaveId,      "Bass Octave",      "oct",  0.5,  2,  true}, // -1 oct
    {kBassGlideId,       "Bass Glide",       "%",    0.15, 0,  true},
    {kBassCutoffId,      "Bass Cutoff",      "%",    0.48, 0,  true},
    {kBassLevelId,       "Bass Level",       "%",    0.62, 0,  true},

    // MIDI Looper
    {kLoopStateId,       "Looper State",     "",     0.0,  3,  false},
    {kLoopLengthId,      "Loop Length",      "bars", 0.3334, 3, false}, // 2 bars
    {kLoopQuantizeId,    "Loop Quantize",    "",     0.5,  2,  false}, // 1/8
    {kLoopUndoId,        "Loop Undo",        "",     0.0,  1,  false},
    {kLoopClearId,       "Loop Clear",       "",     0.0,  1,  false},
    {kLoopLevelId,       "Loop Level",       "%",    0.85, 0,  true},

    // Drum Machine
    {kDrumEnableId,      "Drums On",         "",     0.0,  1,  true},
    {kDrumPatternId,     "Drum Pattern",     "",     0.0,  19, true},
    {kDrumVariationId,   "Drum Variation",   "",     0.0,  2,  true},
    {kDrumSwingId,       "Drum Swing",       "%",    0.15, 0,  true},
    {kDrumDriveId,       "Drum Tape Sat",    "%",    0.25, 0,  true},
    {kDrumReverbId,      "Drum Room",        "%",    0.22, 0,  true},
    {kDrumLevelId,       "Drum Level",       "%",    0.65, 0,  true},
    {kDrumSendEchoId,    "Drum Echo Send",   "%",    0.10, 0,  true},

    // Golden Tape Echo & Reverb
    {kEchoEnableId,      "Tape Echo On",     "",     1.0,  1,  true},
    {kEchoModeId,        "Tape Mode",        "",     0.3334, 3, true}, // Warm RE-201
    {kEchoHeadModeId,    "Tape Heads",       "",     0.4,  10, true}, // Combo 4 (1+2+3 classic!)
    {kEchoSyncId,        "Echo Sync",        "",     1.0,  1,  true},
    {kEchoTimeId,        "Echo Time",        "",     0.4286, 0, true}, // ~3/16 or ~340ms
    {kEchoFeedbackId,    "Echo Repeats",     "%",    0.44, 0,  true},
    {kEchoSatId,         "Tape Saturation",  "%",    0.35, 0,  true},
    {kEchoWearId,        "Tape Wear",        "%",    0.32, 0,  true},
    {kEchoWowId,         "Tape Wow",         "%",    0.24, 0,  true},
    {kEchoFlutterId,     "Tape Flutter",     "%",    0.18, 0,  true},
    {kEchoSpreadId,      "Echo Stereo",      "%",    0.65, 0,  true},
    {kEchoHissId,        "Tape Hiss",        "%",    0.08, 0,  true},
    {kEchoMixId,         "Echo Mix",         "%",    0.32, 0,  true},
    {kEchoLockId,        "FX Lock",          "",     0.0,  1,  false},

    {kReverbMixId,       "Reverb Mix",       "%",    0.28, 0,  true},
    {kReverbDecayId,     "Reverb Decay",     "%",    0.58, 0,  true},
    {kReverbDampId,      "Reverb Damp",      "%",    0.45, 0,  true},
    // Padding note: keep array count accurate if adding more params.
}};

// Helper to map normalized [0..1] to integer index [0..stepCount].
inline int32_t normToStep (double norm, int32_t stepCount)
{
    if (stepCount <= 0) return 0;
    if (!std::isfinite (norm) || norm <= 0.0) return 0;
    if (norm >= 1.0) return stepCount;
    return static_cast<int32_t> (norm * stepCount + 0.5);
}

inline double stepToNorm (int32_t step, int32_t stepCount)
{
    if (stepCount <= 0) return 0.0;
    if (step <= 0) return 0.0;
    if (step >= stepCount) return 1.0;
    return static_cast<double> (step) / static_cast<double> (stepCount);
}

} // namespace GoldenOrchid
