#include "SequencerEngine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gs2xll {

static constexpr double kTwoPiSeq = 6.28318530717958647692;

void SequencerTrack::sortEvents() {
    std::sort(events.begin(), events.end(), [](const NoteEvent& a, const NoteEvent& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        return a.note < b.note;
    });
}

SequencerEngine::SequencerEngine() {
    resetAllClean();
}

void SequencerEngine::resetAllClean() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    playing_ = false;
    recording_ = false;
    overdubbing_ = false;
    recArmed_ = false;
    overdubArmed_ = false;
    songModeActive_ = false;
    currentSeq_ = 0;
    currentTrack_ = 0;
    currentSong_ = 0;
    currentSongStep_ = 0;
    playheadTick_ = 0.0;
    lastProcessedTick_ = -1;
    pendingNoteOffs_.clear();
    realTimeErasePads_.fill(false);
    hasUndo_ = false;
    undoToggled_ = false;

    for (int i = 0; i < kMaxSequences; ++i) {
        auto& s = sequences_[static_cast<size_t>(i)];
        s = Sequence();
        char buf[24];
        std::snprintf(buf, sizeof(buf), "Sequence%02d", i + 1);
        s.name = buf;
    }
    for (int i = 0; i < kMaxSongs; ++i) {
        auto& sg = songs_[static_cast<size_t>(i)];
        sg = Song();
        char buf[24];
        std::snprintf(buf, sizeof(buf), "Song%02d", i + 1);
        sg.name = buf;
    }
}

void SequencerEngine::prepare(double sampleRate) {
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 44100.0;
}

void SequencerEngine::setCallbacks(TriggerCallback onTrigger, ReleaseCallback onRelease) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    onTrigger_ = std::move(onTrigger);
    onRelease_ = std::move(onRelease);
}

