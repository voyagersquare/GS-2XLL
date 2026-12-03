#pragma once

#include "MpcTypes.h"
#include "SampleMemory.h"
#include "ProgramModel.h"
#include "VoiceEngine.h"
#include "EffectsEngine.h"
#include "SequencerEngine.h"
#include "WasapiLoopbackCapture.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <string>

namespace gs2xll {

// ============================================================================
// Authentic Akai MPC500 2x16 Character LCD Hardware OS Controller
// Implements all 15+ hardware modes, MODE+PAD shortcuts, SHIFT combos,
// CURSOR navigation, DATA wheel editing, FULL LEVEL / 12 LEVELS / DO IT / CANCEL,
// Q-Link AFTER, TRACK MUTE, TIMING CORRECT, METRONOME, RECORD, TRIM, PROGRAM,
// EFFECT, SEQ EDIT, STEP EDIT, SONG, LOAD/SAVE, MIDI/SYNC, OTHER, STATUS!
// ============================================================================
class MpcOsController {
public:
    using MidiOutCallback      = std::function<void(int channel, int note, int velocity, bool isNoteOn)>;
    using FileDialogRequest    = std::function<void(bool isSave, int modeSubtype)>;
    using AudioSettingsRequest = std::function<void()>;

    MpcOsController(SampleMemory& sampleMem,
                    VoiceEngine& voiceEng,
                    EffectsEngine& fxEng,
                    SequencerEngine& seqEng);
    ~MpcOsController();

    void setMidiOutCallback(MidiOutCallback cb) { onMidiOut_ = std::move(cb); }
    void setFileDialogCallback(FileDialogRequest cb) { onFileDialog_ = std::move(cb); }
    void setAudioSettingsCallback(AudioSettingsRequest cb) { onAudioSettings_ = std::move(cb); }

    // Hardware Input Events
    void onPadPressed(int physicalPad0to11, int velocity);
    void onPadReleased(int physicalPad0to11);
    void onButtonPressed(HardwareButton btn);
    void onButtonReleased(HardwareButton btn);
    void onDataWheelTurned(int deltaSteps);
    void onQLinkSliderMoved(float norm0to1);
    void onMainVolumeChanged(float norm0to1);
    void onRecGainChanged(float norm0to1);
    void onIncomingMidiNote(int channel, int note, int velocity, bool isNoteOn);

    // Direct Keyboard/Shortcut Helpers (Enter=DO IT, Esc=CANCEL, Ctrl+Z=UNDO)
    void triggerDoIt();
    void triggerCancel();
    void triggerUndoRedo();

    // Drag & Drop / External File Loading & Saving (WAV, Bounce WAV, Akai .PGM, .SEQ/.MID, Project)
    bool loadWavToPad(const juce::File& file, int globalPadIndex);
    bool saveCurrentSampleWav(const juce::File& destFile);
    bool bounceCurrentSequenceToWav(const juce::File& destFile);
    bool loadPgmFile(const juce::File& pgmFile);
    bool savePgmFile(const juce::File& pgmFile);
    bool loadSequenceFile(const juce::File& seqFile);
    bool saveSequenceFile(const juce::File& seqFile);
    bool saveProjectJson(const juce::File& destFile) const;
    bool loadProjectJson(const juce::File& srcFile);

    // Pad Clearing & Permanent RAM Sample Deletion / Purge (remaps all 24 programs safely)
    void clearPadSamples(int globalPadIndex);
    void clearBankSamples(int bankIndex0to3);
    bool deleteSampleFromMemory(int sampleIndex);
    bool deletePadSampleFromMemory(int globalPadIndex);
    int  purgeUnusedSamplesFromMemory();

    // Program Management (24 Programs)
    DrumProgram& currentProgram();
    const DrumProgram& currentProgram() const;
    int getCurrentProgramIndex() const;
    DrumProgram& getProgram(int idx) { return programs_[static_cast<size_t>(std::clamp(idx, 0, kMaxPrograms - 1))]; }
    const DrumProgram& getProgram(int idx) const { return programs_[static_cast<size_t>(std::clamp(idx, 0, kMaxPrograms - 1))]; }

    // Continuous parameters for AudioProcessor
    float getMainVolumeLinear() const;
    float getRecGainLinear() const;
    float getMainVolumeNorm() const { return mainVolumeNorm_; }
    float getRecGainNorm() const    { return recGainNorm_.load(); }
    float getQLinkNorm() const      { return currentProgram().qLink.currentSlider; }

    // UI Snapshots
    LcdState buildLcdState() const;
    HardwareLedState buildLedState() const;
    OperatingMode getMode() const { return mode_; }
    int getActivePadBank() const  { return activeBank_; }
    int getSelectedPadGlobal() const { return selectedPadGlobal_; }
    void setSelectedPadGlobal(int padIdx) { selectedPadGlobal_ = std::clamp(padIdx, 0, kPadsPerProgram - 1); }

