#pragma once

#include "MpcTypes.h"
#include <array>
#include <string>

namespace gs2xll {

// ============================================================================
// Single Sample Layer inside a Pad (Up to 4 Layers per Pad with Vel Switching)
// ============================================================================
struct SampleLayer {
    int sampleIndex = -1;       // -1 = empty
    int level       = 100;      // 0..100
    int tuneTenths  = 0;        // -120..+120 (-12.0 .. +12.0 semitones)
    int velLow      = 0;        // 0..127 velocity window min
    int velHigh     = 127;      // 0..127 velocity window max
};

// ============================================================================
// Pad Configuration (48 Pads per Program = 12 Physical Pads x 4 Banks A..D)
// ============================================================================
struct PadProgram {
    std::array<SampleLayer, kLayersPerPad> layers{};

    int midiNote      = 35;               // Assigned MIDI note number (35..98)
    int level         = 100;              // 0..100 pad master level
    int pan           = 0;                // -50 (L) .. 0 (C) .. +50 (R)
    int tuneTenths    = 0;                // -120..+120

    // Amplitude Envelope (MPC500 Attack + Decay with STRT / END mode)
    int attack        = 0;                // 0..100 (0 ms .. 3000 ms)
    int decay         = 100;              // 0..100 (10 ms .. 5000 ms)
    DecayMode decayMode = DecayMode::End;
    PlayMode playMode   = PlayMode::OneShot;

    // Resonant 2-Pole Low-Pass Filter per voice
    int filterCutoff  = 100;              // 0..100 (40 Hz .. 20 kHz)
    int filterReso    = 0;                // 0..100 (Q = 0.707 .. 12.0)

    // Velocity Modulations (Chapter 12 of MPC500 Manual)
    int velToLevel    = 100;              // 0..100
    int velToFilter   = 0;                // 0..100
    int velToPitch    = 0;                // -120..+120
    int velToAttack   = 0;                // 0..100
    int velToStart    = 0;                // 0..100

    // Voice Overlap & Mute Group
    VoiceOverlap voiceOverlap = VoiceOverlap::Poly;
    int muteGroup             = 0;        // 0 = OFF, 1..32 = Choke Group

    // FX Send Routing
    FxBusSend fxBus   = FxBusSend::Off;
    int fxSendLevel   = 0;                // 0..100
};

// ============================================================================
// Q-Link Slider Configuration (Per Program, Chapter 8 of MPC500 Manual)
// ============================================================================
struct QLinkConfig {
    int assignedPadIndex = 0;             // 0..47 (Bank*12 + Pad)
    QLinkTarget target   = QLinkTarget::Filter;
    int lowValue         = 0;             // 0..100 (or -120..+120 for Tune)
    int highValue        = 100;           // 0..100
    bool afterActive     = false;         // [AFTER] button latch/enable
    float currentSlider  = 0.5f;          // 0.0 (bottom) .. 1.0 (top)
};

// ============================================================================
// MPC500 Drum Program (Up to 24 Programs in Memory)
// ============================================================================
struct DrumProgram {
    std::string name = "Program01";
    int programChangeNumber = 0;          // 0..127 (0 = OFF)
    std::array<PadProgram, kPadsPerProgram> pads{};
    QLinkConfig qLink{};

    DrumProgram() {
        for (int i = 0; i < kPadsPerProgram; ++i) {
            pads[static_cast<size_t>(i)].midiNote = kBaseMidiNote + i;
        }
    }

    int findPadByMidiNote(int note) const {
        for (int i = 0; i < kPadsPerProgram; ++i) {
            if (pads[static_cast<size_t>(i)].midiNote == note) return i;
        }
        return -1;
    }

    void setupFactoryDefaultMapping() {
        name = "Kit01_BoomBap";
        // Bank A (0..11): Core Drums (Pads 1..12)
        // Map Factory Samples 0..11 directly to Bank A Pads 1..12!
        for (int i = 0; i < 12; ++i) {
            auto& p = pads[static_cast<size_t>(i)];
            p.layers[0].sampleIndex = i;
            p.layers[0].level = 100;
            p.layers[0].velLow = 0;
            p.layers[0].velHigh = 127;
        }
        // Authentic hi-hat choke group: Closed Hat (Pad 4 -> idx 3) & Open Hat (Pad 5 -> idx 4) in Mute Group 1!
        pads[3].muteGroup = 1;
        pads[4].muteGroup = 1;
        pads[3].voiceOverlap = VoiceOverlap::Mono;
        pads[4].voiceOverlap = VoiceOverlap::Mono;

        // Subtle Reverb send on Snare & Clap
        pads[1].fxBus = FxBusSend::Fx2;
        pads[1].fxSendLevel = 24;
        pads[2].fxBus = FxBusSend::Fx2;
        pads[2].fxSendLevel = 32;

        // Bank B (12..23): Chords, Basses, Brass, Percussion, FX
        for (int i = 0; i < 12; ++i) {
            auto& p = pads[static_cast<size_t>(12 + i)];
            p.layers[0].sampleIndex = 12 + i;
            p.layers[0].level = 100;
        }
        // Chords choke each other in Mute Group 2; Basses choke in Mute Group 3!
        for (int i = 12; i <= 14; ++i) {
            pads[static_cast<size_t>(i)].muteGroup = 2;
            pads[static_cast<size_t>(i)].fxBus = FxBusSend::Fx1;
            pads[static_cast<size_t>(i)].fxSendLevel = 28;
        }
        for (int i = 15; i <= 17; ++i) {
            pads[static_cast<size_t>(i)].muteGroup = 3;
            pads[static_cast<size_t>(i)].voiceOverlap = VoiceOverlap::Mono;
        }

        // Default Q-Link assigned to Pad 13 (CHORD_CM7) Filter Cutoff
        qLink.assignedPadIndex = 12;
        qLink.target = QLinkTarget::Filter;
        qLink.lowValue = 15;
        qLink.highValue = 100;
        qLink.currentSlider = 0.85f;
    }
};

} // namespace gs2xll