void SequencerEngine::buildFactoryDemoSequence() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    auto& seq = sequences_[0];
    seq.name = "BoomBap_92";
    seq.numBars = 2;
    seq.tsNum = 4;
    seq.tsDen = 4;
    seq.tempo = 92.0;
    seq.loopEnabled = true;

    // Track 01: Classic 92 BPM Boom-Bap Drums (Kick=0, Snare=1, ClHat=3, OpHat=4)
    auto& tr1 = seq.tracks[0];
    tr1.name = "Drums_Main";
    tr1.type = TrackType::Drum;
    tr1.programIndex = 0;
    tr1.events.clear();

    auto addNote = [&](SequencerTrack& tr, int bar, int step16, int padIdx, int vel, int dur = 20) {
        // Apply subtle 56% MPC swing on odd 16th steps
        int swingOffset = (step16 % 2 == 1) ? 3 : 0;
        int tick = bar * seq.ticksPerBar() + step16 * 24 + swingOffset;
        tr.events.push_back({ tick, kBaseMidiNote + padIdx, vel, dur, padIdx });
    };

    for (int bar = 0; bar < 2; ++bar) {
        // Kicks (Pad 1 -> idx 0)
        addNote(tr1, bar, 0,  0, 118);
        addNote(tr1, bar, 7,  0, 96);
        addNote(tr1, bar, 10, 0, 114);
        if (bar == 1) addNote(tr1, bar, 14, 0, 92);

        // Snares (Pad 2 -> idx 1)
        addNote(tr1, bar, 4,  1, 115);
        addNote(tr1, bar, 12, 1, 120);

        // Hi-hats (Closed=idx 3, Open=idx 4)
        for (int s = 0; s < 16; s += 2) {
            if (bar == 1 && s == 14) {
                addNote(tr1, bar, s, 4, 88);
            } else {
                addNote(tr1, bar, s, 3, (s % 4 == 0) ? 94 : 68);
            }
        }
    }
    tr1.sortEvents();

    // Track 02: Rhodes Chords (Bank B: Cm7=12, Fm7=13, Gm7=14)
    auto& tr2 = seq.tracks[1];
    tr2.name = "Rhodes_Chp";
    tr2.type = TrackType::Drum;
    tr2.programIndex = 0;
    tr2.events.clear();
    addNote(tr2, 0, 0,  12, 95, 144);
    addNote(tr2, 0, 6,  12, 76, 72);
    addNote(tr2, 0, 12, 13, 92, 96);
    addNote(tr2, 1, 0,  13, 94, 144);
    addNote(tr2, 1, 10, 14, 88, 96);
    tr2.sortEvents();

    // Track 03: Sub Bass (Bank B: C=15, F=16, G=17)
    auto& tr3 = seq.tracks[2];
    tr3.name = "Sub_Bass";
    tr3.type = TrackType::Drum;
    tr3.programIndex = 0;
    tr3.events.clear();
    addNote(tr3, 0, 0,  15, 106, 96);
    addNote(tr3, 0, 10, 15, 100, 72);
    addNote(tr3, 1, 0,  16, 105, 96);
    addNote(tr3, 1, 10, 17, 102, 72);
    tr3.sortEvents();

    // Setup Song 01 with Sq:01
    songs_[0].steps = { { 0, 4 } };

    // Sq:02 — Trap_140 (140 BPM, Program 02: Kit02_808Trap)
    {
        auto& sq2 = sequences_[1];
        sq2.name = "Trap_140";
        sq2.numBars = 2;
        sq2.tsNum = 4;
        sq2.tsDen = 4;
        sq2.tempo = 140.0;
        sq2.loopEnabled = true;

        auto& td = sq2.tracks[0];
        td.name = "Trap_Drums";
        td.type = TrackType::Drum;
        td.programIndex = 1; // Kit02_808Trap
        td.events.clear();

        auto put = [&](SequencerTrack& tr, int bar, int step16, int padIdx, int vel, int dur = 24) {
            int tick = bar * sq2.ticksPerBar() + step16 * 24;
            tr.events.push_back({ tick, kBaseMidiNote + padIdx, vel, dur, padIdx });
        };

        for (int bar = 0; bar < 2; ++bar) {
            // 808 Sub (Pad 1=C, Pad 7=F, Pad 8=G)
            put(td, bar, 0,  bar == 0 ? 0 : 6, 122, 144);
            put(td, bar, 6,  bar == 0 ? 0 : 7, 114, 96);
            put(td, bar, 10, 0, 118, 96);
            // Trap Snare + Clap layered on beat 3 (step 8)
            put(td, bar, 8,  1, 120);
            put(td, bar, 8,  2, 108);
            // Rapid Trap Hi-Hats (Pad 4) + 32nd roll at end of bar 2
            for (int s = 0; s < 16; s += 2) put(td, bar, s, 3, (s % 4 == 0) ? 98 : 74);
            if (bar == 1) {
                for (int r = 0; r < 4; ++r)
                    td.events.push_back({ bar * sq2.ticksPerBar() + 14 * 24 + r * 12, kBaseMidiNote + 3, 92, 10, 3 });
            }
        }
        td.sortEvents();

        auto& tm = sq2.tracks[1];
        tm.name = "Dark_Bell";
        tm.type = TrackType::Drum;
        tm.programIndex = 1;
        tm.events.clear();
        put(tm, 0, 0, 8, 96, 192);
        put(tm, 1, 0, 8, 88, 192);
        tm.sortEvents();
    }

    // Sq:03 — House_124 (124 BPM, Program 03: Kit03_House909)
    {
        auto& sq3 = sequences_[2];
        sq3.name = "House_124";
        sq3.numBars = 2;
        sq3.tsNum = 4;
        sq3.tsDen = 4;
        sq3.tempo = 124.0;
        sq3.loopEnabled = true;

        auto& hd = sq3.tracks[0];
        hd.name = "909_Groove";
        hd.type = TrackType::Drum;
        hd.programIndex = 2; // Kit03_House909
        hd.events.clear();

        auto put = [&](SequencerTrack& tr, int bar, int step16, int padIdx, int vel, int dur = 24) {
            int tick = bar * sq3.ticksPerBar() + step16 * 24;
            tr.events.push_back({ tick, kBaseMidiNote + padIdx, vel, dur, padIdx });
        };

        for (int bar = 0; bar < 2; ++bar) {
            // Classic 4-on-the-floor 909 Kick (Pad 1) + Offbeat Open Hat (Pad 5) + Clap (Pad 3)
            for (int b = 0; b < 4; ++b) {
                put(hd, bar, b * 4,     0, 120);
                put(hd, bar, b * 4 + 2, 4, 96, 36);
            }
            put(hd, bar, 4,  2, 112);
            put(hd, bar, 12, 2, 116);
            // House Stabs (Pad 8, Pad 9)
            put(hd, bar, 0,  7, 94, 72);
            put(hd, bar, 6,  7, 86, 48);
            put(hd, bar, 14, 8, 90, 48);
        }
        hd.sortEvents();

        auto& hb = sq3.tracks[1];
        hb.name = "Acid_Bass";
        hb.type = TrackType::Drum;
        hb.programIndex = 2;
        hb.events.clear();
        for (int bar = 0; bar < 2; ++bar) {
            put(hb, bar, 0,  9,  108, 48);
            put(hb, bar, 3,  9,  94,  36);
            put(hb, bar, 8,  10, 105, 48);
            put(hb, bar, 11, 9,  92,  36);
        }
        hb.sortEvents();
    }
}

void SequencerEngine::setCurrentSequenceIndex(int idx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    currentSeq_ = std::clamp(idx, 0, kMaxSequences - 1);
    if (!playing_) {
        playheadTick_ = 0.0;
        lastProcessedTick_ = -1;
    }
}

void SequencerEngine::setCurrentTrackIndex(int idx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    currentTrack_ = std::clamp(idx, 0, kTracksPerSequence - 1);
}

void SequencerEngine::setCurrentSongIndex(int idx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    currentSong_ = std::clamp(idx, 0, kMaxSongs - 1);
    currentSongStep_ = 0;
    songStepRepeatCounter_ = 0;
}

double SequencerEngine::getTempo() const {
    return sequences_[static_cast<size_t>(currentSeq_)].tempo;
}

void SequencerEngine::setTempo(double bpm) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    sequences_[static_cast<size_t>(currentSeq_)].tempo = std::clamp(bpm, 30.0, 300.0);
}

