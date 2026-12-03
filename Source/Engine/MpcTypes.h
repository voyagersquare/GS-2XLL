#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace gs2xll {

// ============================================================================
// Hardware Constants (Exact Akai MPC500 Specification)
// ============================================================================
constexpr int kNumPhysicalPads    = 12;
constexpr int kNumPadBanks        = 4;   // A, B, C, D
constexpr int kPadsPerProgram     = kNumPhysicalPads * kNumPadBanks; // 48
constexpr int kLayersPerPad       = 4;   // Up to 4-way velocity layering
constexpr int kMaxPrograms        = 24;
constexpr int kMaxPolyphony       = 32;
constexpr int kMaxSequences       = 99;
constexpr int kTracksPerSequence  = 48;
constexpr int kMaxSongs           = 20;
constexpr int kMaxStepsPerSong    = 250;
constexpr int kMaxSequencerEvents = 100000;
constexpr int kPpq                = 96;  // Classic MPC 96 PPQ resolution
constexpr double kNativeSampleRate = 44100.0;

constexpr size_t kRamStandardBytes = 16u * 1024u * 1024u;   // 16 MB standard (11.5 MB usable sound RAM)
constexpr size_t kRamExpandedBytes = 128u * 1024u * 1024u;  // 128 MB EXM128 expansion
constexpr size_t kFlashRomBytes    = 5u * 1024u * 1024u;    // 5 MB internal Flash ROM

// Default MIDI notes for Banks A..D (48 pads starting at MIDI note 35)
constexpr int kBaseMidiNote = 35;

// ============================================================================
// Operating Modes (Exact MPC500 Front Panel Mode Architecture)
// ============================================================================
enum class OperatingMode : int {
    MainSequence = 0,   // [SEQUENCE]
    MainTrack,          // [TRACK]
    Params,             // [PARAMS] (context-sensitive)
    Slider,             // [MODE] + PAD 1
    Load,               // [MODE] + PAD 2
    Save,               // [MODE] + PAD 3
    Record,             // [MODE] + PAD 4 (Audio Sampling / Resampling)
    Trim,               // [MODE] + PAD 5
    Program,            // [MODE] + PAD 6
    MidiSync,           // [MODE] + PAD 7
    Other,              // [MODE] + PAD 8
    Effect,             // [MODE] + PAD 9
    SeqEdit,            // [MODE] + PAD 10
    StepEdit,           // [MODE] + PAD 11
    Song,               // [MODE] + PAD 12
    TimingCorrect,      // [TIMING CORRECT]
    Metronome,          // [METRONOME]
    TrackMute,          // [TRACK MUTE]
    Status,             // [STATUS]
    TwelveLevelsSetup,  // [12 LEVELS]
    EraseScreen,        // [ERASE/UNDO] when stopped
    RecordKeep          // Authentic MPC500 "Keep or Retry" screen after stopping audio recording
};

// ============================================================================
// Front-Panel Hardware Button IDs
// ============================================================================
enum class HardwareButton : int {
    QAfter = 0,
    FullLevel,
    TwelveLevels,
    BankA,
    BankB,
    BankC,
    BankD,
    TapTempo,
    NoteRepeat,
    TrackMute,
    Status,
    Mode,
    TimingCorrect,
    Metronome,
    Numeric,
    Sequence,
    Track,
    Params,
    EraseUndo,
    Shift,
    LocateLeft,
    LocateRight,
    PlayStart,
    Rec,
    Overdub,
    Stop,
    Play,
    CursorUp,
    CursorDown,
    CursorLeft,
    CursorRight,
    Count
};

// ============================================================================
// Sampler / Voice Enums
// ============================================================================
enum class PlayMode : int {
    OneShot = 0,
    NoteOn  = 1
};

enum class DecayMode : int {
    Start = 0, // Decay begins right after Attack
    End   = 1  // Decay ramps down to reach 0 at sample end
};

enum class VoiceOverlap : int {
    Poly = 0,
    Mono = 1
};

enum class FxBusSend : int {
    Off = 0,
    Fx1 = 1,
    Fx2 = 2
};

enum class TwelveLevelParam : int {
    Tune  = 0,
    Level = 1
};

enum class QLinkTarget : int {
    Tune   = 0,
    Filter = 1,
    Level  = 2
};

