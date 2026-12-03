#include "MpcOsController.h"
#include "MpcFileFormat.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gs2xll {

MpcOsController::MpcOsController(SampleMemory& sampleMem,
                                 VoiceEngine& voiceEng,
                                 EffectsEngine& fxEng,
                                 SequencerEngine& seqEng)
    : sampleMem_(sampleMem), voiceEng_(voiceEng), fxEng_(fxEng), seqEng_(seqEng) {

    initializeCleanState();

    // Wire Sequencer playback callbacks directly into VoiceEngine & MIDI Out!
    seqEng_.setCallbacks(
        [this](int /*trackIdx*/, int progIdx, int padIdx, int midiNote, int vel, int midiCh, bool isDrum) {
            if (isDrum) {
                const auto& prog = getProgram(progIdx);
                voiceEng_.triggerPad(prog, progIdx, padIdx, vel, false, false, TwelveLevelParam::Tune, -1);
                if ((padIdx / 12) == activeBank_) {
                    padFlashTicks_[static_cast<size_t>(padIdx % 12)] = 8;
                }
            }
            if (onMidiOut_) {
                onMidiOut_(midiCh, midiNote, vel, true);
            }
        },
        [this](int /*trackIdx*/, int progIdx, int padIdx, int midiNote, int midiCh, bool isDrum) {
            if (isDrum) {
                voiceEng_.releasePad(progIdx, padIdx);
            }
            if (onMidiOut_) {
                onMidiOut_(midiCh, midiNote, 0, false);
            }
        });
}

void MpcOsController::initializeCleanState() {
    voiceEng_.resetAllVoices();
    sampleMem_.clearAll();
    for (int i = 0; i < kMaxPrograms; ++i) {
        programs_[static_cast<size_t>(i)] = DrumProgram();
        char buf[20];
        std::snprintf(buf, sizeof(buf), "Program%02d", i + 1);
        programs_[static_cast<size_t>(i)].name = buf;
    }
    seqEng_.resetAllClean();
    fxEng_.fx1 = FxSlotParams();
    fxEng_.fx2 = FxSlotParams();
    fxEng_.fx1ToFx2Send = 0;
    fxEng_.master = MasterFxParams();
    activeBank_ = 0;
    selectedPadGlobal_ = 0;
    selectedSampleIdx_ = 0;
    selectedLayerIdx_ = 0;
    pendingRecSampleIdx_ = -1;
    keepAssignPad_ = -1;
    mode_ = OperatingMode::MainSequence;
    fieldIdx_ = 0;
    fullLevel_ = false;
    twelveLevelActive_ = false;
    modePending_ = false;
    numericMode_ = false;
    eraseHeld_ = false;
    shiftHeld_ = false;
    noteRepeatHeld_ = false;
    seqEng_.setNoteRepeatHeld(false);
    syncLoopbackCaptureState();
}

void MpcOsController::initializeFactoryDefaults() {
    for (int i = 0; i < kMaxPrograms; ++i) {
        programs_[static_cast<size_t>(i)] = DrumProgram();
        char buf[20];
        std::snprintf(buf, sizeof(buf), "Program%02d", i + 1);
        programs_[static_cast<size_t>(i)].name = buf;
    }
    sampleMem_.buildFactoryFlashBank();
    programs_[0].setupFactoryDefaultMapping();
    programs_[1].setupFactoryTrapKit();
    programs_[2].setupFactoryHouseKit();
    programs_[3].setupFactoryLoFiKit();
    seqEng_.buildFactoryDemoSequence();
    activeBank_ = 0;
    selectedPadGlobal_ = 0;
    selectedSampleIdx_ = 0;
    mode_ = OperatingMode::MainSequence;
    fieldIdx_ = 0;
    fullLevel_ = false;
    twelveLevelActive_ = false;
    modePending_ = false;
    numericMode_ = false;
}

DrumProgram& MpcOsController::currentProgram() {
    int pIdx = getCurrentProgramIndex();
    return programs_[static_cast<size_t>(pIdx)];
}

const DrumProgram& MpcOsController::currentProgram() const {
    int pIdx = getCurrentProgramIndex();
    return programs_[static_cast<size_t>(pIdx)];
}

int MpcOsController::getCurrentProgramIndex() const {
    const auto& tr = seqEng_.currentSequence().tracks[static_cast<size_t>(seqEng_.getCurrentTrackIndex())];
    return std::clamp(tr.programIndex, 0, kMaxPrograms - 1);
}

float MpcOsController::getMainVolumeLinear() const {
    float db = masterLevelDb_;
    float masterScale = std::pow(10.0f, db / 20.0f);
    // Logarithmic volume taper on MAIN VOLUME knob
    return (mainVolumeNorm_ * mainVolumeNorm_) * 1.35f * masterScale;
}

MpcOsController::~MpcOsController() {
    loopbackCapture_.stop();
}

float MpcOsController::getRecGainLinear() const {
    const float g = recGainNorm_.load();
    return 0.1f + g * g * 3.6f; // 50% knob = 1.0x unity gain (clean PC audio capture), 100% = 3.7x (+11 dB)
}

std::string MpcOsController::padName(int globalPad) {
    globalPad = std::clamp(globalPad, 0, kPadsPerProgram - 1);
    char b = static_cast<char>('A' + (globalPad / 12));
    int num = (globalPad % 12) + 1;
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%c%02d", b, num);
    return buf;
}

std::string MpcOsController::pad16(const std::string& s) {
    if (s.size() >= 16) return s.substr(0, 16);
    return s + std::string(16 - s.size(), ' ');
}

void MpcOsController::setStatusFlash(const std::string& l1, const std::string& l2, int frames) {
    flashL1_ = pad16(l1);
    flashL2_ = pad16(l2);
    flashTicks_ = frames;
}

void MpcOsController::syncLoopbackCaptureState() {
    const bool needLoopback = (recInputMode_ == RecordInputMode::PcLoopback) &&
                              (mode_ == OperatingMode::Record || sampleMem_.isArmed() || sampleMem_.isRecording());
    if (needLoopback) {
        sampleMem_.setMonitorInputMode(RecordInputMode::PcLoopback);
        if (!loopbackCapture_.isRunning()) {
            loopbackCapture_.start([this](const float* l, const float* r, int n, double sr) {
                sampleMem_.processLoopbackAudio(l, r, n, getRecGainLinear(), sr);
            });
        }
    } else {
        if (loopbackCapture_.isRunning()) {
            loopbackCapture_.stop();
        }
        sampleMem_.setMonitorInputMode(recInputMode_);
    }
}

void MpcOsController::enterMode(OperatingMode newMode) {
    if (newMode != mode_) {
        prevMode_ = mode_;
        mode_ = newMode;
        fieldIdx_ = 0;
    }
    modePending_ = false;
    seqEng_.setSongPlaybackMode(mode_ == OperatingMode::Song);
    syncLoopbackCaptureState();
}

// ============================================================================
// Pad Press / Release (All Context-Sensitive MPC500 Hardware Behaviors!)
// ============================================================================
void MpcOsController::onPadPressed(int physicalPad0to11, int velocity) {
    physicalPad0to11 = std::clamp(physicalPad0to11, 0, kNumPhysicalPads - 1);
    const int globalPad = activeBank_ * 12 + physicalPad0to11;
    padFlashTicks_[static_cast<size_t>(physicalPad0to11)] = 10;

    // 1. MODE + PAD 1..12 jumps directly into the 12 yellow front-panel Modes!
    if (modePending_) {
        handleModePadShortcut(physicalPad0to11);
        return;
    }

    // 2. NUMERIC entry mode (Pads 1..9 = '1'..'9', Pad 10 = '0', Pad 11 = '-/+')
    if (numericMode_) {
        if (physicalPad0to11 < 9) {
            numericBuf_.push_back(static_cast<char>('1' + physicalPad0to11));
        } else if (physicalPad0to11 == 9) {
            numericBuf_.push_back('0');
        } else if (physicalPad0to11 == 10) {
            if (!numericBuf_.empty() && numericBuf_[0] == '-') numericBuf_.erase(numericBuf_.begin());
            else numericBuf_.insert(numericBuf_.begin(), '-');
        } else if (physicalPad0to11 == 11) {
            // Confirm numeric value!
            if (!numericBuf_.empty()) {
                int val = std::atoi(numericBuf_.c_str());
                if (mode_ == OperatingMode::MainSequence && fieldIdx_ == 1) seqEng_.setTempo(val);
                else if (mode_ == OperatingMode::MainSequence && fieldIdx_ == 3) seqEng_.setCurrentSequenceIndex(val - 1);
                else if (mode_ == OperatingMode::MainTrack && fieldIdx_ == 3) seqEng_.setCurrentTrackIndex(val - 1);
            }
            numericBuf_.clear();
            numericMode_ = false;
        }
        return;
    }

    // 3. TRACK MUTE mode: Pads 1..12 directly toggle Mute for Tracks 1..12 in current Bank (A..D = 48 tracks!)
    if (mode_ == OperatingMode::TrackMute) {
        auto& tr = seqEng_.currentSequence().tracks[static_cast<size_t>(globalPad)];
        tr.muted = !tr.muted;
        return;
    }

    // 4. TRIM mode: ALWAYS cut previous playback before auditioning or triggering any pad so audio never stacks!
    if (mode_ == OperatingMode::Trim) {
        if (physicalPad0to11 == 8)  { voiceEng_.auditionSample(selectedSampleIdx_, AuditionMode::PlayAll);  return; }
        if (physicalPad0to11 == 9)  { voiceEng_.auditionSample(selectedSampleIdx_, AuditionMode::PlayLoop); return; }
        if (physicalPad0to11 == 10) { voiceEng_.auditionSample(selectedSampleIdx_, AuditionMode::PlayTo);   return; }
        if (physicalPad0to11 == 11) { voiceEng_.auditionSample(selectedSampleIdx_, AuditionMode::PlayFrom); return; }
        voiceEng_.chokeAllVoices();
    }

    // 4b. KEEP OR RETRY screen: pressing any pad picks optional Pad target & auditions the take!
    if (mode_ == OperatingMode::RecordKeep) {
        keepAssignPad_ = globalPad;
        if (pendingRecSampleIdx_ >= 0) {
            voiceEng_.auditionSample(pendingRecSampleIdx_, AuditionMode::PlayAll);
        }
        return;
    }

    // 5. ERASE screen pad selection (when stopped: hit any pad to erase ONLY that pad!)
    if (mode_ == OperatingMode::EraseScreen && !seqEng_.isPlaying()) {
        selectedPadGlobal_ = globalPad;
        eraseScope_ = 1; // Switch directly to SINGLE PAD erase
        return;
    }

    // 6. Real-time ERASE while playing (click ERASE to latch ON, then hold pad!)
    if (eraseHeld_ && seqEng_.isPlaying()) {
        seqEng_.erasePadInRealTime(globalPad, true);
        return;
    }

    // Apply Pad Sensitivity & Velocity Curve (OTHER mode)
    int effVel = std::clamp(velocity, 1, 127);
    if (!fullLevel_) {
        float v = effVel / 127.0f;
        float sensScale = 0.55f + (padSensitivity_ / 16.0f) * 0.90f;
        if (padVelCurve_ == 1)      v = std::pow(v, 0.78f); // EXP (snappy MPC feel)
        else if (padVelCurve_ == 2) v = std::pow(v, 1.35f); // LOG (soft)
        else if (padVelCurve_ == 3) v = 0.85f;              // FIX
        effVel = std::clamp(static_cast<int>(std::llround(v * sensScale * 127.0f)), 1, 127);
    } else {
        effVel = 127;
    }

    // Update last-selected pad (unless in 12 Levels mode where source pad stays locked!)
    if (!twelveLevelActive_) {
        selectedPadGlobal_ = globalPad;
        const auto& pad = currentProgram().pads[static_cast<size_t>(globalPad)];
        if (pad.layers[0].sampleIndex >= 0) {
            selectedSampleIdx_ = pad.layers[0].sampleIndex;
        }
    }

    const int progIdx = getCurrentProgramIndex();
    const auto& prog  = currentProgram();
    const int midiNote = prog.pads[static_cast<size_t>(globalPad)].midiNote;

    // Trigger 32-Voice Sampler Audio Engine
    if (seqEng_.localControl) {
        voiceEng_.triggerPad(prog, progIdx, globalPad, effVel,
                             fullLevel_, twelveLevelActive_, twelveParam_,
                             twelveSourcePad_, physicalPad0to11);
    }

    // Send Live MIDI Out
    if (onMidiOut_) {
        const auto& tr = seqEng_.currentSequence().tracks[static_cast<size_t>(seqEng_.getCurrentTrackIndex())];
        onMidiOut_(tr.midiChannel, midiNote, effVel, true);
    }

    // Register for Note Repeat while pad is held
    seqEng_.setPadHeldForRepeat(globalPad, midiNote, effVel, true);

    // Record into Sequencer if recording / overdubbing, or Step-Insert if in STEP EDIT mode!
    if (mode_ == OperatingMode::StepEdit && !seqEng_.isPlaying()) {
        int stepDur = std::max(8, timingCorrectTicks(seqEng_.timingCorrect.noteValue));
        seqEng_.stepInsertNote(globalPad, midiNote, effVel, stepDur);
        seqEng_.stepLocate(+1);
    } else if (seqEng_.isPlaying() && (seqEng_.isRecording() || seqEng_.isOverdubbing())) {
        int recPad = twelveLevelActive_ ? twelveSourcePad_ : globalPad;
        seqEng_.recordPadHit(recPad, midiNote, effVel);
    }
}