void SequencerEngine::setCurrentTick(int tick) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    int maxT = std::max(1, currentSequence().totalTicks());
    playheadTick_ = static_cast<double>(std::clamp(tick, 0, maxT - 1));
    lastProcessedTick_ = static_cast<int>(playheadTick_) - 1;
}

void SequencerEngine::getBarBeatTick(int& bar, int& beat, int& tick) const {
    const auto& seq = currentSequence();
    int tpb = std::max(1, seq.ticksPerBeat());
    int tBar = std::max(1, seq.ticksPerBar());
    int cur = std::max(0, static_cast<int>(playheadTick_));
    bar  = (cur / tBar) + 1;
    int rem = cur % tBar;
    beat = (rem / tpb) + 1;
    tick = rem % tpb;
}

int SequencerEngine::getTotalEventCountUnlocked() const {
    int total = 0;
    for (const auto& s : sequences_) {
        for (const auto& t : s.tracks) total += static_cast<int>(t.events.size());
    }
    return total;
}

int SequencerEngine::getTotalEventCount() const {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    return getTotalEventCountUnlocked();
}

bool SequencerEngine::isBeatFlash() const {
    if (!playing_) return false;
    int tpb = std::max(1, currentSequence().ticksPerBeat());
    int inBeat = static_cast<int>(playheadTick_) % tpb;
    return inBeat < (tpb / 4);
}

void SequencerEngine::pushUndoSnapshot() {
    undoBackup_ = currentSequence();
    hasUndo_ = true;
    undoToggled_ = false;
}

bool SequencerEngine::undoOrRedo() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (!hasUndo_) return false;
    if (!undoToggled_) {
        redoBackup_ = currentSequence();
        currentSequence() = undoBackup_;
        undoToggled_ = true;
    } else {
        currentSequence() = redoBackup_;
        undoToggled_ = false;
    }
    return true;
}

void SequencerEngine::play(bool fromStart) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (recArmed_ || overdubArmed_) {
        bool isOvd = overdubArmed_;
        recArmed_ = false;
        overdubArmed_ = false;
        // Start recording!
        pushUndoSnapshot();
        if (!isOvd) {
            // REC clears current track on first pass (authentic MPC behavior!)
            currentSequence().tracks[static_cast<size_t>(currentTrack_)].events.clear();
        }
        recording_ = !isOvd;
        overdubbing_ = isOvd;
        if (fromStart) {
            playheadTick_ = 0.0;
            lastProcessedTick_ = -1;
        }
        if (metronome.countIn >= 1) {
            countInRemainingTicks_ = currentSequence().ticksPerBar();
        } else {
            countInRemainingTicks_ = 0;
        }
        playing_ = true;
        return;
    }

    if (songModeActive_) {
        auto& sg = currentSong();
        if (!sg.steps.empty()) {
            if (fromStart || currentSongStep_ >= static_cast<int>(sg.steps.size())) {
                currentSongStep_ = 0;
                songStepRepeatCounter_ = 0;
            }
            currentSeq_ = std::clamp(sg.steps[static_cast<size_t>(currentSongStep_)].sequenceIndex, 0, kMaxSequences - 1);
        }
    }

    if (fromStart) {
        playheadTick_ = 0.0;
        lastProcessedTick_ = -1;
    }
    if (metronome.countIn == 2) {
        countInRemainingTicks_ = currentSequence().ticksPerBar();
    } else {
        countInRemainingTicks_ = 0;
    }
    playing_ = true;
    recording_ = false;
    overdubbing_ = false;
}

void SequencerEngine::stop() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    playing_ = false;
    recording_ = false;
    overdubbing_ = false;
    recArmed_ = false;
    overdubArmed_ = false;
    countInRemainingTicks_ = 0;
    lastRepeatGridTick_ = -1;
    realTimeErasePads_.fill(false);

    // Flush any pending note-offs
    if (onRelease_) {
        for (const auto& p : pendingNoteOffs_) {
            onRelease_(p.trackIdx, p.programIdx, p.padIdx, p.midiNote, p.midiCh, p.isDrum);
        }
    }
    pendingNoteOffs_.clear();
}

void SequencerEngine::toggleRecArm() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (playing_) {
        // Punch-in / Punch-out during playback!
        if (recording_) {
            recording_ = false;
        } else {
            pushUndoSnapshot();
            recording_ = true;
            overdubbing_ = false;
        }
    } else {
        recArmed_ = !recArmed_;
        if (recArmed_) overdubArmed_ = false;
    }
}

void SequencerEngine::toggleOverdubArm() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (playing_) {
        if (overdubbing_) {
            overdubbing_ = false;
        } else {
            pushUndoSnapshot();
            overdubbing_ = true;
            recording_ = false;
        }
    } else {
        overdubArmed_ = !overdubArmed_;
        if (overdubArmed_) recArmed_ = false;
    }
}

void SequencerEngine::startRecord(bool overdub, bool fromStart) {
    {
        std::lock_guard<std::recursive_mutex> lock(seqMutex_);
        recArmed_ = !overdub;
        overdubArmed_ = overdub;
    }
    play(fromStart);
}

