#pragma once

#include <juce_graphics/juce_graphics.h>
#include "Engine/MpcTypes.h"
#include <array>

namespace gs2xll {

// Exact normalized UI coordinates exported from blender/layout_spec.py
// Ensures 0.0px alignment between Blender Cycles renders and JUCE interactive controls.
struct NormRect {
    float x, y, w, h;

    juce::Rectangle<float> toBounds(const juce::Rectangle<float>& parent) const {
        return {
            parent.getX() + x * parent.getWidth(),
            parent.getY() + y * parent.getHeight(),
            w * parent.getWidth(),
            h * parent.getHeight()
        };
    }

    juce::Rectangle<int> toIntBounds(const juce::Rectangle<float>& parent) const {
        return toBounds(parent).toNearestInt();
    }
};

struct NormCenterSize {
    float cx, cy, w, h;

    NormRect toRect() const {
        return { cx - w * 0.5f, cy - h * 0.5f, w, h };
    }
};

namespace Layout {

constexpr float kAspectRatio = 1.5f; // 1200 x 800 (266mm x 177.33mm)
constexpr int   kDefaultW    = 1080;
constexpr int   kDefaultH    = 720;

constexpr NormRect kLcdRect { 0.2760f, 0.1045f, 0.2345f, 0.0715f };

// Left Column Controls
constexpr float kLeftCx = 0.1045f;
constexpr NormCenterSize kKnobMainVol { kLeftCx, 0.1810f, 0.0800f, 0.1200f };
constexpr NormCenterSize kKnobRecGain { kLeftCx, 0.3730f, 0.0800f, 0.1200f };
constexpr NormCenterSize kFaderTrack  { kLeftCx, 0.7550f, 0.0440f, 0.3050f };
constexpr float kFaderTopNorm  = 0.6180f;
constexpr float kFaderBotNorm  = 0.8920f;
constexpr float kFaderCapW     = 0.0380f;
constexpr float kFaderCapH     = 0.1020f;

// Top Right
constexpr NormCenterSize kDataWheel     { 0.6940f, 0.1750f, 0.1260f, 0.1890f };
constexpr NormCenterSize kCursorCluster { 0.8520f, 0.1480f, 0.1240f, 0.1250f };

// 12 Pads (index 0..11 = PAD 1..PAD 12)
constexpr std::array<float, 3> kPadColsCx { 0.2430f, 0.3888f, 0.5346f };
constexpr std::array<float, 4> kPadRowsCy { 0.8400f, 0.6680f, 0.4950f, 0.3220f }; // bottom -> top
constexpr float kPadW = 0.1155f;
constexpr float kPadH = 0.1260f;

inline NormRect getPadRect(int pad0to11) {
    int row = pad0to11 / 3;
    int col = pad0to11 % 3;
    return NormCenterSize{ kPadColsCx[static_cast<size_t>(col)], kPadRowsCy[static_cast<size_t>(row)], kPadW, kPadH }.toRect();
}

// Right Panel 4 Columns
constexpr std::array<float, 4> kRCols { 0.6580f, 0.7340f, 0.8100f, 0.8860f };
constexpr float kPillW = 0.0410f;
constexpr float kPillH = 0.0265f;
constexpr float kSqW   = 0.0525f;
constexpr float kSqH   = 0.0755f;

enum class ButtonVisualKind { Pill, SquareWhite, SquareRed };

struct ButtonDef {
    HardwareButton id;
    NormCenterSize box;
    ButtonVisualKind kind;
    const char* tooltip;
};

inline const std::array<ButtonDef, 27>& getButtonDefs() {
    static const std::array<ButtonDef, 27> defs {{
        { HardwareButton::QAfter,        { kLeftCx,   0.5380f, kPillW, kPillH }, ButtonVisualKind::Pill,        "Q-Link AFTER (Real-time modulation)" },
        { HardwareButton::FullLevel,     { kRCols[2], 0.3040f, kPillW, kPillH }, ButtonVisualKind::Pill,        "FULL LEVEL / CANCEL" },
        { HardwareButton::TwelveLevels,  { kRCols[3], 0.3040f, kPillW, kPillH }, ButtonVisualKind::Pill,        "12 LEVELS / DO IT" },
        { HardwareButton::BankA,         { kRCols[0], 0.3860f, kPillW, kPillH }, ButtonVisualKind::Pill,        "PAD BANK A (Pads 1-12)" },
        { HardwareButton::BankB,         { kRCols[1], 0.3860f, kPillW, kPillH }, ButtonVisualKind::Pill,        "PAD BANK B (Pads 13-24)" },
        { HardwareButton::BankC,         { kRCols[2], 0.3860f, kPillW, kPillH }, ButtonVisualKind::Pill,        "PAD BANK C (Pads 25-36)" },
        { HardwareButton::BankD,         { kRCols[3], 0.3860f, kPillW, kPillH }, ButtonVisualKind::Pill,        "PAD BANK D (Pads 37-48)" },
        { HardwareButton::TapTempo,      { kRCols[0], 0.4670f, kPillW, kPillH }, ButtonVisualKind::Pill,        "TAP TEMPO" },
        { HardwareButton::NoteRepeat,    { kRCols[1], 0.4670f, kPillW, kPillH }, ButtonVisualKind::Pill,        "NOTE REPEAT (Hold + Pad)" },
        { HardwareButton::TrackMute,     { kRCols[2], 0.4670f, kPillW, kPillH }, ButtonVisualKind::Pill,        "TRACK MUTE" },
        { HardwareButton::Status,        { kRCols[3], 0.4670f, kPillW, kPillH }, ButtonVisualKind::Pill,        "STATUS (RAM / Voices / Events)" },
        { HardwareButton::Mode,          { kRCols[0], 0.5510f, kPillW, kPillH }, ButtonVisualKind::Pill,        "MODE (+ Pad 1-12 to select mode)" },
        { HardwareButton::TimingCorrect, { kRCols[1], 0.5510f, kPillW, kPillH }, ButtonVisualKind::Pill,        "TIMING CORRECT (Quantize & Swing)" },
        { HardwareButton::Metronome,     { kRCols[2], 0.5510f, kPillW, kPillH }, ButtonVisualKind::Pill,        "METRONOME (Click & Count-in)" },
        { HardwareButton::Numeric,       { kRCols[3], 0.5510f, kPillW, kPillH }, ButtonVisualKind::Pill,        "NUMERIC Entry Mode" },
        { HardwareButton::Sequence,      { kRCols[0], 0.6350f, kPillW, kPillH }, ButtonVisualKind::Pill,        "MAIN SEQUENCE Screen" },
        { HardwareButton::Track,         { kRCols[1], 0.6350f, kPillW, kPillH }, ButtonVisualKind::Pill,        "MAIN TRACK Screen" },
        { HardwareButton::Params,        { kRCols[2], 0.6350f, kPillW, kPillH }, ButtonVisualKind::Pill,        "PARAMS (Sequence / Track Params)" },
        { HardwareButton::EraseUndo,     { kRCols[3], 0.6350f, kPillW, kPillH }, ButtonVisualKind::Pill,        "ERASE / UNDO (Hold + Pad or SHIFT+UNDO)" },
        { HardwareButton::Shift,         { kRCols[0], 0.7200f, kPillW, kPillH }, ButtonVisualKind::Pill,        "SHIFT (Secondary Functions)" },
        { HardwareButton::LocateLeft,    { kRCols[1], 0.7200f, kPillW, kPillH }, ButtonVisualKind::Pill,        "LOCATE < STEP (SHIFT: < EVENT)" },
        { HardwareButton::LocateRight,   { kRCols[2], 0.7200f, kPillW, kPillH }, ButtonVisualKind::Pill,        "LOCATE > STEP (SHIFT: > EVENT)" },
        { HardwareButton::PlayStart,     { kRCols[3], 0.7350f, kSqW,   kSqH   }, ButtonVisualKind::SquareWhite, "PLAY START (Bar 1)" },
        { HardwareButton::Rec,           { kRCols[0], 0.8700f, kSqW,   kSqH   }, ButtonVisualKind::SquareRed,   "REC (Record)" },
        { HardwareButton::Overdub,       { kRCols[1], 0.8700f, kSqW,   kSqH   }, ButtonVisualKind::SquareRed,   "OVER DUB" },
        { HardwareButton::Stop,          { kRCols[2], 0.8700f, kSqW,   kSqH   }, ButtonVisualKind::SquareWhite, "STOP" },
        { HardwareButton::Play,          { kRCols[3], 0.8700f, kSqW,   kSqH   }, ButtonVisualKind::SquareWhite, "PLAY" },
    }};
    return defs;
}

} // namespace Layout
} // namespace gs2xll