void MpcOsController::onPadReleased(int physicalPad0to11) {
    physicalPad0to11 = std::clamp(physicalPad0to11, 0, kNumPhysicalPads - 1);
    const int globalPad = activeBank_ * 12 + physicalPad0to11;
    seqEng_.erasePadInRealTime(globalPad, false);
    seqEng_.setPadHeldForRepeat(globalPad, kBaseMidiNote + globalPad, 0, false);

    const int progIdx = getCurrentProgramIndex();
    const auto& prog = currentProgram();
    voiceEng_.releasePad(progIdx, twelveLevelActive_ ? twelveSourcePad_ : globalPad);

    if (onMidiOut_) {
        const auto& tr = seqEng_.currentSequence().tracks[static_cast<size_t>(seqEng_.getCurrentTrackIndex())];
        onMidiOut_(tr.midiChannel, prog.pads[static_cast<size_t>(globalPad)].midiNote, 0, false);
    }
}

void MpcOsController::handleModePadShortcut(int physicalPad0to11) {
    modePending_ = false;
    flashTicks_ = 0;
    switch (physicalPad0to11) {
        case 0:  enterMode(OperatingMode::Slider);   break; // PAD 1: SLIDER
        case 1:  enterMode(OperatingMode::Load);     break; // PAD 2: LOAD
        case 2:  enterMode(OperatingMode::Save);     break; // PAD 3: SAVE
        case 3:  enterMode(OperatingMode::Record);   break; // PAD 4: RECORD
        case 4:  enterMode(OperatingMode::Trim);     break; // PAD 5: TRIM
        case 5:  enterMode(OperatingMode::Program);  break; // PAD 6: PROGRAM
        case 6:  enterMode(OperatingMode::MidiSync); break; // PAD 7: MIDI/SYNC
        case 7:  enterMode(OperatingMode::Other);    break; // PAD 8: OTHER
        case 8:  enterMode(OperatingMode::Effect);   break; // PAD 9: EFFECT
        case 9:  enterMode(OperatingMode::SeqEdit);  break; // PAD 10: SEQ EDIT
        case 10: enterMode(OperatingMode::StepEdit); break; // PAD 11: STEP EDIT
        case 11: enterMode(OperatingMode::Song);     break; // PAD 12: SONG
        default: break;
    }
}

// ============================================================================
// Front-Panel Hardware Button Handler (Every Single Button on MPC500!)
// ============================================================================
void MpcOsController::onButtonPressed(HardwareButton btn) {
    switch (btn) {
        case HardwareButton::Shift:
            shiftHeld_ = !shiftHeld_;
            break;

        case HardwareButton::Mode:
            modePending_ = !modePending_;
            break;

        case HardwareButton::BankA: activeBank_ = 0; break;
        case HardwareButton::BankB: activeBank_ = 1; break;
        case HardwareButton::BankC: activeBank_ = 2; break;
        case HardwareButton::BankD: activeBank_ = 3; break;

        case HardwareButton::QAfter: {
            auto& ql = currentProgram().qLink;
            ql.afterActive = !ql.afterActive;
            setStatusFlash("Q-LINK AFTER", ql.afterActive ? "ENABLED (LIVE)" : "OFF", 30);
            break;
        }

        case HardwareButton::FullLevel:
            // Also acts as [CANCEL] inside dialog/action modes or exits live ERASE!
            if (eraseHeld_ && seqEng_.isPlaying()) {
                eraseHeld_ = false;
                seqEng_.clearAllRealTimeErasePads();
                setStatusFlash("REAL-TIME ERASE", "OFF", 20);
            } else if (mode_ == OperatingMode::Record || mode_ == OperatingMode::RecordKeep ||
                       mode_ == OperatingMode::Trim ||
                       mode_ == OperatingMode::Load || mode_ == OperatingMode::Save ||
                       mode_ == OperatingMode::SeqEdit || mode_ == OperatingMode::EraseScreen ||
                       mode_ == OperatingMode::TwelveLevelsSetup) {
                handleCancel();
            } else {
                fullLevel_ = !fullLevel_;
            }
            break;

        case HardwareButton::TwelveLevels:
            // Also acts as [DO IT] inside action modes!
            if (mode_ == OperatingMode::Record || mode_ == OperatingMode::RecordKeep ||
                mode_ == OperatingMode::Trim ||
                mode_ == OperatingMode::Load || mode_ == OperatingMode::Save ||
                mode_ == OperatingMode::SeqEdit || mode_ == OperatingMode::EraseScreen ||
                mode_ == OperatingMode::Other || mode_ == OperatingMode::Song) {
                handleDoIt();
            } else if (mode_ == OperatingMode::TwelveLevelsSetup) {
                twelveLevelActive_ = true;
                enterMode(prevMode_);
            } else if (twelveLevelActive_) {
                twelveLevelActive_ = false;
            } else {
                twelveSourcePad_ = selectedPadGlobal_;
                twelveLevelActive_ = true;
                enterMode(OperatingMode::TwelveLevelsSetup);
            }
            break;

        case HardwareButton::TapTempo: {
            double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
            double bpm = seqEng_.tapTempo(nowSec);
            char buf[24];
            std::snprintf(buf, sizeof(buf), "BPM: %5.1f", bpm);
            setStatusFlash("TAP TEMPO", buf, 28);
            break;
        }

        case HardwareButton::NoteRepeat:
            noteRepeatHeld_ = !noteRepeatHeld_;
            seqEng_.setNoteRepeatHeld(noteRepeatHeld_);
            setStatusFlash("NOTE REPEAT", noteRepeatHeld_ ? "ON (HOLD PAD)" : "OFF", 22);
            break;

        case HardwareButton::TrackMute:
            enterMode(mode_ == OperatingMode::TrackMute ? OperatingMode::MainSequence : OperatingMode::TrackMute);
            break;

        case HardwareButton::Status:
            enterMode(mode_ == OperatingMode::Status ? OperatingMode::MainSequence : OperatingMode::Status);
            break;

        case HardwareButton::TimingCorrect:
            enterMode(mode_ == OperatingMode::TimingCorrect ? OperatingMode::MainSequence : OperatingMode::TimingCorrect);
            break;

        case HardwareButton::Metronome:
            enterMode(mode_ == OperatingMode::Metronome ? OperatingMode::MainSequence : OperatingMode::Metronome);
            break;

        case HardwareButton::Numeric:
            numericMode_ = !numericMode_;
            numericBuf_.clear();
            break;

        case HardwareButton::Sequence:
            enterMode(OperatingMode::MainSequence);
            break;

        case HardwareButton::Track:
            enterMode(OperatingMode::MainTrack);
            break;

        case HardwareButton::Params:
            enterMode(mode_ == OperatingMode::Params ? prevMode_ : OperatingMode::Params);
            break;

        case HardwareButton::EraseUndo:
            if (shiftHeld_) {
                shiftHeld_ = false;
                triggerUndoRedo();
            } else if (seqEng_.isPlaying()) {
                // Toggle real-time ERASE latch (works with single mouse cursor + pads!)
                eraseHeld_ = !eraseHeld_;
                if (!eraseHeld_) {
                    seqEng_.clearAllRealTimeErasePads();
                    setStatusFlash("REAL-TIME ERASE", "OFF", 20);
                } else {
                    setStatusFlash("REAL-TIME ERASE", "HOLD PAD TO DEL", 30);
                }
            } else {
                if (mode_ == OperatingMode::StepEdit) {
                    if (seqEng_.stepDeleteEventAtCursor()) setStatusFlash("STEP EDIT", "EVENT DELETED", 25);
                    else setStatusFlash("STEP EDIT", "NO EVENT HERE", 25);
                } else if (mode_ == OperatingMode::EraseScreen) {
                    enterMode(OperatingMode::MainSequence);
                } else {
                    eraseScope_ = 0;
                    enterMode(OperatingMode::EraseScreen);
                }
            }
            break;

        case HardwareButton::LocateLeft:
            if (shiftHeld_) { shiftHeld_ = false; seqEng_.eventLocate(-1); }
            else seqEng_.stepLocate(-1);
            break;

        case HardwareButton::LocateRight:
            if (shiftHeld_) { shiftHeld_ = false; seqEng_.eventLocate(+1); }
            else seqEng_.stepLocate(+1);
            break;

        case HardwareButton::PlayStart:
            if (mode_ == OperatingMode::RecordKeep && pendingRecSampleIdx_ >= 0) {
                voiceEng_.auditionSample(pendingRecSampleIdx_, AuditionMode::PlayAll);
            } else {
                seqEng_.play(true);
            }
            break;

        case HardwareButton::Play:
            if (mode_ == OperatingMode::RecordKeep && pendingRecSampleIdx_ >= 0) {
                voiceEng_.auditionSample(pendingRecSampleIdx_, AuditionMode::PlayAll);
            } else {
                seqEng_.play(false);
            }
            break;

        case HardwareButton::Stop:
            eraseHeld_ = false;
            seqEng_.clearAllRealTimeErasePads();
            if (sampleMem_.isRecording() || sampleMem_.isArmed() ||
                (mode_ == OperatingMode::Record && sampleMem_.getRecordedSeconds() > 0.02f)) {
                handleDoIt(); // Stop & commit audio recording!
            } else {
                seqEng_.stop();
                voiceEng_.resetAllVoices();
            }
            break;

        case HardwareButton::Rec:
            if (mode_ == OperatingMode::Record) {
                handleDoIt();
            } else {
                seqEng_.toggleRecArm();
            }
            break;

        case HardwareButton::Overdub:
            seqEng_.toggleOverdubArm();
            break;

        case HardwareButton::CursorLeft:
        case HardwareButton::CursorUp: {
            int n = std::max(1, getNumFieldsInCurrentMode());
            fieldIdx_ = (fieldIdx_ - 1 + n) % n;
            break;
        }

        case HardwareButton::CursorRight:
        case HardwareButton::CursorDown: {
            int n = std::max(1, getNumFieldsInCurrentMode());
            fieldIdx_ = (fieldIdx_ + 1) % n;
            break;
        }

        default:
            break;
    }
}

