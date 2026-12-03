#include "Engine/SampleMemory.h"
#include "Engine/ProgramModel.h"
#include "Engine/VoiceEngine.h"
#include "Engine/EffectsEngine.h"
#include "Engine/SequencerEngine.h"
#include "Engine/MpcFileFormat.h"
#include "Engine/MpcOsController.h"
#include <cassert>
#include <cmath>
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

    SampleMemory mem;
    assert(mem.getNumSamples() == 48);
    assert(mem.isExpandedRam128MB());
    mem.setExpandedRam128MB(false);
    assert(mem.totalRamBytes() == kRamStandardBytes);
    mem.setExpandedRam128MB(true);
    assert(mem.totalRamBytes() == kRamExpandedBytes);

    VoiceEngine voice(mem);
    voice.prepare(44100.0);

    EffectsEngine fx;
    fx.prepare(44100.0);

    SequencerEngine seq;
    seq.prepare(44100.0);

    MpcOsController os(mem, voice, fx, seq);

    // 1. Verify Main LCD Screen matches classic MPC500 2x16 format
    auto lcd = os.buildLcdState();
    assert(lcd.line1.size() == 16 && lcd.line2.size() == 16);
    std::cout << "  LCD Main L1: [" << lcd.line1 << "] L2: [" << lcd.line2 << "]\n";

    // 2. Verify MODE + PAD 1..12 jumps through all 12 hardware modes cleanly
    for (int p = 0; p < 12; ++p) {
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(p, 100);
        os.onPadReleased(p);
        auto st = os.buildLcdState();
        assert(st.line1.size() == 16 && st.line2.size() == 16);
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
    {
        assert(os.getProgram(0).name == "Kit01_BoomBap");
        assert(os.getProgram(1).name == "Kit02_808Trap");
        assert(os.getProgram(2).name == "Kit03_House909");
        assert(os.getProgram(3).name == "Kit04_LoFiMPC");

        seq.setCurrentSequenceIndex(0);
        assert(!seq.currentSequence().tracks[0].events.empty());
        seq.setCurrentSequenceIndex(1);
        assert(!seq.currentSequence().tracks[0].events.empty());
        seq.setCurrentSequenceIndex(2);
        assert(!seq.currentSequence().tracks[0].events.empty());
        seq.setCurrentSequenceIndex(0);

        juce::File bounceWav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("gs2xll_bounce_test.wav");
        assert(os.bounceCurrentSequenceToWav(bounceWav));
        assert(bounceWav.existsAsFile() && bounceWav.getSize() > 100000);
        int bouncedIdx = mem.loadAudioFile(bounceWav);
        assert(bouncedIdx >= 0);
        auto bouncedSample = mem.getSample(bouncedIdx);
        assert(bouncedSample != nullptr && bouncedSample->numFrames() > 44100);
        assert(peakAbs(bouncedSample->left) > 0.05f);
        bounceWav.deleteFile();

        bool audioDialogOpened = false;
        os.setAudioSettingsCallback([&audioDialogOpened]() { audioDialogOpened = true; });
        os.onButtonPressed(HardwareButton::Mode);
        os.onPadPressed(7, 100); // PAD 8 = OTHER
        os.onPadReleased(7);
        for (int i = 0; i < 4; ++i) os.onButtonPressed(HardwareButton::CursorRight); // Field 4 = AUDIO/ASIO
        os.onButtonPressed(HardwareButton::Params); // PARAMS / DO IT button
        assert(audioDialogOpened);
        os.setAudioSettingsCallback(nullptr);
        std::cout << "  4 Factory Kits, 3 Demo Seqs, Offline BOUNCE WAV & AUDIO/ASIO passed.\n";
    }

    std::cout << "[GS-2XLL] ALL VERIFICATION TESTS PASSED!\n";
    return 0;
}
