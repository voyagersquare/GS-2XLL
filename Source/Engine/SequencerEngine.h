#pragma once

#include "MpcTypes.h"
#include "ProgramModel.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace gs2xll {

// ============================================================================
// Single Recorded MIDI / Pad Note Event (96 PPQ Resolution)
// ============================================================================
struct NoteEvent {
    int tick      = 0;    // 0 .. sequenceLengthTicks - 1
    int note      = 35;   // MIDI note number (35..98)
    int velocity  = 100;  // 1..127
    int duration  = 24;   // ticks (default 1/16)
    int padIndex  = 0;    // 0..47 (for Drum tracks)
};

struct SequencerTrack {
    std::string name     = "Track01";
    TrackType type       = TrackType::Drum;
    int programIndex     = 0;     // 0..23
    int midiChannel      = 1;     // 1..16
    bool muted           = false;
    std::vector<NoteEvent> events;

    void sortEvents();
};

struct Sequence {
    std::string name     = "Sequence01";
    int numBars          = 2;     // 1..999
    int tsNum            = 4;     // Time signature numerator (2..16)
    int tsDen            = 4;     // Time signature denominator (4 or 8)
    double tempo         = 120.0; // 30.0..300.0 BPM
    bool loopEnabled     = true;
    std::array<SequencerTrack, kTracksPerSequence> tracks{};

    Sequence() {
        for (int i = 0; i < kTracksPerSequence; ++i) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "Track%02d", i + 1);
            tracks[static_cast<size_t>(i)].name = buf;
            tracks[static_cast<size_t>(i)].midiChannel = (i % 16) + 1;
        }
    }

    int ticksPerBeat() const { return (tsDen == 8) ? (kPpq / 2) : kPpq; }
    int ticksPerBar() const  { return tsNum * ticksPerBeat(); }
    int totalTicks() const   { return std::max(1, numBars) * ticksPerBar(); }
};

struct SongStep {
    int sequenceIndex = 0; // 0..98
    int repeats       = 1; // 1..99
};

struct Song {
    std::string name = "Song01";
    std::vector<SongStep> steps;
};

struct MetronomeConfig {
    bool inPlay    = false;
    bool inRecord  = true;
    int  countIn   = 1; // 0=OFF, 1=REC ONLY, 2=REC+PLAY
    int  rate      = 0; // 0=1/4, 1=1/8, 2=1/16
    float volume   = 0.55f;
};

struct TimingCorrectConfig {
    TimingCorrectValue noteValue = TimingCorrectValue::Sixteenth;
    int swingPercent             = 50; // 50..75% authentic MPC swing!
    int shiftTimingTicks         = 0;  // -24..+24
};

// ============================================================================
// Pattern-Based 48-Track, 99-Sequence, 20-Song, 96 PPQ Sequencer Engine
// ============================================================================
class SequencerEngine {
public:
    using TriggerCallback = std::function<void(int trackIdx, int programIdx, int padIdx, int midiNote, int velocity, int midiChannel, bool isDrumTrack)>;
    using ReleaseCallback = std::function<void(int trackIdx, int programIdx, int padIdx, int midiNote, int midiChannel, bool isDrumTrack)>;

    SequencerEngine();

    void prepare(double sampleRate);
    void setCallbacks(TriggerCallback onTrigger, ReleaseCallback onRelease);

    // Clear all 99 sequences and 20 songs to blank defaults (120 BPM, 0 events)
    void resetAllClean();

    // Optional demo sequences (used by tests only, not loaded on startup)
    void buildFactoryDemoSequence();

    // Transport controls
    void play(bool fromStart);
    void stop();
    void toggleRecArm();
    void toggleOverdubArm();
    void startRecord(bool overdub, bool fromStart);

    // Song Mode playback
    void setSongPlaybackMode(bool enabled) { songModeActive_ = enabled; }
    bool isSongPlaybackMode() const { return songModeActive_; }

    // Real-time pad recording, real-time erase, note repeat, tap tempo
    void recordPadHit(int padIndex, int midiNote, int velocity);
    void erasePadInRealTime(int padIndex, bool held);
    void clearAllRealTimeErasePads();
    void setNoteRepeatHeld(bool held);
    void setPadHeldForRepeat(int padIndex, int midiNote, int velocity, bool held);
    double tapTempo(double nowSeconds);

    // Undo / Redo (single-level & multi-level history of current track/sequence!)
    void pushUndoSnapshot();
    bool undoOrRedo();

    // Locate controls (< STEP > / < EVENT >)
    void stepLocate(int deltaSteps);
    void eventLocate(int deltaEvents);
    void barLocate(int deltaBars);

    // SEQ EDIT Mode operations (Chapter 4 of MPC500 Manual)
    void seqEditTranspose(int semitones);
    void seqEditShiftTiming(int deltaTicks);
    void seqEditVelocityScale(int deltaVel);
    void seqEditDurationScale(int deltaTicks);
    void seqEditApplyTimingCorrect();
    void seqEditCopyTrack(int srcTrack, int dstTrack);
    void seqEditClearTrack(int trackIdx);
    int  seqEditEraseTrack(int trackIdx);
    int  seqEditErasePadOnTrack(int trackIdx, int padIndex);
    int  seqEditEraseAllTracks();
    void seqEditCopyBars(int srcSeqIdx, int firstBar, int countBars, int dstSeqIdx, int afterBar);
    void seqEditInsertBars(int beforeBar, int countBars);
    void seqEditDeleteBars(int firstBar, int countBars);
    void seqEditCopySequence(int srcIdx, int dstIdx);
    void seqEditDeleteSequence(int idx);