void MpcOsController::onButtonReleased(HardwareButton /*btn*/) {
    // Shift, Erase (while playing), and Note Repeat latch cleanly on click so
    // desktop single-mouse users can trigger SHIFT+UNDO, ERASE+PAD, and NOTE REPEAT+PAD.
}

void MpcOsController::triggerDoIt() {
    if (mode_ == OperatingMode::Record || mode_ == OperatingMode::RecordKeep ||
        mode_ == OperatingMode::Trim ||
        mode_ == OperatingMode::Load || mode_ == OperatingMode::Save ||
        mode_ == OperatingMode::SeqEdit || mode_ == OperatingMode::EraseScreen ||
        mode_ == OperatingMode::Other || mode_ == OperatingMode::Song) {
        handleDoIt();
    } else if (mode_ == OperatingMode::TwelveLevelsSetup) {
        twelveLevelActive_ = true;
        enterMode(prevMode_);
    }
}

void MpcOsController::triggerCancel() {
    if (eraseHeld_) {
        eraseHeld_ = false;
        seqEng_.clearAllRealTimeErasePads();
        setStatusFlash("REAL-TIME ERASE", "OFF", 20);
        return;
    }
    if (mode_ != OperatingMode::MainSequence) {
        handleCancel();
    }
}

void MpcOsController::triggerUndoRedo() {
    if (seqEng_.undoOrRedo()) setStatusFlash("UNDO / REDO", "SEQUENCE RESTORD", 35);
    else setStatusFlash("UNDO / REDO", "NOTHING TO UNDO", 30);
}

void MpcOsController::onDataWheelTurned(int deltaSteps) {
    if (deltaSteps == 0) return;
    int mult = shiftHeld_ ? 10 : 1;
    adjustField(deltaSteps * mult);
}

void MpcOsController::onQLinkSliderMoved(float norm0to1) {
    auto& prog = currentProgram();
    prog.qLink.currentSlider = std::clamp(norm0to1, 0.0f, 1.0f);
    voiceEng_.updateQLinkLive(prog, getCurrentProgramIndex());
}

void MpcOsController::onMainVolumeChanged(float norm0to1) {
    mainVolumeNorm_ = std::clamp(norm0to1, 0.0f, 1.0f);
}

void MpcOsController::onRecGainChanged(float norm0to1) {
    recGainNorm_.store(std::clamp(norm0to1, 0.0f, 1.0f));
}

void MpcOsController::onIncomingMidiNote(int channel, int note, int velocity, bool isNoteOn) {
    if (seqEng_.midiInChannel != 0 && channel != seqEng_.midiInChannel) return;
    const int progIdx = getCurrentProgramIndex();
    const auto& prog = currentProgram();
    int padIdx = prog.findPadByMidiNote(note);
    if (padIdx < 0) return;

    if (isNoteOn && velocity > 0) {
        voiceEng_.triggerPad(prog, progIdx, padIdx, velocity, fullLevel_, false, TwelveLevelParam::Tune, -1);
        if ((padIdx / 12) == activeBank_) padFlashTicks_[static_cast<size_t>(padIdx % 12)] = 8;
        if (seqEng_.isPlaying() && (seqEng_.isRecording() || seqEng_.isOverdubbing())) {
            seqEng_.recordPadHit(padIdx, note, velocity);
        }
    } else {
        voiceEng_.releasePad(progIdx, padIdx);
    }
}

// ============================================================================
// DO IT / CANCEL Action Execution (Authentic MPC500 Hardware Confirm Flow)
// ============================================================================
void MpcOsController::handleCancel() {
    if (mode_ == OperatingMode::RecordKeep) {
        if (pendingRecSampleIdx_ >= 0) {
            deleteSampleFromMemory(pendingRecSampleIdx_);
            pendingRecSampleIdx_ = -1;
        }
        keepAssignPad_ = -1;
        setStatusFlash("RETRY RECORD", "TAKE DISCARDED", 30);
        enterMode(OperatingMode::Record);
        return;
    } else if (mode_ == OperatingMode::Record) {
        sampleMem_.cancelRecording();
        setStatusFlash("RECORD CANCELED", "RETURN TO MAIN", 25);
    } else if (mode_ == OperatingMode::TwelveLevelsSetup) {
        twelveLevelActive_ = false;
    }
    enterMode(OperatingMode::MainSequence);
}

void MpcOsController::handleDoIt() {
    switch (mode_) {
        case OperatingMode::Record: {
            if (sampleMem_.isRecording() || sampleMem_.getRecordedSeconds() > 0.02f) {
                char nm[20];
                std::snprintf(nm, sizeof(nm), "REC_%03d", recCounter_++);
                int newIdx = -1;
                sampleMem_.stopRecordingAndCommit(nm, newIdx);
                if (newIdx >= 0) {
                    // Authentic MPC500: sample is saved in RAM first (Pad:OFF by default),
                    // then user confirms KEEP (with optional pad assign) or CANCEL (RETRY)!
                    pendingRecSampleIdx_ = newIdx;
                    selectedSampleIdx_   = newIdx;
                    keepAssignPad_       = -1; // OFF = RAM only (never overwrites existing pads!)
                    flashTicks_          = 0;  // Show KEEP / RETRY screen immediately
                    enterMode(OperatingMode::RecordKeep);
                } else {
                    setStatusFlash("RECORD EMPTY", "CHECK INPUT", 35);
                }
            } else if (!sampleMem_.isArmed()) {
                sampleMem_.armRecording(recInputMode_, static_cast<float>(recThresholdDb_), static_cast<float>(recMaxSec_));
                syncLoopbackCaptureState();
                if (recInputMode_ == RecordInputMode::MainOutResample) {
                    sampleMem_.startRecordingNow();
                    if (!seqEng_.isPlaying()) seqEng_.play(true);
                }
                setStatusFlash("SAMPLING ARMED!",
                               (recInputMode_ == RecordInputMode::PcLoopback) ? "PLAY PC AUDIO!" : "PLAY OR DO IT",
                               30);
            } else {
                sampleMem_.startRecordingNow();
            }
            break;
        }

        case OperatingMode::RecordKeep: {
            if (pendingRecSampleIdx_ >= 0) {
                auto smp = sampleMem_.getSample(pendingRecSampleIdx_);
                std::string nm = smp ? smp->name : "SAMPLE";
                selectedSampleIdx_ = pendingRecSampleIdx_;
                if (keepAssignPad_ >= 0 && keepAssignPad_ < kPadsPerProgram) {
                    currentProgram().pads[static_cast<size_t>(keepAssignPad_)].layers[0].sampleIndex = pendingRecSampleIdx_;
                    selectedPadGlobal_ = keepAssignPad_;
                    setStatusFlash("KEPT IN RAM!", nm + "->" + padName(keepAssignPad_), 45);
                } else {
                    setStatusFlash("KEPT IN RAM!", nm + " (RAM)", 45);
                }
                pendingRecSampleIdx_ = -1;
                keepAssignPad_       = -1;
                enterMode(OperatingMode::Trim);
            } else {
                enterMode(OperatingMode::MainSequence);
            }
            break;
        }

        case OperatingMode::Trim: {
            bool ok = false;
            std::string msg = "DONE";
            if (trimActionIdx_ == 0)      { ok = sampleMem_.trimNormalize(selectedSampleIdx_); msg = "NORMALIZED!"; }
            else if (trimActionIdx_ == 1) { ok = sampleMem_.trimReverse(selectedSampleIdx_);   msg = "REVERSED!"; }
            else if (trimActionIdx_ == 2) { ok = sampleMem_.trimDiscard(selectedSampleIdx_);   msg = "DISCARDED!"; }
            else if (trimActionIdx_ == 3) {
                auto s = sampleMem_.getSample(selectedSampleIdx_);
                std::string nm = (s ? s->name.substr(0, 10) : "SMP") + "_EX";
                int idx = sampleMem_.trimExtract(selectedSampleIdx_, nm);
                ok = (idx >= 0);
                if (ok) selectedSampleIdx_ = idx;
                msg = "EXTRACTED!";
            }
            else if (trimActionIdx_ == 4) { ok = sampleMem_.trimTimeStretch(selectedSampleIdx_, 0.90); msg = "STRETCH 90%!"; }
            else if (trimActionIdx_ == 5) { ok = sampleMem_.trimTimeStretch(selectedSampleIdx_, 1.12); msg = "STRETCH 112%!"; }
            else if (trimActionIdx_ == 6) { deleteSampleFromMemory(selectedSampleIdx_); break; }
            else if (trimActionIdx_ == 7) { purgeUnusedSamplesFromMemory(); break; }
            setStatusFlash("TRIM EDIT", ok ? msg : "FAILED", 35);
            break;
        }

        case OperatingMode::SeqEdit: {
            switch (seqEditAction_) {
                case 0: seqEng_.seqEditApplyTimingCorrect(); setStatusFlash("SEQ EDIT", "QUANTIZED!", 35); break;
                case 1: seqEng_.seqEditTranspose(+1);        setStatusFlash("SEQ EDIT", "TRANSPOSED +1", 35); break;
                case 2: seqEng_.seqEditTranspose(-1);        setStatusFlash("SEQ EDIT", "TRANSPOSED -1", 35); break;
                case 3: seqEng_.seqEditShiftTiming(+6);      setStatusFlash("SEQ EDIT", "SHIFTED +6 TK", 35); break;
                case 4: seqEng_.seqEditShiftTiming(-6);      setStatusFlash("SEQ EDIT", "SHIFTED -6 TK", 35); break;
                case 5: seqEng_.seqEditVelocityScale(+10);   setStatusFlash("SEQ EDIT", "VELOCITY +10", 35); break;
                case 6: seqEng_.seqEditInsertBars(0, 1);     setStatusFlash("SEQ EDIT", "INSERTED 1 BAR", 35); break;
                case 7: seqEng_.seqEditDeleteBars(0, 1);     setStatusFlash("SEQ EDIT", "DELETED 1 BAR", 35); break;
                case 8: seqEng_.seqEditClearTrack(seqEng_.getCurrentTrackIndex()); setStatusFlash("SEQ EDIT", "TRACK CLEARED", 35); break;
                case 9: {
                    int nextSq = (seqEng_.getCurrentSequenceIndex() + 1) % kMaxSequences;
                    seqEng_.seqEditCopySequence(seqEng_.getCurrentSequenceIndex(), nextSq);
                    setStatusFlash("SEQ COPIED", "TO SEQ " + std::to_string(nextSq + 1), 35);
                    break;
                }
                default: break;
            }
            break;
        }

        case OperatingMode::EraseScreen: {
            int erased = 0;
            std::string desc;
            if (eraseScope_ == 0) {
                erased = seqEng_.seqEditEraseTrack(seqEng_.getCurrentTrackIndex());
                desc = "TRK " + std::to_string(seqEng_.getCurrentTrackIndex() + 1) + ": -" + std::to_string(erased);
            } else if (eraseScope_ == 1) {
                erased = seqEng_.seqEditErasePadOnTrack(seqEng_.getCurrentTrackIndex(), selectedPadGlobal_);
                desc = padName(selectedPadGlobal_) + ": -" + std::to_string(erased) + " HITS";
            } else {
                erased = seqEng_.seqEditEraseAllTracks();
                desc = "ALL SEQ: -" + std::to_string(erased);
            }
            setStatusFlash(erased > 0 ? "ERASE COMPLETE" : "ERASE: 0 HITS", desc, 40);
            enterMode(OperatingMode::MainSequence);
            break;
        }

        case OperatingMode::Song: {
            auto& sg = seqEng_.currentSong();
            if (fieldIdx_ == 3) {
                seqEng_.songAddStep(seqEng_.getCurrentSongIndex(), seqEng_.getCurrentSequenceIndex(), 2);
                selectedSongStepIdx_ = std::max(0, static_cast<int>(sg.steps.size()) - 1);
                setStatusFlash("SONG MODE", "STEP ADDED", 28);
            } else if (fieldIdx_ == 4) {
                int dst = (seqEng_.getCurrentSequenceIndex() + 1) % kMaxSequences;
                if (seqEng_.convertSongToSequence(seqEng_.getCurrentSongIndex(), dst)) {
                    setStatusFlash("SONG->SEQ OK", "SAVED TO SQ:" + std::to_string(dst + 1), 40);
                }
            }
            break;
        }

        case OperatingMode::Load:
            if (onFileDialog_) onFileDialog_(false, loadSaveAction_);
            break;

        case OperatingMode::Save:
            if (onFileDialog_) onFileDialog_(true, loadSaveAction_);
            break;

        case OperatingMode::Other:
            if (fieldIdx_ == 4) {
                if (onAudioSettings_) {
                    onAudioSettings_();
                    setStatusFlash("AUDIO / ASIO", "SETTINGS OPENED", 35);
                } else {
                    setStatusFlash("AUDIO / ASIO", "HOST CONTROLLED", 35);
                }
            } else if (fieldIdx_ == 6) {
                initializeCleanState();
                setStatusFlash("INIT COMPLETE", "MEMORY CLEARED!", 45);
            }
            break;

        default:
            break;
    }
}