int SequencerEngine::quantizeTick(int rawTick, int totalTicks) const {
    if (timingCorrect.noteValue == TimingCorrectValue::Off) {
        int shifted = (rawTick + timingCorrect.shiftTimingTicks) % totalTicks;
        return (shifted < 0) ? shifted + totalTicks : shifted;
    }
    const int grid = timingCorrectTicks(timingCorrect.noteValue);
    int stepIdx = static_cast<int>(std::llround(static_cast<double>(rawTick) / grid));
    int qTick = stepIdx * grid;

    // Classic MPC Swing (50%..75%) delays odd-numbered 16th/8th grid steps!
    if ((timingCorrect.noteValue == TimingCorrectValue::Sixteenth ||
         timingCorrect.noteValue == TimingCorrectValue::Eighth) &&
        timingCorrect.swingPercent > 50 && (stepIdx % 2 == 1)) {
        double swingFrac = (std::clamp(timingCorrect.swingPercent, 50, 75) - 50) / 50.0; // 0.0..0.5 of a grid step
        qTick += static_cast<int>(std::llround(grid * swingFrac));
    }
    qTick += timingCorrect.shiftTimingTicks;
    qTick %= totalTicks;
    if (qTick < 0) qTick += totalTicks;
    return qTick;
}

void SequencerEngine::recordPadHit(int padIndex, int midiNote, int velocity) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (!playing_ || (!recording_ && !overdubbing_) || countInRemainingTicks_ > 0) return;
    if (getTotalEventCountUnlocked() >= kMaxSequencerEvents) return;

    auto& seq = currentSequence();
    auto& tr  = seq.tracks[static_cast<size_t>(currentTrack_)];
    int total = seq.totalTicks();
    int tick  = quantizeTick(static_cast<int>(playheadTick_), total);
    int dur   = std::max(8, timingCorrectTicks(timingCorrect.noteValue));

    // Avoid exact duplicate note at same tick
    for (auto& ev : tr.events) {
        if (ev.tick == tick && ev.padIndex == padIndex) {
            ev.velocity = velocity;
            return;
        }
    }
    tr.events.push_back({ tick, midiNote, std::clamp(velocity, 1, 127), dur, padIndex });
    tr.sortEvents();
}

void SequencerEngine::erasePadInRealTime(int padIndex, bool held) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (padIndex >= 0 && padIndex < kPadsPerProgram) {
        if (held && !realTimeErasePads_[static_cast<size_t>(padIndex)]) {
            pushUndoSnapshot();
            // Immediately erase any hit right under the current playhead (handles quick pad taps!)
            auto& seq = sequences_[static_cast<size_t>(currentSeq_)];
            const int totalTicks = std::max(1, seq.totalTicks());
            const int curTick = static_cast<int>(std::floor(playheadTick_)) % totalTicks;
            auto& activeTr = seq.tracks[static_cast<size_t>(currentTrack_)];
            activeTr.events.erase(
                std::remove_if(activeTr.events.begin(), activeTr.events.end(),
                               [&](const NoteEvent& ev) {
                                   if (ev.padIndex != padIndex) return false;
                                   int diff = std::abs(ev.tick - curTick);
                                   int dist = std::min(diff, totalTicks - diff);
                                   return dist <= 12;
                               }),
                activeTr.events.end());
        }
        realTimeErasePads_[static_cast<size_t>(padIndex)] = held;
    }
}

void SequencerEngine::clearAllRealTimeErasePads() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    realTimeErasePads_.fill(false);
}

void SequencerEngine::setNoteRepeatHeld(bool held) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    noteRepeatHeld_ = held;
    if (!held) lastRepeatGridTick_ = -1;
}

void SequencerEngine::setPadHeldForRepeat(int padIndex, int midiNote, int velocity, bool held) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (padIndex >= 0 && padIndex < kPadsPerProgram) {
        heldPads_[static_cast<size_t>(padIndex)] = { held, midiNote, std::clamp(velocity, 1, 127) };
    }
}

double SequencerEngine::tapTempo(double nowSeconds) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (!tapTimes_.empty() && (nowSeconds - tapTimes_.back()) > 2.2) {
        tapTimes_.clear();
    }
    tapTimes_.push_back(nowSeconds);
    while (tapTimes_.size() > 5) tapTimes_.pop_front();

    if (tapTimes_.size() >= 2) {
        double sum = 0.0;
        for (size_t i = 1; i < tapTimes_.size(); ++i) sum += (tapTimes_[i] - tapTimes_[i - 1]);
        double avg = sum / static_cast<double>(tapTimes_.size() - 1);
        if (avg > 0.15) {
            double bpm = std::clamp(60.0 / avg, 30.0, 300.0);
            bpm = std::round(bpm * 10.0) / 10.0;
            sequences_[static_cast<size_t>(currentSeq_)].tempo = bpm;
        }
    }
    return sequences_[static_cast<size_t>(currentSeq_)].tempo;
}

void SequencerEngine::stepLocate(int deltaSteps) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    int step = std::max(1, timingCorrectTicks(timingCorrect.noteValue));
    int total = currentSequence().totalTicks();
    int cur = static_cast<int>(playheadTick_);
    int next = std::clamp(((cur / step) + deltaSteps) * step, 0, total - 1);
    playheadTick_ = static_cast<double>(next);
    lastProcessedTick_ = next - 1;
}

