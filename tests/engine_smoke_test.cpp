#include "Engine/SampleMemory.h"
#include "Engine/ProgramModel.h"
#include "Engine/VoiceEngine.h"
#include "Engine/EffectsEngine.h"
#include "Engine/SequencerEngine.h"
#include "Engine/MpcFileFormat.h"
#include "Engine/MpcOsController.h"
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace gs2xll;

static bool isFiniteBuf(const std::vector<float>& v) {
    for (float s : v) if (!std::isfinite(s)) return false;
    return true;
}

static float peakAbs(const std::vector<float>& v) {
    float p = 0.0f;
    for (float s : v) p = std::max(p, std::abs(s));
    return p;
}

int main() {
    std::cout << "[GS-2XLL] Running hardware emulation verification suite...\n";

    auto checkInit = [](bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[GS-2XLL] TEST FAILED: " << msg << "\n";
            std::exit(1);
        }
    };

    SampleMemory mem;
    checkInit(mem.getNumSamples() == 0, "SampleMemory starts completely clean (0 samples)");
    checkInit(mem.isExpandedRam128MB(), "128MB EXM128 active");
    mem.setExpandedRam128MB(false);
    checkInit(mem.totalRamBytes() == kRamStandardBytes, "16MB RAM toggle");
    mem.setExpandedRam128MB(true);
    checkInit(mem.totalRamBytes() == kRamExpandedBytes, "128MB RAM toggle");

    VoiceEngine voice(mem);
    voice.prepare(44100.0);

    EffectsEngine fx;
    fx.prepare(44100.0);

    SequencerEngine seq;
    seq.prepare(44100.0);

    MpcOsController os(mem, voice, fx, seq);

    // 0. Verify 100% Clean Zero-Preset Startup (empty RAM, empty pads, blank Sequence01 @ 120 BPM)
    checkInit(mem.getNumSamples() == 0, "Clean startup has 0 samples in RAM");
    checkInit(seq.getTotalEventCount() == 0, "Clean startup has 0 sequence events");
    checkInit(seq.currentSequence().name == "Sequence01", "Clean startup Sequence01");
    checkInit(std::abs(seq.getTempo() - 120.0) < 0.01, "Clean startup 120 BPM");
    checkInit(os.currentProgram().name == "Program01", "Clean startup Program01");
    checkInit(os.currentProgram().pads[0].layers[0].sampleIndex == -1, "Clean startup empty Pad A01");
    auto cleanLcd = os.buildLcdState();
    checkInit(cleanLcd.line1.size() == 16 && cleanLcd.line2.size() == 16, "Clean startup LCD 2x16");
    std::cout << "  Clean Startup L1: [" << cleanLcd.line1 << "] L2: [" << cleanLcd.line2 << "]\n";
    // Exercise empty pads & all 12 hardware modes safely with 0 samples in RAM
    os.onPadPressed(0, 100);
    os.onPadReleased(0);
    for (int p = 0; p < 12; ++p) {
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(p, 100);
        os.onPadReleased(p);
        auto st = os.buildLcdState();
        checkInit(st.line1.size() == 16 && st.line2.size() == 16, "Empty-RAM mode LCD 2x16");
    }
    os.onButtonPressed(HardwareButton::Sequence);

    // Now load test fixture bank to exercise 32-voice DSP, FX, PGM, Bounce, ERASE & RAM Delete tests
    os.initializeFactoryDefaults();
    checkInit(mem.getNumSamples() == 48, "Test fixture bank loaded 48 samples");

    // 1. Verify Main LCD Screen matches classic MPC500 2x16 format
    auto lcd = os.buildLcdState();
    checkInit(lcd.line1.size() == 16 && lcd.line2.size() == 16, "Main LCD 2x16");
    std::cout << "  Fixture Main L1: [" << lcd.line1 << "] L2: [" << lcd.line2 << "]\n";

    // 2. Verify MODE + PAD 1..12 jumps through all 12 hardware modes cleanly
    for (int p = 0; p < 12; ++p) {
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(p, 100);
        os.onPadReleased(p);
        auto st = os.buildLcdState();
        checkInit(st.line1.size() == 16 && st.line2.size() == 16, "Mode LCD 2x16");
    }
    os.onButtonPressed(HardwareButton::Sequence);

    // 3. Trigger Pads, 12 Levels, Full Level, Q-Link and render 32-voice stereo audio
    const int N = 512;
    std::vector<float> dryL(N, 0.0f), dryR(N, 0.0f), fx1L(N, 0.0f), fx1R(N, 0.0f), fx2L(N, 0.0f), fx2R(N, 0.0f);

    os.onPadPressed(0, 120); // Kick
    os.onPadPressed(1, 110); // Snare
    os.onPadPressed(4, 100); // Open Hat (Mute Group 1)
    assert(voice.getActiveVoiceCount() >= 3);

    os.onPadPressed(3, 100); // Closed Hat (Mute Group 1 -> chokes Open Hat!)
    voice.renderBlock(dryL.data(), dryR.data(), fx1L.data(), fx1R.data(), fx2L.data(), fx2R.data(),
                      N, os.currentProgram(), os.getCurrentProgramIndex());
    assert(isFiniteBuf(dryL) && isFiniteBuf(dryR));
    assert(peakAbs(dryL) > 0.05f);
    std::cout << "  32-Voice Sampler Render Peak: " << peakAbs(dryL) << "\n";

    // 4. Test ALL 10 MPC500 Effect Types + Master EQ & Master Compressor
    fx.master.eqEnabled = true;
    fx.master.eqLowGain = 3;
    fx.master.compEnabled = true;
    fx.fx1ToFx2Send = 30;
    for (int e = 0; e < static_cast<int>(EffectType::Count); ++e) {
        fx.fx1.type = static_cast<EffectType>(e);
        fx.fx2.type = static_cast<EffectType>((e + 3) % static_cast<int>(EffectType::Count));
        fx.fx1.tempoSync = (e % 2 == 0);
        std::vector<float> mL = dryL, mR = dryR, f1L = dryL, f1R = dryR, f2L = dryL, f2R = dryR;
        fx.process(mL.data(), mR.data(), f1L.data(), f1R.data(), f2L.data(), f2R.data(), N, 120.0, 0.8f);
        assert(isFiniteBuf(mL) && isFiniteBuf(mR));
    }
    std::cout << "  All 10 Stereo Multi-FX + Master EQ/Comp passed NaN-free.\n";

    // 5. Test TRIM DSP operations (Copy, Normalize, Reverse, Discard, Extract, TimeStretch)
    int copyIdx = mem.copySample(0, "KICK_TEST");
    assert(copyIdx >= 0);
    assert(mem.trimNormalize(copyIdx));
    assert(mem.trimReverse(copyIdx));
    assert(mem.trimTimeStretch(copyIdx, 1.10));
    mem.setTrimPoints(copyIdx, 100, 4000, 500, true);
    int extIdx = mem.trimExtract(copyIdx, "KICK_EXT");
    assert(extIdx >= 0);
    assert(mem.trimDiscard(copyIdx));

    // 6. Test 16-bit WAV export & re-import round-trip
    juce::File tmpWav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("gs2xll_test.wav");
    assert(mem.saveSampleToWav(extIdx, tmpWav));
    int loadedIdx = mem.loadAudioFile(tmpWav);
    assert(loadedIdx >= 0);
    tmpWav.deleteFile();
    std::cout << "  TRIM DSP + 16-bit/44.1kHz WAV round-trip passed.\n";

    // 7. Test Sequencer 96 PPQ playback, Song -> Sequence conversion, Undo/Redo
    seq.play(true);
    std::vector<float> clkL(2048, 0.0f), clkR(2048, 0.0f);
    for (int blk = 0; blk < 20; ++blk) {
        seq.processBlock(clkL.data(), clkR.data(), 2048, 92.0, true, false);
    }
    assert(seq.getCurrentTick() > 0);
    seq.stop();
    assert(seq.convertSongToSequence(0, 1));
    seq.seqEditTranspose(2);
    assert(seq.undoOrRedo());
    std::cout << "  Sequencer 96 PPQ, Song->Seq, Seq Edit, Undo/Redo passed.\n";

    // 8. Test Akai MPC500/MPC1000 .PGM binary (exact 10,756 bytes) & 96 PPQ .MID/.SEQ round-trip
    {
        juce::File tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("gs2xll_pgm_test");
        tmpDir.createDirectory();
        juce::File pgmFile = tmpDir.getChildFile("KIT01.PGM");

        auto& origProg = os.currentProgram();
        origProg.pads[0].filterCutoff = 68;
        origProg.pads[0].filterReso   = 35;
        origProg.pads[3].muteGroup    = 1;
        origProg.pads[1].fxBus        = FxBusSend::Fx2;
        origProg.pads[1].fxSendLevel  = 42;

        std::string status;
        assert(MpcFileFormat::savePgmFile(pgmFile, origProg, mem, true, status));
        assert(static_cast<size_t>(pgmFile.getSize()) == MpcFileFormat::kPgmFileSize);

        SampleMemory freshMem;
        DrumProgram reloadedProg;
        assert(MpcFileFormat::loadPgmFile(pgmFile, reloadedProg, freshMem, status));
        assert(reloadedProg.pads[0].filterCutoff == 68);
        assert(reloadedProg.pads[0].filterReso   == 35);
        assert(reloadedProg.pads[3].muteGroup    == 1);
        assert(reloadedProg.pads[1].fxBus        == FxBusSend::Fx2);
        assert(reloadedProg.pads[1].fxSendLevel  == 42);
        assert(reloadedProg.pads[0].layers[0].sampleIndex >= 0);

        juce::File seqFile = tmpDir.getChildFile("BOOMBAP.MID");
        assert(MpcFileFormat::saveSequenceFile(seqFile, seq.currentSequence(), status));
        Sequence reloadedSeq;
        assert(MpcFileFormat::loadSequenceFile(seqFile, reloadedSeq, status));
        assert(std::abs(reloadedSeq.tempo - 92.0) < 0.2);
        assert(reloadedSeq.tracks[0].events.size() == seq.currentSequence().tracks[0].events.size());
        tmpDir.deleteRecursively();
        std::cout << "  Akai .PGM (10,756B + WAVs) & 96 PPQ .MID/.SEQ round-trip passed.\n";
    }

    // 9. Regression test: exact user repro (PAD -> PLAY -> REC -> PAD hit during recording!)
    {
        os.onPadPressed(0, 110);
        os.onPadReleased(0);
        os.onButtonPressed(HardwareButton::Play);
        os.onButtonPressed(HardwareButton::Rec);
        assert(seq.isPlaying() && seq.isRecording());

        // Advance audio clock and hit pads while recording
        std::vector<float> recClkL(512, 0.0f), recClkR(512, 0.0f);
        seq.processBlock(recClkL.data(), recClkR.data(), 512, 92.0, true, false);
        os.onPadPressed(0, 118);
        os.onPadReleased(0);
        seq.processBlock(recClkL.data(), recClkR.data(), 512, 92.0, true, false);
        os.onPadPressed(1, 105);
        os.onPadReleased(1);

        // Also test Overdub punch-in + pad hit
        os.onButtonPressed(HardwareButton::Overdub);
        assert(seq.isOverdubbing());
        os.onPadPressed(3, 96);
        os.onPadReleased(3);
        os.onButtonPressed(HardwareButton::Stop);
        assert(!seq.isPlaying());
        std::cout << "  Live Recording (PAD -> PLAY -> REC -> PAD & OVERDUB) passed.\n";
    }

    // 10. Verify 4 Factory Programs, 3 Factory Sequences, Offline BOUNCE WAV, and AUDIO/ASIO trigger
    auto check = [](bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[GS-2XLL] TEST FAILED: " << msg << "\n";
            std::exit(1);
        }
    };
    {
        check(os.getProgram(0).name == "Kit01_BoomBap", "Kit01_BoomBap name");
        check(os.getProgram(1).name == "Kit02_808Trap", "Kit02_808Trap name");
        check(os.getProgram(2).name == "Kit03_House909", "Kit03_House909 name");
        check(os.getProgram(3).name == "Kit04_LoFiMPC", "Kit04_LoFiMPC name");

        seq.setCurrentSequenceIndex(0);
        check(!seq.currentSequence().tracks[0].events.empty(), "Seq 0 events");
        seq.setCurrentSequenceIndex(1);
        check(!seq.currentSequence().tracks[0].events.empty(), "Seq 1 events");
        seq.setCurrentSequenceIndex(2);
        check(!seq.currentSequence().tracks[0].events.empty(), "Seq 2 events");
        seq.setCurrentSequenceIndex(0);

        juce::File bounceWav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("gs2xll_bounce_test.wav");
        check(os.bounceCurrentSequenceToWav(bounceWav), "bounceCurrentSequenceToWav");
        check(bounceWav.existsAsFile() && bounceWav.getSize() > 100000, "bounce WAV exists & size");
        int bouncedIdx = mem.loadAudioFile(bounceWav);
        check(bouncedIdx >= 0, "reload bounce WAV");
        auto bouncedSample = mem.getSample(bouncedIdx);
        check(bouncedSample != nullptr && bouncedSample->left.size() > 44100, "bounce WAV frames");
        check(peakAbs(bouncedSample->left) > 0.05f, "bounce WAV non-silent");
        bounceWav.deleteFile();

        bool audioDialogOpened = false;
        os.setAudioSettingsCallback([&audioDialogOpened]() { audioDialogOpened = true; });
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(7, 100); // PAD 8 = OTHER
        os.onPadReleased(7);
        for (int i = 0; i < 4; ++i) os.onButtonPressed(HardwareButton::CursorRight); // Field 4 = AUDIO/ASIO
        os.onButtonPressed(HardwareButton::TwelveLevels); // 12 LEVELS / DO IT button!
        check(audioDialogOpened, "AUDIO/ASIO dialog triggered by 12 LEVELS / DO IT");
        os.setAudioSettingsCallback(nullptr);
        os.onButtonPressed(HardwareButton::Sequence);
        std::cout << "  4 Factory Kits, 3 Demo Seqs, Offline BOUNCE WAV & AUDIO/ASIO passed.\n";
    }

    // 11. Verify ERASE (Stopped Pad-Only, SHIFT+UNDO, Real-Time Mouse-Latched ERASE, Track Clear)
    {
        auto countPadEvents = [&](int padIdx) {
            int c = 0;
            for (const auto& ev : seq.currentSequence().tracks[0].events) {
                if (ev.padIndex == padIdx) ++c;
            }
            return c;
        };

        seq.setCurrentSequenceIndex(0);
        seq.setCurrentTrackIndex(0);
        int kicksBefore = countPadEvents(0);
        int snaresBefore = countPadEvents(1);
        check(kicksBefore > 0 && snaresBefore > 0, "Initial BoomBap kicks & snares exist");

        // 11a. Stopped ERASE -> Hit Pad 0 (Kick) -> Confirm with 12 LEVELS (DO IT)
        os.onButtonPressed(HardwareButton::EraseUndo);
        os.onButtonReleased(HardwareButton::EraseUndo);
        check(os.getMode() == OperatingMode::EraseScreen, "Entered EraseScreen when stopped");
        os.onPadPressed(0, 100);
        os.onPadReleased(0);
        os.onButtonPressed(HardwareButton::TwelveLevels); // DO IT
        check(countPadEvents(0) == 0, "Pad 0 (Kick) hits erased");
        check(countPadEvents(1) == snaresBefore, "Pad 1 (Snare) hits preserved");

        // 11b. Single-mouse SHIFT latch + ERASE/UNDO restores Kicks!
        os.onButtonPressed(HardwareButton::Shift);
        os.onButtonReleased(HardwareButton::Shift);
        os.onButtonPressed(HardwareButton::EraseUndo);
        os.onButtonReleased(HardwareButton::EraseUndo);
        check(countPadEvents(0) == kicksBefore, "SHIFT+UNDO restored Kick hits");

        // 11c. Real-time ERASE while playing (single-mouse latch!)
        os.onButtonPressed(HardwareButton::PlayStart);
        os.onButtonPressed(HardwareButton::EraseUndo);
        os.onButtonReleased(HardwareButton::EraseUndo); // Mouse released before moving to pad!
        check(os.buildLedState().eraseActive, "ERASE LED latched active while playing");
        os.onPadPressed(0, 100); // Hold Kick pad while sequencer sweeps 2 full bars
        std::vector<float> tmpL(1024, 0.0f), tmpR(1024, 0.0f);
        for (int blk = 0; blk < 260; ++blk) {
            seq.processBlock(tmpL.data(), tmpR.data(), 1024, 92.0, true, false);
        }
        os.onPadReleased(0);
        os.onButtonPressed(HardwareButton::Stop);
        check(!os.buildLedState().eraseActive, "ERASE LED cleared on STOP");
        check(countPadEvents(0) == 0, "Real-time ERASE wiped all Pad 0 hits");
        check(countPadEvents(1) == snaresBefore, "Real-time ERASE preserved Pad 1 hits");

        // 11d. Stopped ERASE -> Track All (confirmed with Enter / triggerDoIt)
        os.onButtonPressed(HardwareButton::EraseUndo);
        os.onButtonReleased(HardwareButton::EraseUndo);
        os.triggerDoIt();
        check(seq.currentSequence().tracks[0].events.empty(), "Track 0 cleared via ERASE -> DO IT");
        std::cout << "  ERASE (Pad-Only, SHIFT+UNDO, Live Real-Time Latch, Track Clear) passed.\n";
    }

    // 12. Verify PC AUDIO (WASAPI Loopback) Recording + Authentic MPC500 RAM-First KEEP / RETRY Flow
    {
        const int pad11OrigSample = os.currentProgram().pads[11].layers[0].sampleIndex;
        const int countBeforeRec  = mem.getNumSamples();
        os.setSelectedPadGlobal(11); // Pad A12 (must NOT be overwritten by default!)
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(3, 100); // PAD 4 = RECORD
        os.onPadReleased(3);
        check(os.getMode() == OperatingMode::Record, "Entered RECORD mode");
        auto recLcd = os.buildLcdState();
        check(recLcd.line1.find("PC AUD") != std::string::npos, "RECORD defaults to PC AUD loopback");

        // 12a. First take -> STOP -> KEEP/RETRY screen -> CANCEL (RETRY) discards take from RAM!
        os.onButtonPressed(HardwareButton::TwelveLevels); // Arm
        const int lbFrames = 24000;
        std::vector<float> lbL(lbFrames, 0.0f), lbR(lbFrames, 0.0f);
        for (int i = 0; i < lbFrames; ++i) {
            lbL[static_cast<size_t>(i)] = 0.55f * std::sin(2.0f * 3.14159265f * 440.0f * i / 48000.0f);
            lbR[static_cast<size_t>(i)] = 0.45f * std::sin(2.0f * 3.14159265f * 660.0f * i / 48000.0f);
        }
        mem.processLoopbackAudio(lbL.data(), lbR.data(), lbFrames, os.getRecGainLinear(), 48000.0);
        check(mem.isRecording(), "Threshold auto-triggered PC AUDIO recording");
        check(std::abs(mem.getRecordedSeconds() - 0.5f) < 0.05f, "Recorded ~0.5s at 48 kHz");

        os.onButtonPressed(HardwareButton::Stop);
        check(os.getMode() == OperatingMode::RecordKeep, "STOP enters authentic MPC500 KEEP / RETRY screen");
        auto keepLcd = os.buildLcdState();
        check(keepLcd.line2.find("Pad:OFF") != std::string::npos, "KEEP defaults to Pad:OFF (RAM only)");
        check(os.currentProgram().pads[11].layers[0].sampleIndex == pad11OrigSample, "Pad A12 untouched before KEEP");

        // Press CANCEL (FULL LEVEL) -> RETRY discards take from RAM and returns to RECORD
        os.onButtonPressed(HardwareButton::FullLevel);
        check(os.getMode() == OperatingMode::Record, "CANCEL (RETRY) returns to RECORD");
        check(mem.getNumSamples() == countBeforeRec, "RETRY discarded bad take from RAM");

        // 12b. Second take: stream 50 x 10ms (480-frame) 48kHz packets interleaved with idle polls -> ZERO chop/gaps!
        os.onButtonPressed(HardwareButton::TwelveLevels); // Arm
        for (int pkt = 0; pkt < 50; ++pkt) {
            mem.processLoopbackAudio(nullptr, nullptr, 0, os.getRecGainLinear(), 48000.0); // idle poll
            mem.processLoopbackAudio(lbL.data() + pkt * 480, lbR.data() + pkt * 480, 480, os.getRecGainLinear(), 48000.0);
        }
        os.onButtonPressed(HardwareButton::Stop);
        check(os.getMode() == OperatingMode::RecordKeep, "Second take enters KEEP / RETRY");
        os.onButtonPressed(HardwareButton::TwelveLevels); // DO IT -> KEEP in RAM only!
        check(os.getMode() == OperatingMode::Trim, "KEEP enters TRIM on new RAM sample");
        check(mem.getNumSamples() == countBeforeRec + 1, "Kept sample stored in RAM");
        check(os.currentProgram().pads[11].layers[0].sampleIndex == pad11OrigSample, "Pad A12 still untouched (RAM-only KEEP)");

        auto recSmp = mem.getSample(mem.getNumSamples() - 1);
        check(recSmp != nullptr && recSmp->isStereo, "Committed PC AUDIO sample is stereo");
        check(std::abs(static_cast<int>(recSmp->left.size()) - 22050) < 64, "Resampled 48kHz -> 44.1kHz accurately");
        check(peakAbs(recSmp->left) > 0.35f && peakAbs(recSmp->right) > 0.30f, "Recorded stereo peaks valid");
        // Verify ZERO silent dropouts across every 256-sample window (regression test for choppy recording bug!)
        for (size_t off = 256; off + 256 < recSmp->left.size(); off += 256) {
            float winPeak = 0.0f;
            for (size_t k = 0; k < 256; ++k) winPeak = std::max(winPeak, std::abs(recSmp->left[off + k]));
            check(winPeak > 0.35f, "Zero silent gaps/chop in recorded PC AUDIO waveform");
        }
        std::cout << "  PC AUDIO + MPC500 RAM-First KEEP / RETRY (gapless 48kHz -> 44.1kHz) passed.\n";
    }

    // 13. Verify Permanent RAM Delete, Index Remapping Across Programs, Clear Pad & Purge Unused RAM
    {
        const int countBefore = mem.getNumSamples();
        const size_t ramBefore = mem.usedRamBytes();
        // Record name of sample currently on Pad A02 (index 1) so we verify remapping keeps it identical!
        const int pad1IdxBefore = os.currentProgram().pads[1].layers[0].sampleIndex;
        auto pad1SmpBefore = mem.getSample(pad1IdxBefore);
        check(pad1SmpBefore != nullptr, "Pad A02 has sample before delete");
        const std::string pad1NameBefore = pad1SmpBefore->name;

        // Permanently delete sample on Pad A01 (index 0) from RAM!
        check(os.deletePadSampleFromMemory(0), "deletePadSampleFromMemory(Pad A01)");
        check(mem.getNumSamples() == countBefore - 1, "RAM sample count decremented by 1");
        check(mem.usedRamBytes() < ramBefore, "RAM bytes freed after delete");
        check(os.currentProgram().pads[0].layers[0].sampleIndex == -1, "Deleted pad cleared to -1");

        // Verify Pad A02 still resolves to the EXACT same sample name after index remapping!
        const int pad1IdxAfter = os.currentProgram().pads[1].layers[0].sampleIndex;
        auto pad1SmpAfter = mem.getSample(pad1IdxAfter);
        check(pad1SmpAfter != nullptr && pad1SmpAfter->name == pad1NameBefore,
              "Other pads remapped cleanly to exact same sample after RAM delete");

        // Clear Pad A12 (removes the newly recorded sample from its only pad), then Purge Unused RAM!
        os.clearPadSamples(11);
        check(os.currentProgram().pads[11].layers[0].sampleIndex == -1, "clearPadSamples cleared Pad A12");
        const int countPrePurge = mem.getNumSamples();
        int purged = os.purgeUnusedSamplesFromMemory();
        check(purged >= 1 && mem.getNumSamples() == countPrePurge - purged, "Purge removed unused RAM samples");

        // Verify repeated pad triggers in TRIM mode never stack/multiply voices!
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(4, 100); // PAD 5 = TRIM
        os.onPadReleased(4);
        voice.resetAllVoices();
        std::vector<float> tDryL(512, 0.0f), tDryR(512, 0.0f), tF1L(512, 0.0f), tF1R(512, 0.0f), tF2L(512, 0.0f), tF2R(512, 0.0f);
        for (int hit = 0; hit < 6; ++hit) {
            os.onPadPressed(1, 110); // Pad A02 repeatedly in TRIM mode
            os.onPadReleased(1);
            voice.renderBlock(tDryL.data(), tDryR.data(), tF1L.data(), tF1R.data(), tF2L.data(), tF2R.data(),
                              512, os.currentProgram(), os.getCurrentProgramIndex());
        }
        check(voice.getActiveVoiceCount() <= 1, "TRIM mode pad hits cut previous voice (never stack/multiply!)");

        // Verify TRIM -> DEL via DO IT (12 LEVELS) permanently removes selected sample
        const int countPreTrimDel = mem.getNumSamples();
        for (int i = 0; i < 5; ++i) os.onButtonPressed(HardwareButton::CursorRight); // Field 5 = EditAction
        // Cycle to action 6 (DEL)
        for (int i = 0; i < 6; ++i) os.onDataWheelTurned(+1);
        os.onButtonPressed(HardwareButton::TwelveLevels); // DO IT -> DEL!
        check(mem.getNumSamples() == countPreTrimDel - 1, "TRIM -> DEL removed sample from RAM");
        std::cout << "  Permanent RAM Delete, 24-Program Remap, Clear Pad, Purge & Non-Stacking TRIM passed.\n";
    }

    std::cout << "[GS-2XLL] ALL VERIFICATION TESTS PASSED!\n";
    return 0;
}