// ============================================================================
// Context-Sensitive Field Count & Data Wheel Parameter Editing
// ============================================================================
int MpcOsController::getNumFieldsInCurrentMode() const {
    switch (mode_) {
        case OperatingMode::MainSequence:      return 4; // Bar, Tempo, Bank, Seq#
        case OperatingMode::MainTrack:         return 4; // Bar, Tempo, Bank, Track#
        case OperatingMode::Params:            return 5; // Bars, TS, Loop, TrkType, Prog/MidiCh
        case OperatingMode::Slider:            return 5; // Pad, Target, Low, High, After
        case OperatingMode::Load:              return 2; // Type (WAV/PGM/SEQ/PROJ), Target Pad
        case OperatingMode::Save:              return 2; // Type (WAV/BOUNCE/PGM/SEQ/PROJ), Item
        case OperatingMode::Record:            return 4; // InputMode, Thresh, MaxSec, RecGain
        case OperatingMode::Trim:              return 6; // Sample, Start, End, Loop, LoopOn, EditAction
        case OperatingMode::Program:           return 18;// Pad,Layer,Smp,Lvl,Pan,Tune,Cut,Res,Atk,Dec,DecMode,PlayMode,Overlap,MuteGrp,FxSend,VelLvl,VelFlt,VelLo
        case OperatingMode::MidiSync:          return 4; // SyncMode, MidiInCh, MidiOutCh, LocalCtrl
        case OperatingMode::Other:             return 7; // RAM, PadSens, VelCurve, MasterTrim, Audio/ASIO, Power, FactoryInit
        case OperatingMode::Effect:            return 7; // Slot(FX1/FX2/1->2/MEQ/MCMP), Type/On, P1, P2, P3, P4, Mix/Sync
        case OperatingMode::SeqEdit:           return 1; // Action selector
        case OperatingMode::StepEdit:          return 4; // Tick/Step, Note, Vel, Dur
        case OperatingMode::Song:              return 5; // Song#, Step#, Seq#, Repeats/Add, ConvertToSeq
        case OperatingMode::TimingCorrect:     return 3; // NoteVal, Swing%, Shift
        case OperatingMode::Metronome:         return 4; // CountIn, InPlay, InRec, Rate
        case OperatingMode::TwelveLevelsSetup: return 2; // SourcePad, Param(TUNE/LEVEL)
        default:                               return 1;
    }
}