void SequencerEngine::eventLocate(int deltaEvents) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    const auto& evs = currentSequence().tracks[static_cast<size_t>(currentTrack_)].events;
    if (evs.empty()) return;
    int cur = static_cast<int>(playheadTick_);
    if (deltaEvents > 0) {
        for (const auto& e : evs) {
            if (e.tick > cur) { playheadTick_ = e.tick; lastProcessedTick_ = e.tick - 1; return; }
        }
        playheadTick_ = evs.back().tick;
    } else {
        for (int i = static_cast<int>(evs.size()) - 1; i >= 0; --i) {
            if (evs[static_cast<size_t>(i)].tick < cur) {
                playheadTick_ = evs[static_cast<size_t>(i)].tick;
                lastProcessedTick_ = static_cast<int>(playheadTick_) - 1;
                return;
            }
        }
        playheadTick_ = evs.front().tick;
    }
}

void SequencerEngine::barLocate(int deltaBars) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    int tBar = currentSequence().ticksPerBar();
    int total = currentSequence().totalTicks();
    int bar = static_cast<int>(playheadTick_) / tBar;
    int next = std::clamp((bar + deltaBars) * tBar, 0, total - 1);
    playheadTick_ = static_cast<double>(next);
    lastProcessedTick_ = next - 1;
}

// ============================================================================
// SEQ EDIT Operations (Chapter 4 of MPC500 Manual)
// ============================================================================
void SequencerEngine::seqEditTranspose(int semitones) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    for (auto& ev : tr.events) {
        ev.note = std::clamp(ev.note + semitones, 0, 127);
        ev.padIndex = std::clamp(ev.padIndex + semitones, 0, kPadsPerProgram - 1);
    }
}

void SequencerEngine::seqEditShiftTiming(int deltaTicks) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    int total = currentSequence().totalTicks();
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    for (auto& ev : tr.events) {
        ev.tick = (ev.tick + deltaTicks) % total;
        if (ev.tick < 0) ev.tick += total;
    }
    tr.sortEvents();
}

void SequencerEngine::seqEditVelocityScale(int deltaVel) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    for (auto& ev : tr.events) ev.velocity = std::clamp(ev.velocity + deltaVel, 1, 127);
}

void SequencerEngine::seqEditDurationScale(int deltaTicks) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    for (auto& ev : tr.events) ev.duration = std::clamp(ev.duration + deltaTicks, 4, 1920);
}

void SequencerEngine::seqEditApplyTimingCorrect() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    int total = currentSequence().totalTicks();
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    for (auto& ev : tr.events) ev.tick = quantizeTick(ev.tick, total);
    tr.sortEvents();
}

void SequencerEngine::seqEditCopyTrack(int srcTrack, int dstTrack) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (srcTrack < 0 || srcTrack >= kTracksPerSequence || dstTrack < 0 || dstTrack >= kTracksPerSequence) return;
    pushUndoSnapshot();
    currentSequence().tracks[static_cast<size_t>(dstTrack)] = currentSequence().tracks[static_cast<size_t>(srcTrack)];
}

void SequencerEngine::seqEditClearTrack(int trackIdx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (trackIdx < 0 || trackIdx >= kTracksPerSequence) return;
    pushUndoSnapshot();
    currentSequence().tracks[static_cast<size_t>(trackIdx)].events.clear();
}

int SequencerEngine::seqEditEraseTrack(int trackIdx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (trackIdx < 0 || trackIdx >= kTracksPerSequence) return 0;
    auto& evs = currentSequence().tracks[static_cast<size_t>(trackIdx)].events;
    int removed = static_cast<int>(evs.size());
    if (removed > 0) {
        pushUndoSnapshot();
        evs.clear();
    }
    return removed;
}

int SequencerEngine::seqEditErasePadOnTrack(int trackIdx, int padIndex) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (trackIdx < 0 || trackIdx >= kTracksPerSequence) return 0;
    if (padIndex < 0 || padIndex >= kPadsPerProgram) return 0;
    auto& evs = currentSequence().tracks[static_cast<size_t>(trackIdx)].events;
    size_t before = evs.size();
    bool any = false;
    for (const auto& ev : evs) {
        if (ev.padIndex == padIndex) { any = true; break; }
    }
    if (!any) return 0;
    pushUndoSnapshot();
    evs.erase(std::remove_if(evs.begin(), evs.end(),
                             [padIndex](const NoteEvent& ev) { return ev.padIndex == padIndex; }),
              evs.end());
    return static_cast<int>(before - evs.size());
}

int SequencerEngine::seqEditEraseAllTracks() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    auto& seq = currentSequence();
    int total = 0;
    for (const auto& tr : seq.tracks) total += static_cast<int>(tr.events.size());
    if (total > 0) {
        pushUndoSnapshot();
        for (auto& tr : seq.tracks) tr.events.clear();
    }
    return total;
}