    // Clean blank startup & reset (zero presets, empty RAM, empty pads & sequences)
    void initializeCleanState();
    // Optional factory bank loader (used by verification tests only)
    void initializeFactoryDefaults();

    // Battery / AC simulation status
    PowerSourceMode getPowerMode() const { return powerMode_; }

private:
    void enterMode(OperatingMode newMode);
    void syncLoopbackCaptureState();
    void handleModePadShortcut(int physicalPad0to11);
    void handleDoIt();
    void handleCancel();
    void adjustField(int delta);
    int getNumFieldsInCurrentMode() const;
    void setStatusFlash(const std::string& l1, const std::string& l2, int frames = 45);
    static std::string padName(int globalPad);
    static std::string pad16(const std::string& s);

    SampleMemory& sampleMem_;
    VoiceEngine& voiceEng_;
    EffectsEngine& fxEng_;
    SequencerEngine& seqEng_;

    std::array<DrumProgram, kMaxPrograms> programs_{};

    OperatingMode mode_      = OperatingMode::MainSequence;
    OperatingMode prevMode_  = OperatingMode::MainSequence;
    int activeBank_          = 0;     // 0=A, 1=B, 2=C, 3=D
    int selectedPadGlobal_   = 0;     // 0..47 last struck pad
    int selectedSampleIdx_   = 0;     // Used in TRIM / SAVE
    int selectedLayerIdx_    = 0;     // 0..3 in PROGRAM mode
    int selectedSongStepIdx_ = 0;     // In SONG mode
    int selectedFxSlot_      = 0;     // 0=FX1, 1=FX2, 2=FX1->2, 3=M.EQ, 4=M.COMP

    // Sub-page & field cursor index per mode
    int fieldIdx_            = 0;

    // Hardware toggle & momentary states
    bool modePending_        = false; // Pressed [MODE], waiting for PAD 1..12
    bool shiftHeld_          = false;
    bool eraseHeld_          = false;
    bool noteRepeatHeld_     = false;
    bool numericMode_        = false;
    bool fullLevel_          = false;
    bool twelveLevelActive_  = false;
    TwelveLevelParam twelveParam_ = TwelveLevelParam::Tune;
    int twelveSourcePad_     = 0;

    // Hardware continuous controls
    float mainVolumeNorm_    = 0.80f;
    std::atomic<float> recGainNorm_{ 0.50f };
    float masterLevelDb_     = 0.0f;  // -12..+6 dB (OTHER mode)
    int padSensitivity_      = 10;    // 1..16 (OTHER mode)
    int padVelCurve_         = 1;     // 0=LIN, 1=EXP, 2=LOG, 3=FIX
    PowerSourceMode powerMode_ = PowerSourceMode::AcAdapter;

    // RECORD mode settings (defaults to native Windows 11 PC AUDIO loopback!)
    RecordInputMode recInputMode_ = RecordInputMode::PcLoopback;
    int recThresholdDb_           = -28; // -60..0 dB
    int recMaxSec_                = 10;  // 1..60 s
    int recCounter_               = 1;
    int pendingRecSampleIdx_      = -1;  // Sample in RAM awaiting KEEP / RETRY
    int keepAssignPad_            = -1;  // -1 = OFF (RAM only!), 0..47 = optional Pad A01..D12

    // TRIM mode edit action selection
    int trimActionIdx_            = 0; // 0=NORM, 1=REV, 2=DISCARD, 3=EXTRACT, 4=STRETCH-, 5=STRETCH+

    // SEQ EDIT mode action selection
    int seqEditAction_            = 0; // 0=QUANTIZE, 1=TRANS+, 2=TRANS-, 3=SHIFT+, 4=SHIFT-, 5=VEL+10, 6=INS BAR, 7=DEL BAR, 8=CLR TRK, 9=CPY SEQ
    int loadSaveAction_           = 0; // 0=WAV, 1=PGM, 2=SEQ/MID, 3=PROJ, 4=BOUNCE WAV
    int eraseScope_               = 0; // 0=TRK ALL, 1=SINGLE PAD, 2=ALL TRACKS (SEQ)

    // Numeric entry buffer
    std::string numericBuf_;

    // Visual flash message (e.g. "UNDO DONE!", "NORMALIZED!", "SAVED WAV")
    mutable int flashTicks_ = 0;
    std::string flashL1_;
    std::string flashL2_;

    // Pad trigger indicator decay (for LCD 1..12 bar)
    std::array<int, kNumPhysicalPads> padFlashTicks_{};

    MidiOutCallback onMidiOut_;
    FileDialogRequest onFileDialog_;
    AudioSettingsRequest onAudioSettings_;
    WasapiLoopbackCapture loopbackCapture_;
};

} // namespace gs2xll