void MpcOsController::adjustField(int delta) {
    auto& seq  = seqEng_.currentSequence();
    auto& tr   = seq.tracks[static_cast<size_t>(seqEng_.getCurrentTrackIndex())];
    auto& prog = currentProgram();
    auto& pad  = prog.pads[static_cast<size_t>(selectedPadGlobal_)];

    switch (mode_) {
        case OperatingMode::MainSequence:
            if (fieldIdx_ == 0) seqEng_.barLocate(delta > 0 ? 1 : -1);
            else if (fieldIdx_ == 1) seqEng_.setTempo(seqEng_.getTempo() + delta * 0.5);
            else if (fieldIdx_ == 2) activeBank_ = std::clamp(activeBank_ + (delta > 0 ? 1 : -1), 0, 3);
            else if (fieldIdx_ == 3) seqEng_.setCurrentSequenceIndex(seqEng_.getCurrentSequenceIndex() + (delta > 0 ? 1 : -1));
            break;

        case OperatingMode::MainTrack:
            if (fieldIdx_ == 0) seqEng_.barLocate(delta > 0 ? 1 : -1);
            else if (fieldIdx_ == 1) seqEng_.setTempo(seqEng_.getTempo() + delta * 0.5);
            else if (fieldIdx_ == 2) activeBank_ = std::clamp(activeBank_ + (delta > 0 ? 1 : -1), 0, 3);
            else if (fieldIdx_ == 3) seqEng_.setCurrentTrackIndex(seqEng_.getCurrentTrackIndex() + (delta > 0 ? 1 : -1));
            break;

        case OperatingMode::Params:
            if (fieldIdx_ == 0) seq.numBars = std::clamp(seq.numBars + delta, 1, 999);
            else if (fieldIdx_ == 1) seq.tsNum = std::clamp(seq.tsNum + (delta > 0 ? 1 : -1), 2, 12);
            else if (fieldIdx_ == 2) seq.loopEnabled = !seq.loopEnabled;
            else if (fieldIdx_ == 3) tr.type = (tr.type == TrackType::Drum) ? TrackType::Midi : TrackType::Drum;
            else if (fieldIdx_ == 4) {
                if (tr.type == TrackType::Drum) tr.programIndex = std::clamp(tr.programIndex + (delta > 0 ? 1 : -1), 0, kMaxPrograms - 1);
                else tr.midiChannel = std::clamp(tr.midiChannel + (delta > 0 ? 1 : -1), 1, 16);
            }
            break;

        case OperatingMode::Slider:
            if (fieldIdx_ == 0) prog.qLink.assignedPadIndex = std::clamp(prog.qLink.assignedPadIndex + (delta > 0 ? 1 : -1), 0, kPadsPerProgram - 1);
            else if (fieldIdx_ == 1) prog.qLink.target = static_cast<QLinkTarget>((static_cast<int>(prog.qLink.target) + (delta > 0 ? 1 : 2)) % 3);
            else if (fieldIdx_ == 2) prog.qLink.lowValue = std::clamp(prog.qLink.lowValue + delta, 0, 100);
            else if (fieldIdx_ == 3) prog.qLink.highValue = std::clamp(prog.qLink.highValue + delta, 0, 100);
            else if (fieldIdx_ == 4) prog.qLink.afterActive = !prog.qLink.afterActive;
            break;

        case OperatingMode::Load:
            if (fieldIdx_ == 0) loadSaveAction_ = (loadSaveAction_ + (delta > 0 ? 1 : 3)) % 4;
            else if (fieldIdx_ == 1) selectedPadGlobal_ = std::clamp(selectedPadGlobal_ + (delta > 0 ? 1 : -1), 0, kPadsPerProgram - 1);
            break;

        case OperatingMode::Save:
            if (fieldIdx_ == 0) loadSaveAction_ = (loadSaveAction_ + (delta > 0 ? 1 : 4)) % 5;
            else if (fieldIdx_ == 1) selectedSampleIdx_ = std::clamp(selectedSampleIdx_ + (delta > 0 ? 1 : -1), 0, std::max(0, sampleMem_.getNumSamples() - 1));
            break;

        case OperatingMode::Record:
            if (fieldIdx_ == 0) {
                recInputMode_ = static_cast<RecordInputMode>((static_cast<int>(recInputMode_) + (delta > 0 ? 1 : 4)) % 5);
                syncLoopbackCaptureState();
            } else if (fieldIdx_ == 1) {
                recThresholdDb_ = std::clamp(recThresholdDb_ + delta, -60, 0);
            } else if (fieldIdx_ == 2) {
                recMaxSec_ = std::clamp(recMaxSec_ + delta, 1, 60);
            } else if (fieldIdx_ == 3) {
                recGainNorm_.store(std::clamp(recGainNorm_.load() + delta * 0.02f, 0.0f, 1.0f));
            }
            break;

        case OperatingMode::Trim: {
            int numS = sampleMem_.getNumSamples();
            if (numS <= 0) break;
            selectedSampleIdx_ = std::clamp(selectedSampleIdx_, 0, numS - 1);
            auto smp = sampleMem_.getSample(selectedSampleIdx_);
            if (!smp) break;
            int step = std::max(128, smp->lengthSamples() / 250);
            if (fieldIdx_ == 0) selectedSampleIdx_ = std::clamp(selectedSampleIdx_ + (delta > 0 ? 1 : -1), 0, numS - 1);
            else if (fieldIdx_ == 1) sampleMem_.setTrimPoints(selectedSampleIdx_, smp->startSample + delta * step, smp->endSample, smp->loopStart, smp->loopEnabled);
            else if (fieldIdx_ == 2) sampleMem_.setTrimPoints(selectedSampleIdx_, smp->startSample, smp->endSample + delta * step, smp->loopStart, smp->loopEnabled);
            else if (fieldIdx_ == 3) sampleMem_.setTrimPoints(selectedSampleIdx_, smp->startSample, smp->endSample, smp->loopStart + delta * step, smp->loopEnabled);
            else if (fieldIdx_ == 4) sampleMem_.setTrimPoints(selectedSampleIdx_, smp->startSample, smp->endSample, smp->loopStart, !smp->loopEnabled);
            else if (fieldIdx_ == 5) trimActionIdx_ = (trimActionIdx_ + (delta > 0 ? 1 : 7)) % 8;
            break;
        }

        case OperatingMode::Program: {
            auto& layer = pad.layers[static_cast<size_t>(selectedLayerIdx_)];
            int numS = sampleMem_.getNumSamples();
            switch (fieldIdx_) {
                case 0:  selectedPadGlobal_ = std::clamp(selectedPadGlobal_ + (delta > 0 ? 1 : -1), 0, kPadsPerProgram - 1); break;
                case 1:  selectedLayerIdx_  = std::clamp(selectedLayerIdx_ + (delta > 0 ? 1 : -1), 0, kLayersPerPad - 1); break;
                case 2:  layer.sampleIndex  = std::clamp(layer.sampleIndex + (delta > 0 ? 1 : -1), -1, numS - 1); break;
                case 3:  pad.level          = std::clamp(pad.level + delta, 0, 100); break;
                case 4:  pad.pan            = std::clamp(pad.pan + delta, -50, 50); break;
                case 5:  pad.tuneTenths     = std::clamp(pad.tuneTenths + delta * 5, -120, 120); break;
                case 6:  pad.filterCutoff   = std::clamp(pad.filterCutoff + delta * 2, 0, 100); break;
                case 7:  pad.filterReso     = std::clamp(pad.filterReso + delta * 2, 0, 100); break;
                case 8:  pad.attack         = std::clamp(pad.attack + delta * 2, 0, 100); break;
                case 9:  pad.decay          = std::clamp(pad.decay + delta * 2, 0, 100); break;
                case 10: pad.decayMode      = (pad.decayMode == DecayMode::End) ? DecayMode::Start : DecayMode::End; break;
                case 11: pad.playMode       = (pad.playMode == PlayMode::OneShot) ? PlayMode::NoteOn : PlayMode::OneShot; break;
                case 12: pad.voiceOverlap   = (pad.voiceOverlap == VoiceOverlap::Poly) ? VoiceOverlap::Mono : VoiceOverlap::Poly; break;
                case 13: pad.muteGroup      = std::clamp(pad.muteGroup + (delta > 0 ? 1 : -1), 0, 32); break;
                case 14:
                    if (shiftHeld_) pad.fxBus = static_cast<FxBusSend>((static_cast<int>(pad.fxBus) + 1) % 3);
                    else {
                        if (pad.fxBus == FxBusSend::Off && delta > 0) pad.fxBus = FxBusSend::Fx1;
                        pad.fxSendLevel = std::clamp(pad.fxSendLevel + delta * 2, 0, 100);
                    }
                    break;
                case 15: pad.velToLevel     = std::clamp(pad.velToLevel + delta * 2, 0, 100); break;
                case 16: pad.velToFilter    = std::clamp(pad.velToFilter + delta * 2, 0, 100); break;
                case 17: layer.velLow       = std::clamp(layer.velLow + delta * 2, 0, layer.velHigh); break;
                default: break;
            }
            break;
        }

        case OperatingMode::MidiSync:
            if (fieldIdx_ == 0) seqEng_.syncMode = static_cast<SyncMode>((static_cast<int>(seqEng_.syncMode) + (delta > 0 ? 1 : 3)) % 4);
            else if (fieldIdx_ == 1) seqEng_.midiInChannel = std::clamp(seqEng_.midiInChannel + (delta > 0 ? 1 : -1), 0, 16);
            else if (fieldIdx_ == 2) tr.midiChannel = std::clamp(tr.midiChannel + (delta > 0 ? 1 : -1), 1, 16);
            else if (fieldIdx_ == 3) seqEng_.localControl = !seqEng_.localControl;
            break;

        case OperatingMode::Other:
            if (fieldIdx_ == 0) sampleMem_.setExpandedRam128MB(!sampleMem_.isExpandedRam128MB());
            else if (fieldIdx_ == 1) padSensitivity_ = std::clamp(padSensitivity_ + (delta > 0 ? 1 : -1), 1, 16);
            else if (fieldIdx_ == 2) padVelCurve_ = (padVelCurve_ + (delta > 0 ? 1 : 3)) % 4;
            else if (fieldIdx_ == 3) masterLevelDb_ = std::clamp(masterLevelDb_ + static_cast<float>(delta), -12.0f, 6.0f);
            else if (fieldIdx_ == 5) powerMode_ = (powerMode_ == PowerSourceMode::AcAdapter) ? PowerSourceMode::Battery6AA : PowerSourceMode::AcAdapter;
            break;

        case OperatingMode::Effect: {
            if (fieldIdx_ == 0) {
                selectedFxSlot_ = (selectedFxSlot_ + (delta > 0 ? 1 : 4)) % 5;
            } else if (selectedFxSlot_ <= 1) {
                auto& slot = (selectedFxSlot_ == 0) ? fxEng_.fx1 : fxEng_.fx2;
                int numT = static_cast<int>(EffectType::Count);
                if (fieldIdx_ == 1) slot.type = static_cast<EffectType>((static_cast<int>(slot.type) + (delta > 0 ? 1 : numT - 1)) % numT);
                else if (fieldIdx_ == 2) slot.param1 = std::clamp(slot.param1 + delta * 2, 0, 100);
                else if (fieldIdx_ == 3) slot.param2 = std::clamp(slot.param2 + delta * 2, 0, 100);
                else if (fieldIdx_ == 4) slot.param3 = std::clamp(slot.param3 + delta * 2, 0, 100);
                else if (fieldIdx_ == 5) slot.mix    = std::clamp(slot.mix + delta * 2, 0, 100);
                else if (fieldIdx_ == 6) slot.tempoSync = !slot.tempoSync;
            } else if (selectedFxSlot_ == 2) {
                fxEng_.fx1ToFx2Send = std::clamp(fxEng_.fx1ToFx2Send + delta * 2, 0, 100);
            } else if (selectedFxSlot_ == 3) {
                if (fieldIdx_ == 1) fxEng_.master.eqEnabled = !fxEng_.master.eqEnabled;
                else if (fieldIdx_ == 2) fxEng_.master.eqLowGain   = std::clamp(fxEng_.master.eqLowGain + delta, -12, 12);
                else if (fieldIdx_ == 3) fxEng_.master.eqLoMidGain = std::clamp(fxEng_.master.eqLoMidGain + delta, -12, 12);
                else if (fieldIdx_ == 4) fxEng_.master.eqHiMidGain = std::clamp(fxEng_.master.eqHiMidGain + delta, -12, 12);
                else if (fieldIdx_ == 5) fxEng_.master.eqHighGain  = std::clamp(fxEng_.master.eqHighGain + delta, -12, 12);
            } else if (selectedFxSlot_ == 4) {
                if (fieldIdx_ == 1) fxEng_.master.compEnabled = !fxEng_.master.compEnabled;
                else if (fieldIdx_ == 2) fxEng_.master.compThresh  = std::clamp(fxEng_.master.compThresh + delta, -40, 0);
                else if (fieldIdx_ == 3) fxEng_.master.compRatio   = std::clamp(fxEng_.master.compRatio + (delta > 0 ? 1 : -1), 1, 20);
                else if (fieldIdx_ == 4) fxEng_.master.compMakeup  = std::clamp(fxEng_.master.compMakeup + delta, 0, 18);
            }
            break;
        }

        case OperatingMode::SeqEdit:
            seqEditAction_ = (seqEditAction_ + (delta > 0 ? 1 : 9)) % 10;
            break;

        case OperatingMode::StepEdit: {
            if (fieldIdx_ == 0) seqEng_.stepLocate(delta > 0 ? 1 : -1);
            else {
                int cur = seqEng_.getCurrentTick();
                for (auto& ev : tr.events) {
                    if (std::abs(ev.tick - cur) <= 4) {
                        if (fieldIdx_ == 1) { ev.note = std::clamp(ev.note + (delta > 0 ? 1 : -1), 35, 82); ev.padIndex = ev.note - 35; }
                        else if (fieldIdx_ == 2) ev.velocity = std::clamp(ev.velocity + delta * 2, 1, 127);
                        else if (fieldIdx_ == 3) ev.duration = std::clamp(ev.duration + delta * 4, 4, 384);
                        break;
                    }
                }
            }
            break;
        }

        case OperatingMode::Song: {
            auto& sg = seqEng_.currentSong();
            if (fieldIdx_ == 0) seqEng_.setCurrentSongIndex(seqEng_.getCurrentSongIndex() + (delta > 0 ? 1 : -1));
            else if (fieldIdx_ == 1 && !sg.steps.empty()) selectedSongStepIdx_ = std::clamp(selectedSongStepIdx_ + (delta > 0 ? 1 : -1), 0, static_cast<int>(sg.steps.size()) - 1);
            else if (fieldIdx_ == 2 && !sg.steps.empty()) {
                auto& st = sg.steps[static_cast<size_t>(std::clamp(selectedSongStepIdx_, 0, static_cast<int>(sg.steps.size()) - 1))];
                st.sequenceIndex = std::clamp(st.sequenceIndex + (delta > 0 ? 1 : -1), 0, kMaxSequences - 1);
            } else if (fieldIdx_ == 3 && !sg.steps.empty()) {
                auto& st = sg.steps[static_cast<size_t>(std::clamp(selectedSongStepIdx_, 0, static_cast<int>(sg.steps.size()) - 1))];
                st.repeats = std::clamp(st.repeats + (delta > 0 ? 1 : -1), 1, 99);
            }
            break;
        }

        case OperatingMode::TimingCorrect:
            if (fieldIdx_ == 0) seqEng_.timingCorrect.noteValue = static_cast<TimingCorrectValue>((static_cast<int>(seqEng_.timingCorrect.noteValue) + (delta > 0 ? 1 : 6)) % 7);
            else if (fieldIdx_ == 1) seqEng_.timingCorrect.swingPercent = std::clamp(seqEng_.timingCorrect.swingPercent + (delta > 0 ? 1 : -1), 50, 75);
            else if (fieldIdx_ == 2) seqEng_.timingCorrect.shiftTimingTicks = std::clamp(seqEng_.timingCorrect.shiftTimingTicks + (delta > 0 ? 1 : -1), -24, 24);
            break;

        case OperatingMode::Metronome:
            if (fieldIdx_ == 0) seqEng_.metronome.countIn = (seqEng_.metronome.countIn + (delta > 0 ? 1 : 2)) % 3;
            else if (fieldIdx_ == 1) seqEng_.metronome.inPlay = !seqEng_.metronome.inPlay;
            else if (fieldIdx_ == 2) seqEng_.metronome.inRecord = !seqEng_.metronome.inRecord;
            else if (fieldIdx_ == 3) seqEng_.metronome.rate = (seqEng_.metronome.rate + (delta > 0 ? 1 : 2)) % 3;
            break;

        case OperatingMode::TwelveLevelsSetup:
            if (fieldIdx_ == 0) twelveSourcePad_ = std::clamp(twelveSourcePad_ + (delta > 0 ? 1 : -1), 0, kPadsPerProgram - 1);
            else if (fieldIdx_ == 1) twelveParam_ = (twelveParam_ == TwelveLevelParam::Tune) ? TwelveLevelParam::Level : TwelveLevelParam::Tune;
            break;

        case OperatingMode::EraseScreen:
            eraseScope_ = (eraseScope_ + (delta > 0 ? 1 : 2)) % 3;
            break;

        case OperatingMode::RecordKeep:
            keepAssignPad_ = std::clamp(keepAssignPad_ + (delta > 0 ? 1 : -1), -1, kPadsPerProgram - 1);
            break;

        default:
            break;
    }
}

// ============================================================================
// Pad Clearing & Permanent RAM Sample Deletion / Purge (Remaps All 24 Programs!)
// ============================================================================
void MpcOsController::clearPadSamples(int globalPadIndex) {
    globalPadIndex = std::clamp(globalPadIndex, 0, kPadsPerProgram - 1);
    auto& pad = currentProgram().pads[static_cast<size_t>(globalPadIndex)];
    for (auto& lay : pad.layers) {
        lay.sampleIndex = -1;
    }
    voiceEng_.releasePad(getCurrentProgramIndex(), globalPadIndex);
    setStatusFlash("PAD CLEARED", padName(globalPadIndex) + " -> (OFF)", 35);
}

void MpcOsController::clearBankSamples(int bankIndex0to3) {
    bankIndex0to3 = std::clamp(bankIndex0to3, 0, kNumPadBanks - 1);
    voiceEng_.resetAllVoices();
    auto& prog = currentProgram();
    const int base = bankIndex0to3 * kNumPhysicalPads;
    for (int i = 0; i < kNumPhysicalPads; ++i) {
        for (auto& lay : prog.pads[static_cast<size_t>(base + i)].layers) {
            lay.sampleIndex = -1;
        }
    }
    char bankChar = static_cast<char>('A' + bankIndex0to3);
    setStatusFlash("BANK CLEARED", std::string("BANK ") + bankChar + " -> (OFF)", 40);
}