void SequencerEngine::seqEditCopyBars(int srcSeqIdx, int firstBar, int countBars, int dstSeqIdx, int afterBar) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (srcSeqIdx < 0 || srcSeqIdx >= kMaxSequences || dstSeqIdx < 0 || dstSeqIdx >= kMaxSequences) return;
    const auto& src = sequences_[static_cast<size_t>(srcSeqIdx)];
    auto& dst = sequences_[static_cast<size_t>(dstSeqIdx)];
    int tBar = src.ticksPerBar();
    int t0 = std::max(0, firstBar) * tBar;
    int t1 = t0 + std::max(1, countBars) * tBar;
    int insertTick = std::max(0, afterBar) * dst.ticksPerBar();
    dst.numBars = std::min(999, std::max(dst.numBars, afterBar + countBars));
    for (int t = 0; t < kTracksPerSequence; ++t) {
        for (const auto& ev : src.tracks[static_cast<size_t>(t)].events) {
            if (ev.tick >= t0 && ev.tick < t1) {
                NoteEvent copy = ev;
                copy.tick = insertTick + (ev.tick - t0);
                dst.tracks[static_cast<size_t>(t)].events.push_back(copy);
            }
        }
        dst.tracks[static_cast<size_t>(t)].sortEvents();
    }
}

void SequencerEngine::seqEditInsertBars(int beforeBar, int countBars) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    auto& seq = currentSequence();
    int tBar = seq.ticksPerBar();
    int splitTick = std::max(0, beforeBar) * tBar;
    int shift = std::max(1, countBars) * tBar;
    seq.numBars = std::min(999, seq.numBars + countBars);
    for (auto& tr : seq.tracks) {
        for (auto& ev : tr.events) {
            if (ev.tick >= splitTick) ev.tick += shift;
        }
    }
}

void SequencerEngine::seqEditDeleteBars(int firstBar, int countBars) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    auto& seq = currentSequence();
    if (seq.numBars <= 1) return;
    countBars = std::min(countBars, seq.numBars - 1);
    int tBar = seq.ticksPerBar();
    int t0 = std::max(0, firstBar) * tBar;
    int t1 = t0 + countBars * tBar;
    seq.numBars -= countBars;
    for (auto& tr : seq.tracks) {
        std::vector<NoteEvent> kept;
        for (auto ev : tr.events) {
            if (ev.tick < t0) kept.push_back(ev);
            else if (ev.tick >= t1) { ev.tick -= (t1 - t0); kept.push_back(ev); }
        }
        tr.events = std::move(kept);
    }
}

void SequencerEngine::seqEditCopySequence(int srcIdx, int dstIdx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (srcIdx < 0 || srcIdx >= kMaxSequences || dstIdx < 0 || dstIdx >= kMaxSequences) return;
    sequences_[static_cast<size_t>(dstIdx)] = sequences_[static_cast<size_t>(srcIdx)];
}

void SequencerEngine::seqEditDeleteSequence(int idx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (idx < 0 || idx >= kMaxSequences) return;
    sequences_[static_cast<size_t>(idx)] = Sequence();
    char buf[24];
    std::snprintf(buf, sizeof(buf), "Sequence%02d", idx + 1);
    sequences_[static_cast<size_t>(idx)].name = buf;
}

// ============================================================================
// STEP EDIT & SONG Mode Operations (Chapters 5 & 6)
// ============================================================================
void SequencerEngine::stepInsertNote(int padIndex, int midiNote, int velocity, int durationTicks) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    pushUndoSnapshot();
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    int tick = static_cast<int>(playheadTick_);
    tr.events.push_back({ tick, midiNote, std::clamp(velocity, 1, 127), std::max(4, durationTicks), padIndex });
    tr.sortEvents();
}

bool SequencerEngine::stepDeleteEventAtCursor() {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    auto& tr = currentSequence().tracks[static_cast<size_t>(currentTrack_)];
    int cur = static_cast<int>(playheadTick_);
    for (auto it = tr.events.begin(); it != tr.events.end(); ++it) {
        if (std::abs(it->tick - cur) <= 4) {
            pushUndoSnapshot();
            tr.events.erase(it);
            return true;
        }
    }
    return false;
}

void SequencerEngine::songAddStep(int songIdx, int seqIdx, int repeats) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (songIdx < 0 || songIdx >= kMaxSongs) return;
    auto& sg = songs_[static_cast<size_t>(songIdx)];
    if (static_cast<int>(sg.steps.size()) >= kMaxStepsPerSong) return;
    sg.steps.push_back({ std::clamp(seqIdx, 0, kMaxSequences - 1), std::clamp(repeats, 1, 99) });
}

void SequencerEngine::songDeleteStep(int songIdx, int stepIdx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (songIdx < 0 || songIdx >= kMaxSongs) return;
    auto& sg = songs_[static_cast<size_t>(songIdx)];
    if (stepIdx >= 0 && stepIdx < static_cast<int>(sg.steps.size())) {
        sg.steps.erase(sg.steps.begin() + stepIdx);
    }
}