    // STEP EDIT Mode operations (Chapter 5)
    void stepInsertNote(int padIndex, int midiNote, int velocity, int durationTicks);
    bool stepDeleteEventAtCursor();

    // SONG Mode operations (Chapter 6)
    void songAddStep(int songIdx, int seqIdx, int repeats);
    void songDeleteStep(int songIdx, int stepIdx);
    bool convertSongToSequence(int songIdx, int targetSeqIdx);

    // Audio-thread advance + click synthesis
    void processBlock(float* clickOutL, float* clickOutR, int numSamples,
                      double hostBpm, bool hostPlaying, bool useHostSync);

    // State accessors
    bool isPlaying() const    { return playing_; }
    bool isRecording() const  { return recording_; }
    bool isOverdubbing() const { return overdubbing_; }
    bool isRecArmed() const   { return recArmed_; }
    bool isOverdubArmed() const { return overdubArmed_; }
    bool isCountInActive() const { return countInRemainingTicks_ > 0; }
    bool isBeatFlash() const;

    int getCurrentSequenceIndex() const { return currentSeq_; }
    void setCurrentSequenceIndex(int idx);
    int getCurrentTrackIndex() const { return currentTrack_; }
    void setCurrentTrackIndex(int idx);
    int getCurrentSongIndex() const { return currentSong_; }
    void setCurrentSongIndex(int idx);
    int getCurrentSongStep() const { return currentSongStep_; }

    double getTempo() const;
    void setTempo(double bpm);

    int getCurrentTick() const { return static_cast<int>(playheadTick_); }
    void setCurrentTick(int tick);
    void getBarBeatTick(int& bar, int& beat, int& tick) const;
    int getTotalEventCount() const;

    Sequence& currentSequence()       { return sequences_[static_cast<size_t>(currentSeq_)]; }
    const Sequence& currentSequence() const { return sequences_[static_cast<size_t>(currentSeq_)]; }
    Sequence& getSequence(int idx)    { return sequences_[static_cast<size_t>(std::clamp(idx, 0, kMaxSequences - 1))]; }
    Song& currentSong()               { return songs_[static_cast<size_t>(currentSong_)]; }
    const Song& currentSong() const   { return songs_[static_cast<size_t>(currentSong_)]; }

    TimingCorrectConfig timingCorrect;
    MetronomeConfig metronome;
    SyncMode syncMode = SyncMode::Internal;
    bool localControl = true;
    int midiInChannel = 0; // 0 = OMNI, 1..16

private:
    int getTotalEventCountUnlocked() const;
    int quantizeTick(int rawTick, int totalTicks) const;
    void triggerClick(bool accented);
    void scheduleNoteOff(int trackIdx, int programIdx, int padIdx, int midiNote, int midiCh, bool isDrum, int offTick);

    struct PendingNoteOff {
        int offTick = 0;
        int trackIdx = 0;
        int programIdx = 0;
        int padIdx = 0;
        int midiNote = 0;
        int midiCh = 1;
        bool isDrum = true;
    };

    struct HeldPadState {
        bool held = false;
        int midiNote = 35;
        int velocity = 100;
    };

    double sampleRate_ = 44100.0;
    std::array<Sequence, kMaxSequences> sequences_{};
    std::array<Song, kMaxSongs> songs_{};

    int currentSeq_      = 0;
    int currentTrack_    = 0;
    int currentSong_     = 0;
    int currentSongStep_ = 0;
    int songStepRepeatCounter_ = 0;
    bool songModeActive_ = false;

    bool playing_        = false;
    bool recording_      = false;
    bool overdubbing_    = false;
    bool recArmed_       = false;
    bool overdubArmed_   = false;
    bool noteRepeatHeld_ = false;

    double playheadTick_ = 0.0;
    int lastProcessedTick_ = -1;
    int countInRemainingTicks_ = 0;
    int lastRepeatGridTick_ = -1;

    std::array<bool, kPadsPerProgram> realTimeErasePads_{};
    std::array<HeldPadState, kPadsPerProgram> heldPads_{};
    std::vector<PendingNoteOff> pendingNoteOffs_;

    // Undo / Redo snapshot
    bool hasUndo_ = false;
    bool undoToggled_ = false;
    Sequence undoBackup_;
    Sequence redoBackup_;

    // Tap tempo timestamps
    std::deque<double> tapTimes_;

    // Metronome click synth state
    int clickSamplesLeft_ = 0;
    double clickPhase_ = 0.0;
    double clickFreq_ = 1200.0;
    float clickAmp_ = 0.0f;

    TriggerCallback onTrigger_;
    ReleaseCallback onRelease_;
    mutable std::recursive_mutex seqMutex_;
};

} // namespace gs2xll