bool MpcOsController::deleteSampleFromMemory(int sampleIndex) {
    const int count = sampleMem_.getNumSamples();
    if (sampleIndex < 0 || sampleIndex >= count) {
        setStatusFlash("DELETE FAILED", "NO SAMPLE", 30);
        return false;
    }
    auto smp = sampleMem_.getSample(sampleIndex);
    std::string nm = smp ? smp->name : "SAMPLE";

    voiceEng_.resetAllVoices();
    if (!sampleMem_.deleteSample(sampleIndex)) {
        setStatusFlash("DELETE FAILED", nm, 30);
        return false;
    }

    // Safely remap every layer across all 24 programs so no pad shifts to the wrong sample
    for (auto& prog : programs_) {
        for (auto& pad : prog.pads) {
            for (auto& lay : pad.layers) {
                if (lay.sampleIndex == sampleIndex) {
                    lay.sampleIndex = -1;
                } else if (lay.sampleIndex > sampleIndex) {
                    --lay.sampleIndex;
                }
            }
        }
    }

    const int remaining = sampleMem_.getNumSamples();
    selectedSampleIdx_ = (remaining > 0) ? std::clamp(selectedSampleIdx_, 0, remaining - 1) : 0;
    setStatusFlash("DELETED FROM RAM", nm, 45);
    return true;
}

bool MpcOsController::deletePadSampleFromMemory(int globalPadIndex) {
    globalPadIndex = std::clamp(globalPadIndex, 0, kPadsPerProgram - 1);
    const auto& pad = currentProgram().pads[static_cast<size_t>(globalPadIndex)];
    int targetIdx = -1;
    for (const auto& lay : pad.layers) {
        if (lay.sampleIndex >= 0) {
            targetIdx = lay.sampleIndex;
            break;
        }
    }
    if (targetIdx < 0) {
        setStatusFlash("PAD EMPTY", padName(globalPadIndex), 28);
        return false;
    }
    return deleteSampleFromMemory(targetIdx);
}

int MpcOsController::purgeUnusedSamplesFromMemory() {
    const int n = sampleMem_.getNumSamples();
    if (n <= 0) {
        setStatusFlash("PURGE RAM", "RAM IS EMPTY", 30);
        return 0;
    }

    std::vector<bool> used(static_cast<size_t>(n), false);
    for (const auto& prog : programs_) {
        for (const auto& pad : prog.pads) {
            for (const auto& lay : pad.layers) {
                if (lay.sampleIndex >= 0 && lay.sampleIndex < n) {
                    used[static_cast<size_t>(lay.sampleIndex)] = true;
                }
            }
        }
    }

    std::vector<int> oldToNew(static_cast<size_t>(n), -1);
    int nextIdx = 0;
    for (int i = 0; i < n; ++i) {
        if (used[static_cast<size_t>(i)]) {
            oldToNew[static_cast<size_t>(i)] = nextIdx++;
        }
    }

    const int removed = n - nextIdx;
    if (removed <= 0) {
        setStatusFlash("PURGE RAM", "0 UNUSED SAMPLES", 35);
        return 0;
    }

    voiceEng_.resetAllVoices();
    sampleMem_.purgeUnusedSamples(used);

    for (auto& prog : programs_) {
        for (auto& pad : prog.pads) {
            for (auto& lay : pad.layers) {
                if (lay.sampleIndex >= 0 && lay.sampleIndex < n) {
                    lay.sampleIndex = oldToNew[static_cast<size_t>(lay.sampleIndex)];
                }
            }
        }
    }

    if (selectedSampleIdx_ >= 0 && selectedSampleIdx_ < n && oldToNew[static_cast<size_t>(selectedSampleIdx_)] >= 0) {
        selectedSampleIdx_ = oldToNew[static_cast<size_t>(selectedSampleIdx_)];
    } else {
        selectedSampleIdx_ = (nextIdx > 0) ? std::clamp(selectedSampleIdx_, 0, nextIdx - 1) : 0;
    }

    setStatusFlash("PURGED RAM!", "-" + std::to_string(removed) + " UNUSED SMPS", 45);
    return removed;
}

// ============================================================================
// WAV & Project Persistence Helpers
// ============================================================================
bool MpcOsController::loadWavToPad(const juce::File& file, int globalPadIndex) {
    int idx = sampleMem_.loadAudioFile(file);
    if (idx < 0) {
        setStatusFlash("LOAD ERROR!", "CHECK RAM/WAV", 45);
        return false;
    }
    globalPadIndex = std::clamp(globalPadIndex, 0, kPadsPerProgram - 1);
    selectedPadGlobal_ = globalPadIndex;
    selectedSampleIdx_ = idx;
    currentProgram().pads[static_cast<size_t>(globalPadIndex)].layers[0].sampleIndex = idx;
    setStatusFlash("LOADED TO " + padName(globalPadIndex), file.getFileNameWithoutExtension().toUpperCase().toStdString(), 45);
    return true;
}

bool MpcOsController::saveCurrentSampleWav(const juce::File& destFile) {
    bool ok = sampleMem_.saveSampleToWav(selectedSampleIdx_, destFile);
    setStatusFlash(ok ? "SAVED 16B WAV" : "SAVE FAILED!", destFile.getFileName().toUpperCase().toStdString(), 45);
    return ok;
}

bool MpcOsController::bounceCurrentSequenceToWav(const juce::File& destFile) {
    std::string msg;
    bool ok = MpcFileFormat::bounceSequenceToWav(destFile, seqEng_.currentSequence(),
                                                 programs_, sampleMem_, fxEng_,
                                                 getMainVolumeLinear(), msg);
    setStatusFlash(ok ? "BOUNCE WAV OK!" : "BOUNCE FAILED!", msg, 55);
    return ok;
}

bool MpcOsController::loadPgmFile(const juce::File& pgmFile) {
    std::string msg;
    bool ok = MpcFileFormat::loadPgmFile(pgmFile, currentProgram(), sampleMem_, msg);
    setStatusFlash(ok ? "LOADED MPC .PGM" : "PGM LOAD ERROR", msg, 50);
    return ok;
}

bool MpcOsController::savePgmFile(const juce::File& pgmFile) {
    std::string msg;
    bool ok = MpcFileFormat::savePgmFile(pgmFile, currentProgram(), sampleMem_, true, msg);
    setStatusFlash(ok ? "SAVED MPC .PGM" : "PGM SAVE ERROR", msg, 50);
    return ok;
}

bool MpcOsController::loadSequenceFile(const juce::File& seqFile) {
    std::string msg;
    bool ok = MpcFileFormat::loadSequenceFile(seqFile, seqEng_.currentSequence(), msg);
    setStatusFlash(ok ? "LOADED SEQ/MID" : "SEQ LOAD ERROR", msg, 50);
    return ok;
}

bool MpcOsController::saveSequenceFile(const juce::File& seqFile) {
    std::string msg;
    bool ok = MpcFileFormat::saveSequenceFile(seqFile, seqEng_.currentSequence(), msg);
    setStatusFlash(ok ? "SAVED SEQ/MID" : "SEQ SAVE ERROR", msg, 50);
    return ok;
}

bool MpcOsController::saveProjectJson(const juce::File& destFile) const {
    auto* root = new juce::DynamicObject();
    root->setProperty("format", "GS-2XLL_PROJECT_V1");
    root->setProperty("tempo", seqEng_.getTempo());
    root->setProperty("seqIdx", seqEng_.getCurrentSequenceIndex());
    root->setProperty("trkIdx", seqEng_.getCurrentTrackIndex());
    root->setProperty("swing", seqEng_.timingCorrect.swingPercent);
    root->setProperty("tc", static_cast<int>(seqEng_.timingCorrect.noteValue));
    root->setProperty("fx1Type", static_cast<int>(fxEng_.fx1.type));
    root->setProperty("fx2Type", static_cast<int>(fxEng_.fx2.type));
    juce::var v(root);
    bool ok = destFile.replaceWithText(juce::JSON::toString(v));
    return ok;
}

bool MpcOsController::loadProjectJson(const juce::File& srcFile) {
    auto parsed = juce::JSON::parse(srcFile);
    if (!parsed.isObject()) return false;
    if (parsed.hasProperty("tempo")) seqEng_.setTempo(static_cast<double>(parsed["tempo"]));
    if (parsed.hasProperty("swing")) seqEng_.timingCorrect.swingPercent = static_cast<int>(parsed["swing"]);
    if (parsed.hasProperty("tc")) seqEng_.timingCorrect.noteValue = static_cast<TimingCorrectValue>(static_cast<int>(parsed["tc"]));
    if (parsed.hasProperty("fx1Type")) fxEng_.fx1.type = static_cast<EffectType>(static_cast<int>(parsed["fx1Type"]));
    if (parsed.hasProperty("fx2Type")) fxEng_.fx2.type = static_cast<EffectType>(static_cast<int>(parsed["fx2Type"]));
    setStatusFlash("PROJECT LOADED", srcFile.getFileNameWithoutExtension().toUpperCase().toStdString(), 45);
    return true;
}