bool SequencerEngine::convertSongToSequence(int songIdx, int targetSeqIdx) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);
    if (songIdx < 0 || songIdx >= kMaxSongs || targetSeqIdx < 0 || targetSeqIdx >= kMaxSequences) return false;
    const auto& sg = songs_[static_cast<size_t>(songIdx)];
    if (sg.steps.empty()) return false;

    Sequence out;
    out.name = sg.name + "_SEQ";
    out.numBars = 0;
    out.tempo = sequences_[static_cast<size_t>(sg.steps[0].sequenceIndex)].tempo;
    int cursorTick = 0;

    for (const auto& step : sg.steps) {
        const auto& src = sequences_[static_cast<size_t>(step.sequenceIndex)];
        int lenTicks = src.totalTicks();
        for (int rep = 0; rep < step.repeats; ++rep) {
            if (out.numBars + src.numBars > 999) break;
            for (int t = 0; t < kTracksPerSequence; ++t) {
                if (out.tracks[static_cast<size_t>(t)].events.empty() && !src.tracks[static_cast<size_t>(t)].events.empty()) {
                    out.tracks[static_cast<size_t>(t)].programIndex = src.tracks[static_cast<size_t>(t)].programIndex;
                    out.tracks[static_cast<size_t>(t)].midiChannel  = src.tracks[static_cast<size_t>(t)].midiChannel;
                    out.tracks[static_cast<size_t>(t)].type         = src.tracks[static_cast<size_t>(t)].type;
                }
                for (const auto& ev : src.tracks[static_cast<size_t>(t)].events) {
                    NoteEvent copy = ev;
                    copy.tick += cursorTick;
                    out.tracks[static_cast<size_t>(t)].events.push_back(copy);
                }
            }
            out.numBars += src.numBars;
            cursorTick += lenTicks;
        }
    }
    if (out.numBars == 0) out.numBars = 1;
    for (auto& tr : out.tracks) tr.sortEvents();
    sequences_[static_cast<size_t>(targetSeqIdx)] = std::move(out);
    return true;
}

// ============================================================================
// Click Synthesis & Audio-Rate 96 PPQ Clock Engine
// ============================================================================
void SequencerEngine::triggerClick(bool accented) {
    clickFreq_ = accented ? 1760.0 : 1120.0;
    clickAmp_  = accented ? 0.55f * metronome.volume : 0.34f * metronome.volume;
    clickSamplesLeft_ = static_cast<int>(sampleRate_ * 0.022);
    clickPhase_ = 0.0;
}

void SequencerEngine::scheduleNoteOff(int trackIdx, int programIdx, int padIdx,
                                      int midiNote, int midiCh, bool isDrum, int offTick) {
    pendingNoteOffs_.push_back({ offTick, trackIdx, programIdx, padIdx, midiNote, midiCh, isDrum });
}