// ============================================================================
// Effects Types (All 10 Authentic MPC500 Stereo Multi-FX + Off)
// ============================================================================
enum class EffectType : int {
    Off = 0,
    Chorus,
    Flanger,
    BitGrunger,
    FourBandEQ,
    Compressor,
    PhaseShifter,
    Tremolo,
    FlyingPan,
    Reverb,
    Delay,
    Count
};

inline const char* effectTypeName(EffectType t) {
    switch (t) {
        case EffectType::Off:          return "OFF";
        case EffectType::Chorus:       return "CHORUS";
        case EffectType::Flanger:      return "FLANGER";
        case EffectType::BitGrunger:   return "BIT GRUNGER";
        case EffectType::FourBandEQ:   return "4-BAND EQ";
        case EffectType::Compressor:   return "COMPRESSOR";
        case EffectType::PhaseShifter: return "PHASER";
        case EffectType::Tremolo:      return "TREMOLO";
        case EffectType::FlyingPan:    return "FLYING PAN";
        case EffectType::Reverb:       return "REVERB";
        case EffectType::Delay:        return "DELAY";
        default:                       return "OFF";
    }
}

// ============================================================================
// Sequencer / Quantize / Sync Enums
// ============================================================================
enum class TimingCorrectValue : int {
    Off = 0,
    Eighth,         // 1/8   (48 ticks)
    EighthTriplet,  // 1/8(3)(32 ticks)
    Sixteenth,      // 1/16  (24 ticks)
    SixteenthTrip,  // 1/16(3)(16 ticks)
    ThirtySecond,   // 1/32  (12 ticks)
    ThirtySecTrip   // 1/32(3)(8 ticks)
};

inline int timingCorrectTicks(TimingCorrectValue v) {
    switch (v) {
        case TimingCorrectValue::Off:           return 1;
        case TimingCorrectValue::Eighth:        return 48;
        case TimingCorrectValue::EighthTriplet: return 32;
        case TimingCorrectValue::Sixteenth:     return 24;
        case TimingCorrectValue::SixteenthTrip: return 16;
        case TimingCorrectValue::ThirtySecond:  return 12;
        case TimingCorrectValue::ThirtySecTrip: return 8;
        default:                                return 24;
    }
}

inline const char* timingCorrectName(TimingCorrectValue v) {
    switch (v) {
        case TimingCorrectValue::Off:           return "OFF";
        case TimingCorrectValue::Eighth:        return "1/8";
        case TimingCorrectValue::EighthTriplet: return "1/8(3)";
        case TimingCorrectValue::Sixteenth:     return "1/16";
        case TimingCorrectValue::SixteenthTrip: return "1/16(3)";
        case TimingCorrectValue::ThirtySecond:  return "1/32";
        case TimingCorrectValue::ThirtySecTrip: return "1/32(3)";
        default:                                return "1/16";
    }
}

enum class TrackType : int {
    Drum = 0,
    Midi = 1
};

enum class SyncMode : int {
    Internal = 0,
    MidiMaster,
    MidiSlave,
    HostSync
};

enum class PowerSourceMode : int {
    AcAdapter = 0,
    Battery6AA = 1
};

enum class RecordInputMode : int {
    StereoLR = 0,
    MonoL,
    MonoR,
    MainOutResample,
    PcLoopback
};

// ============================================================================
// UI Snapshot Passed Lock-Free From Engine -> Editor
// ============================================================================
struct HardwareLedState {
    bool fullLevel   = false;
    bool twelveLevel = false;
    int  activeBank  = 0;     // 0=A, 1=B, 2=C, 3=D
    bool playLed     = false;
    bool playBeat    = false;
    bool recLed      = false;
    bool overdubLed  = false;
    bool qAfterLed   = false;
    bool modePending = false;
    bool shiftHeld   = false;
    bool numericMode = false;
    bool eraseActive = false;
    bool noteRepeat  = false;
    std::array<bool, kNumPhysicalPads> padIndicators{};
};

struct LcdState {
    std::string line1 = "001.01 \x01:120.0 A"; // \x01 = custom quarter note glyph!
    std::string line2 = "Sq:01-Sequence01";
    int cursorRow = 0;        // 0 or 1, -1 = hidden
    int cursorColStart = 0;   // inclusive
    int cursorColEnd = 0;     // exclusive (highlighted field)
    bool backlightOn = true;
    int activeBank = 0;       // 0..3
    std::array<bool, kNumPhysicalPads> padBar{};
};

} // namespace gs2xll