// ============================================================================
// Authentic 2x16 Character LCD Screen Generator (Exact MPC500 Formatting!)
// ============================================================================
LcdState MpcOsController::buildLcdState() const {
    LcdState st;
    st.activeBank = activeBank_;

    // Update pad flash bar & track mute indicators
    for (int i = 0; i < kNumPhysicalPads; ++i) {
        if (mode_ == OperatingMode::TrackMute) {
            st.padBar[static_cast<size_t>(i)] = !seqEng_.currentSequence().tracks[static_cast<size_t>(activeBank_ * 12 + i)].muted;
        } else {
            st.padBar[static_cast<size_t>(i)] = (padFlashTicks_[static_cast<size_t>(i)] > 0);
        }
    }

    if (flashTicks_ > 0) {
        --flashTicks_;
        st.line1 = flashL1_;
        st.line2 = flashL2_;
        st.cursorRow = -1;
        return st;
    }

    if (modePending_) {
        st.line1 = pad16("SELECT MODE:    ");
        st.line2 = pad16("PRESS PAD 1 - 12");
        st.cursorRow = -1;
        return st;
    }

    int bar = 1, beat = 1, tick = 0;
    seqEng_.getBarBeatTick(bar, beat, tick);
    char bankChar = static_cast<char>('A' + activeBank_);
    const auto& seq  = seqEng_.currentSequence();
    const auto& tr   = seq.tracks[static_cast<size_t>(seqEng_.getCurrentTrackIndex())];
    const auto& prog = currentProgram();
    const auto& pad  = prog.pads[static_cast<size_t>(selectedPadGlobal_)];

    char l1[32] = {};
    char l2[32] = {};

    switch (mode_) {
        case OperatingMode::MainSequence:
            // Exact MPC500 Main Screen from reference photograph: "002.01 ♩:120.0 A" / "Sq:01-Sequence01"
            std::snprintf(l1, sizeof(l1), "%03d.%02d \x01:%5.1f %c", bar, beat, seq.tempo, bankChar);
            std::snprintf(l2, sizeof(l2), "Sq:%02d-%-10.10s", seqEng_.getCurrentSequenceIndex() + 1, seq.name.c_str());
            if (fieldIdx_ == 0)      { st.cursorRow = 0; st.cursorColStart = 0;  st.cursorColEnd = 6;  }
            else if (fieldIdx_ == 1) { st.cursorRow = 0; st.cursorColStart = 9;  st.cursorColEnd = 14; }
            else if (fieldIdx_ == 2) { st.cursorRow = 0; st.cursorColStart = 15; st.cursorColEnd = 16; }
            else                     { st.cursorRow = 1; st.cursorColStart = 3;  st.cursorColEnd = 16; }
            break;

        case OperatingMode::MainTrack:
            std::snprintf(l1, sizeof(l1), "%03d.%02d \x01:%5.1f %c", bar, beat, seq.tempo, bankChar);
            std::snprintf(l2, sizeof(l2), "Tr:%02d-%-10.10s", seqEng_.getCurrentTrackIndex() + 1, tr.name.c_str());
            if (fieldIdx_ == 0)      { st.cursorRow = 0; st.cursorColStart = 0;  st.cursorColEnd = 6;  }
            else if (fieldIdx_ == 1) { st.cursorRow = 0; st.cursorColStart = 9;  st.cursorColEnd = 14; }
            else if (fieldIdx_ == 2) { st.cursorRow = 0; st.cursorColStart = 15; st.cursorColEnd = 16; }
            else                     { st.cursorRow = 1; st.cursorColStart = 3;  st.cursorColEnd = 16; }
            break;

        case OperatingMode::Params:
            std::snprintf(l1, sizeof(l1), "Bar:%03d %d/%d Lp:%c", seq.numBars, seq.tsNum, seq.tsDen, seq.loopEnabled ? 'Y' : 'N');
            if (tr.type == TrackType::Drum)
                std::snprintf(l2, sizeof(l2), "DRUM Prg:%02d-%-4.4s", tr.programIndex + 1, prog.name.c_str());
            else
                std::snprintf(l2, sizeof(l2), "MIDI Ch:%02d      ", tr.midiChannel);
            st.cursorRow = (fieldIdx_ < 3) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 4 : (fieldIdx_ == 1 ? 8 : (fieldIdx_ == 2 ? 15 : (fieldIdx_ == 3 ? 0 : 5)));
            st.cursorColEnd   = st.cursorColStart + 4;
            break;

        case OperatingMode::Slider: {
            const char* tgt = (prog.qLink.target == QLinkTarget::Tune) ? "TUNE"
                            : (prog.qLink.target == QLinkTarget::Filter ? "FLTR" : "LEVL");
            std::snprintf(l1, sizeof(l1), "QLnk:%s %s %s", padName(prog.qLink.assignedPadIndex).c_str(), tgt, prog.qLink.afterActive ? "AFT" : "OFF");
            std::snprintf(l2, sizeof(l2), "Lo:%03d Hi:%03d %2d", prog.qLink.lowValue, prog.qLink.highValue, static_cast<int>(prog.qLink.currentSlider * 99));
            st.cursorRow = (fieldIdx_ < 2 || fieldIdx_ == 4) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 5 : (fieldIdx_ == 1 ? 9 : (fieldIdx_ == 4 ? 13 : (fieldIdx_ == 2 ? 3 : 10)));
            st.cursorColEnd   = st.cursorColStart + 3;
            break;
        }

        case OperatingMode::Load: {
            static const char* kLoadTypes[4] = { "WAV SAMPLE", "MPC .PGM  ", "SEQ .MID  ", "PROJECT   " };
            std::snprintf(l1, sizeof(l1), "LOAD:%-11s", kLoadTypes[loadSaveAction_ % 4]);
            if (loadSaveAction_ == 0)
                std::snprintf(l2, sizeof(l2), "Pad:%s [DO IT]", padName(selectedPadGlobal_).c_str());
            else
                std::snprintf(l2, sizeof(l2), "PRESS [DO IT]   ");
            st.cursorRow = fieldIdx_;
            st.cursorColStart = 5; st.cursorColEnd = 15;
            break;
        }

        case OperatingMode::Save: {
            static const char* kSaveTypes[5] = { "16-BIT WAV", "MPC .PGM  ", "SEQ .MID  ", "PROJECT   ", "BOUNCE WAV" };
            auto smp = sampleMem_.getSample(selectedSampleIdx_);
            int act = loadSaveAction_ % 5;
            std::snprintf(l1, sizeof(l1), "SAVE:%-11s", kSaveTypes[act]);
            if (act == 0)
                std::snprintf(l2, sizeof(l2), "%-9.9s[DO IT]", smp ? smp->name.c_str() : "EMPTY");
            else if (act == 1)
                std::snprintf(l2, sizeof(l2), "%-9.9s[DO IT]", prog.name.c_str());
            else if (act == 2 || act == 4)
                std::snprintf(l2, sizeof(l2), "%-9.9s[DO IT]", seq.name.c_str());
            else
                std::snprintf(l2, sizeof(l2), "GS-2XLL  [DO IT]");
            st.cursorRow = fieldIdx_;
            st.cursorColStart = 0; st.cursorColEnd = 9;
            break;
        }

        case OperatingMode::Record: {
            const char* inStr = (recInputMode_ == RecordInputMode::StereoLR)        ? "STEREO"
                              : (recInputMode_ == RecordInputMode::MonoL            ? "MONO L"
                              : (recInputMode_ == RecordInputMode::MonoR            ? "MONO R"
                              : (recInputMode_ == RecordInputMode::MainOutResample  ? "MAIN O"
                                                                                    : "PC AUD")));
            int bars = std::clamp(static_cast<int>(sampleMem_.getInputMeterPeak() * 10.0f), 0, 8);
            std::string meter(static_cast<size_t>(bars), '#');
            meter += std::string(static_cast<size_t>(8 - bars), '-');
            if (sampleMem_.isRecording()) {
                std::snprintf(l1, sizeof(l1), "REC! %4.1fs %s", sampleMem_.getRecordedSeconds(), inStr);
                std::snprintf(l2, sizeof(l2), "IN:[%s]STOP", meter.c_str());
            } else if (sampleMem_.getRecordedSeconds() > 0.02f) {
                std::snprintf(l1, sizeof(l1), "DONE %4.1fs %s", sampleMem_.getRecordedSeconds(), inStr);
                std::snprintf(l2, sizeof(l2), "PRESS [DO IT]   ");
            } else if (sampleMem_.isArmed()) {
                std::snprintf(l1, sizeof(l1), "ARM:%-6s T:%3d", inStr, recThresholdDb_);
                std::snprintf(l2, sizeof(l2), "IN:[%s]WAIT", meter.c_str());
            } else {
                std::snprintf(l1, sizeof(l1), "REC:%-6s T:%3d", inStr, recThresholdDb_);
                std::snprintf(l2, sizeof(l2), "M:[%s]%2ds", meter.c_str(), recMaxSec_);
            }
            st.cursorRow = (fieldIdx_ < 2) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 4 : (fieldIdx_ == 1 ? 13 : 12);
            st.cursorColEnd   = st.cursorColStart + 4;
            break;
        }

        case OperatingMode::Trim: {
            auto smp = sampleMem_.getSample(selectedSampleIdx_);
            static const char* kTrimActs[8] = { "NORM", "REV ", "DISC", "EXTR", "STR-", "STR+", "DEL ", "PURG" };
            if (smp) {
                std::snprintf(l1, sizeof(l1), "TRM:%-8.8s %s", smp->name.c_str(), kTrimActs[trimActionIdx_ % 8]);
                std::snprintf(l2, sizeof(l2), "S:%5d E:%5d", smp->startSample / 10, smp->endSample / 10);
            } else {
                std::snprintf(l1, sizeof(l1), "TRIM: NO SAMPLE ");
                std::snprintf(l2, sizeof(l2), "LOAD WAV FIRST  ");
            }
            st.cursorRow = (fieldIdx_ == 0 || fieldIdx_ == 5) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 4 : (fieldIdx_ == 5 ? 12 : (fieldIdx_ == 1 ? 2 : 10));
            st.cursorColEnd   = st.cursorColStart + 5;
            break;
        }

        case OperatingMode::Program: {
            const auto& lay = pad.layers[static_cast<size_t>(selectedLayerIdx_)];
            auto smp = sampleMem_.getSample(lay.sampleIndex);
            if (fieldIdx_ <= 2) {
                std::snprintf(l1, sizeof(l1), "PRG:%s L%d       ", padName(selectedPadGlobal_).c_str(), selectedLayerIdx_ + 1);
                std::snprintf(l2, sizeof(l2), "Smp:%-12.12s", smp ? smp->name.c_str() : "(OFF)");
            } else if (fieldIdx_ <= 5) {
                std::snprintf(l1, sizeof(l1), "PRG:%s MIX/TUNE ", padName(selectedPadGlobal_).c_str());
                std::snprintf(l2, sizeof(l2), "L:%3d P:%+3d T:%+3d", pad.level, pad.pan, pad.tuneTenths / 10);
            } else if (fieldIdx_ <= 7) {
                std::snprintf(l1, sizeof(l1), "PRG:%s 2P-LPF   ", padName(selectedPadGlobal_).c_str());
                std::snprintf(l2, sizeof(l2), "Cut:%03d Res:%03d ", pad.filterCutoff, pad.filterReso);
            } else if (fieldIdx_ <= 11) {
                std::snprintf(l1, sizeof(l1), "PRG:%s ENV %s", padName(selectedPadGlobal_).c_str(), pad.decayMode == DecayMode::Start ? "STRT" : "END ");
                std::snprintf(l2, sizeof(l2), "A:%02d D:%03d %s", pad.attack, pad.decay, pad.playMode == PlayMode::OneShot ? "1SHT" : "NOTE");
            } else if (fieldIdx_ <= 14) {
                const char* fxN = (pad.fxBus == FxBusSend::Off) ? "OFF" : (pad.fxBus == FxBusSend::Fx1 ? "FX1" : "FX2");
                std::snprintf(l1, sizeof(l1), "%s %s MG:%02d  ", padName(selectedPadGlobal_).c_str(),
                              pad.voiceOverlap == VoiceOverlap::Poly ? "POLY" : "MONO", pad.muteGroup);
                std::snprintf(l2, sizeof(l2), "Send:%s Lvl:%03d", fxN, pad.fxSendLevel);
            } else {
                std::snprintf(l1, sizeof(l1), "PRG:%s VEL MOD  ", padName(selectedPadGlobal_).c_str());
                std::snprintf(l2, sizeof(l2), "VL:%2d VF:%2d Lo%3d", pad.velToLevel, pad.velToFilter, lay.velLow);
            }
            st.cursorRow = 1; st.cursorColStart = 0; st.cursorColEnd = 16;
            break;
        }

        case OperatingMode::MidiSync: {
            static const char* kSyncN[4] = { "INT ", "MSTR", "SLAV", "HOST" };
            std::snprintf(l1, sizeof(l1), "MIDI Sync:%s  ", kSyncN[static_cast<int>(seqEng_.syncMode)]);
            std::snprintf(l2, sizeof(l2), "In:%02d Out:%02d L:%c", seqEng_.midiInChannel, tr.midiChannel, seqEng_.localControl ? 'Y' : 'N');
            st.cursorRow = (fieldIdx_ == 0) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 10 : (fieldIdx_ == 1 ? 3 : (fieldIdx_ == 2 ? 10 : 15));
            st.cursorColEnd   = st.cursorColStart + 3;
            break;
        }

        case OperatingMode::Other: {
            static const char* kCurves[4] = { "LIN", "EXP", "LOG", "FIX" };
            if (fieldIdx_ < 3) {
                std::snprintf(l1, sizeof(l1), "RAM:%3dMB GS2XLL", sampleMem_.isExpandedRam128MB() ? 128 : 16);
                std::snprintf(l2, sizeof(l2), "Sens:%02d Crv:%s ", padSensitivity_, kCurves[padVelCurve_]);
                st.cursorRow = (fieldIdx_ == 0) ? 0 : 1;
                st.cursorColStart = (fieldIdx_ == 2) ? 12 : 4;
                st.cursorColEnd   = st.cursorColStart + 5;
            } else if (fieldIdx_ < 5) {
                std::snprintf(l1, sizeof(l1), "MSTR TRIM:%+3.0fdB ", masterLevelDb_);
                std::snprintf(l2, sizeof(l2), "AUDIO/ASIO[DOIT]");
                st.cursorRow = (fieldIdx_ == 3) ? 0 : 1;
                st.cursorColStart = 0; st.cursorColEnd = 16;
            } else {
                std::snprintf(l1, sizeof(l1), "PWR:%-6s v1.1 ", powerMode_ == PowerSourceMode::AcAdapter ? "AC 12V" : "6xAA  ");
                std::snprintf(l2, sizeof(l2), "INIT:[DO IT]    ");
                st.cursorRow = (fieldIdx_ == 5) ? 0 : 1;
                st.cursorColStart = 4; st.cursorColEnd = 12;
            }
            break;
        }

        case OperatingMode::Effect: {
            if (selectedFxSlot_ <= 1) {
                const auto& slot = (selectedFxSlot_ == 0) ? fxEng_.fx1 : fxEng_.fx2;
                std::snprintf(l1, sizeof(l1), "FX%d:%-11.11s", selectedFxSlot_ + 1, effectTypeName(slot.type));
                std::snprintf(l2, sizeof(l2), "1:%2d 2:%2d M:%2d%c", slot.param1, slot.param2, slot.mix, slot.tempoSync ? 'S' : ' ');
            } else if (selectedFxSlot_ == 2) {
                std::snprintf(l1, sizeof(l1), "FX1 -> FX2 CHAIN");
                std::snprintf(l2, sizeof(l2), "Send Level: %03d%%", fxEng_.fx1ToFx2Send);
            } else if (selectedFxSlot_ == 3) {
                std::snprintf(l1, sizeof(l1), "MSTR 4B-EQ: %s ", fxEng_.master.eqEnabled ? "ON " : "OFF");
                std::snprintf(l2, sizeof(l2), "L%+2d M%+2d H%+2d T%+2d",
                              fxEng_.master.eqLowGain, fxEng_.master.eqLoMidGain,
                              fxEng_.master.eqHiMidGain, fxEng_.master.eqHighGain);
            } else {
                std::snprintf(l1, sizeof(l1), "MSTR COMP : %s ", fxEng_.master.compEnabled ? "ON " : "OFF");
                std::snprintf(l2, sizeof(l2), "T:%3d R:%2d:1+%2d", fxEng_.master.compThresh, fxEng_.master.compRatio, fxEng_.master.compMakeup);
            }
            st.cursorRow = (fieldIdx_ <= 1) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 0 : 4;
            st.cursorColEnd   = st.cursorColStart + 6;
            break;
        }

        case OperatingMode::SeqEdit: {
            static const char* kEditActs[10] = {
                "TIMING CORRECT", "TRANSPOSE +1  ", "TRANSPOSE -1  ", "SHIFT +6 TICKS",
                "SHIFT -6 TICKS", "VELOCITY +10  ", "INSERT 1 BAR  ", "DELETE 1 BAR  ",
                "CLEAR TRACK   ", "COPY SEQUENCE "
            };
            std::snprintf(l1, sizeof(l1), "SEQ EDIT [DO IT]");
            std::snprintf(l2, sizeof(l2), ">%-15.15s", kEditActs[seqEditAction_]);
            st.cursorRow = 1; st.cursorColStart = 1; st.cursorColEnd = 16;
            break;
        }

        case OperatingMode::StepEdit: {
            int cur = seqEng_.getCurrentTick();
            const NoteEvent* found = nullptr;
            for (const auto& ev : tr.events) {
                if (std::abs(ev.tick - cur) <= 4) { found = &ev; break; }
            }
            std::snprintf(l1, sizeof(l1), "STP %03d.%02d.%02d T%02d", bar, beat, tick, seqEng_.getCurrentTrackIndex() + 1);
            if (found)
                std::snprintf(l2, sizeof(l2), "N:%s V:%3d D:%3d", padName(found->padIndex).c_str(), found->velocity, found->duration);
            else
                std::snprintf(l2, sizeof(l2), "(HIT PAD TO ADD)");
            st.cursorRow = (fieldIdx_ == 0) ? 0 : 1;
            st.cursorColStart = 4; st.cursorColEnd = 12;
            break;
        }

        case OperatingMode::Song: {
            const auto& sg = seqEng_.currentSong();
            int nSteps = static_cast<int>(sg.steps.size());
            std::snprintf(l1, sizeof(l1), "SNG:%02d Stp:%02d/%02d", seqEng_.getCurrentSongIndex() + 1,
                          nSteps > 0 ? (selectedSongStepIdx_ + 1) : 0, nSteps);
            if (nSteps > 0 && selectedSongStepIdx_ < nSteps) {
                const auto& stp = sg.steps[static_cast<size_t>(selectedSongStepIdx_)];
                std::snprintf(l2, sizeof(l2), "Sq:%02d x%02d [DOIT]", stp.sequenceIndex + 1, stp.repeats);
            } else {
                std::snprintf(l2, sizeof(l2), "[DO IT] ADD STEP");
            }
            st.cursorRow = (fieldIdx_ <= 1) ? 0 : 1;
            st.cursorColStart = 4; st.cursorColEnd = 10;
            break;
        }

        case OperatingMode::TimingCorrect:
            std::snprintf(l1, sizeof(l1), "T.C.:%-6s %2d%%", timingCorrectName(seqEng_.timingCorrect.noteValue), seqEng_.timingCorrect.swingPercent);
            std::snprintf(l2, sizeof(l2), "Swing:%2d%% Sh:%+3d", seqEng_.timingCorrect.swingPercent, seqEng_.timingCorrect.shiftTimingTicks);
            st.cursorRow = (fieldIdx_ == 0) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 5 : (fieldIdx_ == 1 ? 6 : 13);
            st.cursorColEnd   = st.cursorColStart + 4;
            break;

        case OperatingMode::Metronome: {
            static const char* kCnt[3] = { "OFF", "REC", "ALL" };
            static const char* kRt[3]  = { "1/4 ", "1/8 ", "1/16" };
            std::snprintf(l1, sizeof(l1), "CLICK Cnt:%s   ", kCnt[seqEng_.metronome.countIn]);
            std::snprintf(l2, sizeof(l2), "Ply:%c Rc:%c %s", seqEng_.metronome.inPlay ? 'Y' : 'N',
                          seqEng_.metronome.inRecord ? 'Y' : 'N', kRt[seqEng_.metronome.rate]);
            st.cursorRow = (fieldIdx_ == 0) ? 0 : 1;
            st.cursorColStart = (fieldIdx_ == 0) ? 10 : (fieldIdx_ == 1 ? 4 : (fieldIdx_ == 2 ? 9 : 11));
            st.cursorColEnd   = st.cursorColStart + 3;
            break;
        }

        case OperatingMode::TrackMute: {
            int mutedCount = 0;
            for (const auto& t : seq.tracks) if (t.muted) ++mutedCount;
            std::snprintf(l1, sizeof(l1), "TRACK MUTE Bnk:%c", bankChar);
            std::snprintf(l2, sizeof(l2), "Tr:%02d-%02d Mut:%02d", activeBank_ * 12 + 1, activeBank_ * 12 + 12, mutedCount);
            st.cursorRow = -1;
            break;
        }

        case OperatingMode::Status: {
            double freeMb = sampleMem_.freeRamBytes() / (1024.0 * 1024.0);
            std::snprintf(l1, sizeof(l1), "FREE:%5.1fMB V:%2d", freeMb, voiceEng_.getActiveVoiceCount());
            std::snprintf(l2, sizeof(l2), "Ev:%5d Smp:%3d", seqEng_.getTotalEventCount(), sampleMem_.getNumSamples());
            st.cursorRow = -1;
            break;
        }

        case OperatingMode::TwelveLevelsSetup:
            std::snprintf(l1, sizeof(l1), "12 LEVELS Pad:%s", padName(twelveSourcePad_).c_str());
            std::snprintf(l2, sizeof(l2), "Type: %-10s", (twelveParam_ == TwelveLevelParam::Tune) ? "TUNE (SEMI)" : "LEVEL (VEL)");
            st.cursorRow = fieldIdx_;
            st.cursorColStart = 6; st.cursorColEnd = 16;
            break;

        case OperatingMode::EraseScreen:
            if (eraseScope_ == 0) {
                std::snprintf(l1, sizeof(l1), "ERASE:Tr%02d ALL  ", seqEng_.getCurrentTrackIndex() + 1);
            } else if (eraseScope_ == 1) {
                std::snprintf(l1, sizeof(l1), "ERASE:Pad %s   ", padName(selectedPadGlobal_).c_str());
            } else {
                std::snprintf(l1, sizeof(l1), "ERASE:ALL TRACKS");
            }
            std::snprintf(l2, sizeof(l2), "[DO IT] / CANCEL");
            st.cursorRow = 0; st.cursorColStart = 6; st.cursorColEnd = 16;
            break;

        case OperatingMode::RecordKeep: {
            auto smp = sampleMem_.getSample(pendingRecSampleIdx_);
            std::string nm = smp ? smp->name : "REC_SMP";
            std::string pStr = (keepAssignPad_ >= 0) ? padName(keepAssignPad_) : "OFF";
            std::snprintf(l1, sizeof(l1), "KEEP:%-11.11s", nm.c_str());
            std::snprintf(l2, sizeof(l2), "Pad:%-3.3s  [DO IT]", pStr.c_str());
            st.cursorRow = 1; st.cursorColStart = 4; st.cursorColEnd = 7;
            break;
        }
    }

    if (eraseHeld_ && seqEng_.isPlaying()) {
        std::snprintf(l2, sizeof(l2), "ERASE: HOLD PAD!");
    } else if (numericMode_) {
        std::snprintf(l2, sizeof(l2), "NUM>%-12.12s", numericBuf_.c_str());
    }

    st.line1 = pad16(l1);
    st.line2 = pad16(l2);
    return st;
}