void SequencerEngine::processBlock(float* clickOutL, float* clickOutR, int numSamples,
                                   double hostBpm, bool hostPlaying, bool useHostSync) {
    std::lock_guard<std::recursive_mutex> lock(seqMutex_);

    if (useHostSync && hostBpm >= 30.0 && hostBpm <= 300.0) {
        sequences_[static_cast<size_t>(currentSeq_)].tempo = hostBpm;
        if (hostPlaying && !playing_) {
            playing_ = true;
            lastProcessedTick_ = static_cast<int>(playheadTick_) - 1;
        } else if (!hostPlaying && playing_ && syncMode == SyncMode::HostSync) {
            playing_ = false;
        }
    }

    auto& seq = currentSequence();
    const double ticksPerSec = (seq.tempo / 60.0) * kPpq;
    const double ticksPerSample = ticksPerSec / std::max(8000.0, sampleRate_);
    const int totalTicks = std::max(1, seq.totalTicks());
    const int tpb = std::max(1, seq.ticksPerBeat());
    const int tBar = std::max(1, seq.ticksPerBar());
    const int clickDiv = (metronome.rate == 0) ? tpb : ((metronome.rate == 1) ? std::max(1, tpb / 2) : std::max(1, tpb / 4));

    for (int i = 0; i < numSamples; ++i) {
        if (playing_) {
            if (countInRemainingTicks_ > 0) {
                int prevInt = static_cast<int>(playheadTick_);
                playheadTick_ += ticksPerSample;
                int curInt = static_cast<int>(playheadTick_);
                if (curInt != prevInt) {
                    if (countInRemainingTicks_ % tpb == 0) {
                        triggerClick(countInRemainingTicks_ == tBar);
                    }
                    --countInRemainingTicks_;
                    if (countInRemainingTicks_ <= 0) {
                        playheadTick_ = 0.0;
                        lastProcessedTick_ = -1;
                    }
                }
            } else {
                int curTick = static_cast<int>(playheadTick_);
                if (curTick != lastProcessedTick_) {
                    lastProcessedTick_ = curTick;

                    // 1. Metronome Click
                    bool clickOn = (recording_ || overdubbing_) ? metronome.inRecord : metronome.inPlay;
                    if (clickOn && (curTick % clickDiv == 0)) {
                        triggerClick((curTick % tBar) == 0);
                    }

                    // 2. Real-time Erase (ERASE + PAD held during playback/record)
                    {
                        auto& activeTr = seq.tracks[static_cast<size_t>(currentTrack_)];
                        for (int p = 0; p < kPadsPerProgram; ++p) {
                            if (realTimeErasePads_[static_cast<size_t>(p)]) {
                                activeTr.events.erase(
                                    std::remove_if(activeTr.events.begin(), activeTr.events.end(),
                                                   [&](const NoteEvent& ev) {
                                                       if (ev.padIndex != p) return false;
                                                       int diff = std::abs(ev.tick - curTick);
                                                       int dist = std::min(diff, totalTicks - diff);
                                                       return dist <= 6;
                                                   }),
                                    activeTr.events.end());
                            }
                        }
                    }

                    // 3. Pending Note-Offs
                    for (auto it = pendingNoteOffs_.begin(); it != pendingNoteOffs_.end(); ) {
                        if (it->offTick == curTick) {
                            if (onRelease_) {
                                onRelease_(it->trackIdx, it->programIdx, it->padIdx, it->midiNote, it->midiCh, it->isDrum);
                            }
                            it = pendingNoteOffs_.erase(it);
                        } else {
                            ++it;
                        }
                    }

                    // 4. Trigger Track Events at curTick
                    if (onTrigger_) {
                        for (int t = 0; t < kTracksPerSequence; ++t) {
                            const auto& tr = seq.tracks[static_cast<size_t>(t)];
                            if (tr.muted || tr.events.empty()) continue;
                            for (const auto& ev : tr.events) {
                                if (ev.tick == curTick) {
                                    onTrigger_(t, tr.programIndex, ev.padIndex, ev.note, ev.velocity,
                                               tr.midiChannel, tr.type == TrackType::Drum);
                                    int offT = (curTick + std::max(4, ev.duration)) % totalTicks;
                                    scheduleNoteOff(t, tr.programIndex, ev.padIndex, ev.note, tr.midiChannel,
                                                    tr.type == TrackType::Drum, offT);
                                }
                            }
                        }
                    }

                    // 5. Note Repeat (locked to Timing Correct rate & Swing!)
                    if (noteRepeatHeld_) {
                        int grid = std::max(8, timingCorrectTicks(timingCorrect.noteValue));
                        int stepNum = curTick / grid;
                        int swingShift = (timingCorrect.swingPercent > 50 && (stepNum % 2 == 1))
                                             ? static_cast<int>(std::llround(grid * (timingCorrect.swingPercent - 50) / 50.0))
                                             : 0;
                        int targetTick = stepNum * grid + swingShift;
                        if (curTick == targetTick && curTick != lastRepeatGridTick_) {
                            lastRepeatGridTick_ = curTick;
                            const auto& tr = seq.tracks[static_cast<size_t>(currentTrack_)];
                            for (int p = 0; p < kPadsPerProgram; ++p) {
                                if (heldPads_[static_cast<size_t>(p)].held) {
                                    int vel = heldPads_[static_cast<size_t>(p)].velocity;
                                    int note = heldPads_[static_cast<size_t>(p)].midiNote;
                                    if (onTrigger_) {
                                        onTrigger_(currentTrack_, tr.programIndex, p, note, vel,
                                                   tr.midiChannel, tr.type == TrackType::Drum);
                                    }
                                    if (recording_ || overdubbing_) {
                                        auto& activeTr = seq.tracks[static_cast<size_t>(currentTrack_)];
                                        activeTr.events.push_back({ curTick, note, vel, grid, p });
                                        activeTr.sortEvents();
                                    }
                                }
                            }
                        }
                    }
                }

                // Advance playhead
                playheadTick_ += ticksPerSample;
                if (playheadTick_ >= totalTicks) {
                    if (songModeActive_) {
                        auto& sg = currentSong();
                        if (!sg.steps.empty() && currentSongStep_ < static_cast<int>(sg.steps.size())) {
                            ++songStepRepeatCounter_;
                            if (songStepRepeatCounter_ >= sg.steps[static_cast<size_t>(currentSongStep_)].repeats) {
                                songStepRepeatCounter_ = 0;
                                ++currentSongStep_;
                                if (currentSongStep_ >= static_cast<int>(sg.steps.size())) {
                                    currentSongStep_ = 0;
                                    playing_ = false;
                                } else {
                                    currentSeq_ = std::clamp(sg.steps[static_cast<size_t>(currentSongStep_)].sequenceIndex,
                                                             0, kMaxSequences - 1);
                                }
                            }
                            playheadTick_ = 0.0;
                            lastProcessedTick_ = -1;
                        } else {
                            playheadTick_ = 0.0;
                            playing_ = false;
                        }
                    } else if (seq.loopEnabled) {
                        playheadTick_ -= totalTicks;
                        lastProcessedTick_ = -1;
                        // MPC classic behavior: after 1st REC pass completes, automatically switch to OVERDUB!
                        if (recording_) {
                            recording_ = false;
                            overdubbing_ = true;
                        }
                    } else {
                        playheadTick_ = 0.0;
                        lastProcessedTick_ = -1;
                        playing_ = false;
                        recording_ = false;
                        overdubbing_ = false;
                    }
                }
            }
        }

        // Render Metronome Click audio
        if (clickSamplesLeft_ > 0) {
            float env = static_cast<float>(clickSamplesLeft_) / static_cast<float>(sampleRate_ * 0.022);
            float sample = static_cast<float>(std::sin(clickPhase_)) * clickAmp_ * env * env;
            clickPhase_ += kTwoPiSeq * clickFreq_ / sampleRate_;
            --clickSamplesLeft_;
            if (clickOutL) clickOutL[i] += sample;
            if (clickOutR) clickOutR[i] += sample;
        }
    }
}

} // namespace gs2xll