HardwareLedState MpcOsController::buildLedState() const {
    HardwareLedState led;
    led.fullLevel   = fullLevel_;
    led.twelveLevel = twelveLevelActive_;
    led.activeBank  = activeBank_;
    led.playLed     = seqEng_.isPlaying();
    led.playBeat    = seqEng_.isBeatFlash();
    led.recLed      = seqEng_.isRecording() || seqEng_.isRecArmed() || sampleMem_.isRecording() || sampleMem_.isArmed();
    led.overdubLed  = seqEng_.isOverdubbing() || seqEng_.isOverdubArmed();
    led.qAfterLed   = currentProgram().qLink.afterActive;
    led.modePending = modePending_;
    led.shiftHeld   = shiftHeld_;
    led.numericMode = numericMode_;
    led.eraseActive = eraseHeld_ || (mode_ == OperatingMode::EraseScreen);
    led.noteRepeat  = noteRepeatHeld_;
    for (int i = 0; i < kNumPhysicalPads; ++i) {
        if (padFlashTicks_[static_cast<size_t>(i)] > 0) {
            const_cast<MpcOsController*>(this)->padFlashTicks_[static_cast<size_t>(i)]--;
            led.padIndicators[static_cast<size_t>(i)] = true;
        }
    }
    return led;
}

} // namespace gs2xll
