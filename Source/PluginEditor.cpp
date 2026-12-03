#include "PluginEditor.h"
#include "GS2XLLAssets.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#include <algorithm>
#include <cmath>

namespace gs2xll {

GS2XLLAudioProcessorEditor::GS2XLLAudioProcessorEditor(GS2XLLAudioProcessor& p)
    : AudioProcessorEditor(&p), processor_(p) {

    loadAssets();

    auto& os = processor_.getOsController();

    // Wire LCD Load/Save DO IT requests to native file chooser
    os.setFileDialogCallback([this](bool isSave, int subtype) {
        juce::MessageManager::callAsync([this, isSave, subtype]() {
            openFileDialog(isSave, subtype);
        });
    });

    // Wire MODE + PAD 8 [OTHER] -> AUDIO/ASIO [DO IT] to Standalone ASIO/WASAPI/MIDI dialog
    os.setAudioSettingsCallback([this]() {
        juce::MessageManager::callAsync([this]() {
            openAudioSettingsDialog();
        });
    });

    // 1. 2x16 Backlit Blue HD44780 LCD
    lcd_ = std::make_unique<LcdDisplayComponent>();
    addAndMakeVisible(*lcd_);

    // 2. Rotary Knobs (MAIN VOLUME, REC GAIN)
    knobMainVol_ = std::make_unique<RotarySpriteKnob>(imgKnobMainVol_, os.getMainVolumeNorm());
    knobMainVol_->setTooltip("MAIN VOLUME (Drag or Scroll)");
    knobMainVol_->onValueChanged = [this](float v) { processor_.getOsController().onMainVolumeChanged(v); };
    addAndMakeVisible(*knobMainVol_);

    knobRecGain_ = std::make_unique<RotarySpriteKnob>(imgKnobRecGain_, os.getRecGainNorm());
    knobRecGain_->setTooltip("REC GAIN (Input Sampling Gain)");
    knobRecGain_->onValueChanged = [this](float v) { processor_.getOsController().onRecGainChanged(v); };
    addAndMakeVisible(*knobRecGain_);

    // 3. Brushed-Aluminum Infinite DATA Jog Wheel
    dataWheel_ = std::make_unique<DataJogWheel>(imgDataWheel_);
    dataWheel_->setTooltip("DATA Wheel (Drag Circularly or Scroll to edit selected LCD field)");
    dataWheel_->onSteps = [this](int steps) { processor_.getOsController().onDataWheelTurned(steps); };
    addAndMakeVisible(*dataWheel_);

    // 4. Q-Link Vertical Fader
    qLinkFader_ = std::make_unique<QLinkFader>(imgFaderCap_);
    qLinkFader_->setValue(os.getQLinkNorm(), false);
    qLinkFader_->setTooltip("Q-Link Real-Time Slider (Filter / Tune / Level)");
    qLinkFader_->onValueChanged = [this](float v) { processor_.getOsController().onQLinkSliderMoved(v); };
    addAndMakeVisible(*qLinkFader_);

    // 5. 4-Way Metallic CURSOR Cluster
    cursorCluster_ = std::make_unique<CursorClusterComponent>(imgCursorCluster_);
    cursorCluster_->setTooltip("CURSOR (< ^ v >) Navigate LCD Fields");
    cursorCluster_->onDirectionPressed = [this](HardwareButton dir) {
        processor_.getOsController().onButtonPressed(dir);
    };
    addAndMakeVisible(*cursorCluster_);

    // 6. 12 Velocity-Sensitive MPC Rubber Pads (with Drag-and-Drop WAV & Right-Click Menu!)
    for (int i = 0; i < kNumPhysicalPads; ++i) {
        auto pad = std::make_unique<MpcPadComponent>(i, imgPadIdle_, imgPadPressed_);
        pad->setTooltip("PAD " + juce::String(i + 1) + " (Click to play, Drop WAV, or Right-Click for Load / Clear / Delete RAM)");
        pad->onPress = [this](int idx, int vel) { processor_.getOsController().onPadPressed(idx, vel); };
        pad->onRelease = [this](int idx) { processor_.getOsController().onPadReleased(idx); };
        pad->onFileDropped = [this](int idx, const juce::File& f) {
            int gPad = processor_.getOsController().getActivePadBank() * 12 + idx;
            processor_.getOsController().loadWavToPad(f, gPad);
        };
        pad->onRightClickLoad = [this](int idx) { openPadContextMenu(idx); };
        addAndMakeVisible(*pad);
        pads_[static_cast<size_t>(i)] = std::move(pad);
    }

    // 7. All 27 Hardware Buttons (exact MPC500 panel layout!)
    const auto& defs = Layout::getButtonDefs();
    buttons_.reserve(defs.size());
    for (const auto& def : defs) {
        juce::Image idle = imgPillIdle_;
        juce::Image down = imgPillDown_;
        if (def.kind == Layout::ButtonVisualKind::SquareWhite) {
            idle = imgSqWhiteIdle_;
            down = imgSqWhiteDown_;
        } else if (def.kind == Layout::ButtonVisualKind::SquareRed) {
            idle = imgSqRedIdle_;
            down = imgSqRedDown_;
        }
        auto btn = std::make_unique<HardwareButtonComponent>(def.id, idle, down);
        btn->setTooltip(def.tooltip);
        btn->onPress   = [this](HardwareButton b) { processor_.getOsController().onButtonPressed(b); };
        btn->onRelease = [this](HardwareButton b) { processor_.getOsController().onButtonReleased(b); };
        addAndMakeVisible(*btn);
        buttons_.push_back(std::move(btn));
    }

    setWantsKeyboardFocus(true);
    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(Layout::kAspectRatio);
    setResizeLimits(750, 500, 2400, 1600);

    int initW = Layout::kDefaultW;
    int initH = Layout::kDefaultH;
    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        const auto area = disp->userArea;
        const int maxW = std::max(750, area.getWidth() - 32);
        const int maxH = std::max(500, area.getHeight() - 72); // Room for title bar + input mute bar
        if (initW > maxW) {
            initW = maxW;
            initH = static_cast<int>(std::lround(initW / Layout::kAspectRatio));
        }
        if (initH > maxH) {
            initH = maxH;
            initW = static_cast<int>(std::lround(initH * Layout::kAspectRatio));
        }
    }
    setSize(initW, initH);

    startTimerHz(30);
}

GS2XLLAudioProcessorEditor::~GS2XLLAudioProcessorEditor() {
    stopTimer();
    processor_.getOsController().setFileDialogCallback(nullptr);
    processor_.getOsController().setAudioSettingsCallback(nullptr);
}

void GS2XLLAudioProcessorEditor::loadAssets() {
    auto loadImg = [](const char* data, int size) {
        return juce::ImageCache::getFromMemory(data, size);
    };
    imgChassis_       = loadImg(GS2XLLAssets::chassis_base_png,      GS2XLLAssets::chassis_base_pngSize);
    imgKnobMainVol_   = loadImg(GS2XLLAssets::knob_main_vol_png,     GS2XLLAssets::knob_main_vol_pngSize);
    imgKnobRecGain_   = loadImg(GS2XLLAssets::knob_rec_gain_png,     GS2XLLAssets::knob_rec_gain_pngSize);
    imgDataWheel_     = loadImg(GS2XLLAssets::data_wheel_png,        GS2XLLAssets::data_wheel_pngSize);
    imgFaderCap_      = loadImg(GS2XLLAssets::fader_cap_png,         GS2XLLAssets::fader_cap_pngSize);
    imgPadIdle_       = loadImg(GS2XLLAssets::pad_idle_png,          GS2XLLAssets::pad_idle_pngSize);
    imgPadPressed_    = loadImg(GS2XLLAssets::pad_pressed_png,       GS2XLLAssets::pad_pressed_pngSize);
    imgPillIdle_      = loadImg(GS2XLLAssets::btn_pill_idle_png,     GS2XLLAssets::btn_pill_idle_pngSize);
    imgPillDown_      = loadImg(GS2XLLAssets::btn_pill_down_png,     GS2XLLAssets::btn_pill_down_pngSize);
    imgSqWhiteIdle_   = loadImg(GS2XLLAssets::btn_sq_white_idle_png, GS2XLLAssets::btn_sq_white_idle_pngSize);
    imgSqWhiteDown_   = loadImg(GS2XLLAssets::btn_sq_white_down_png, GS2XLLAssets::btn_sq_white_down_pngSize);
    imgSqRedIdle_     = loadImg(GS2XLLAssets::btn_sq_red_idle_png,   GS2XLLAssets::btn_sq_red_idle_pngSize);
    imgSqRedDown_     = loadImg(GS2XLLAssets::btn_sq_red_down_png,   GS2XLLAssets::btn_sq_red_down_pngSize);
    imgCursorCluster_ = loadImg(GS2XLLAssets::cursor_cluster_png,    GS2XLLAssets::cursor_cluster_pngSize);
}

void GS2XLLAudioProcessorEditor::resized() {
    const auto full = getLocalBounds().toFloat();

    lcd_->setBounds(Layout::kLcdRect.toIntBounds(full));
    knobMainVol_->setBounds(Layout::kKnobMainVol.toRect().toIntBounds(full));
    knobRecGain_->setBounds(Layout::kKnobRecGain.toRect().toIntBounds(full));
    dataWheel_->setBounds(Layout::kDataWheel.toRect().toIntBounds(full));
    qLinkFader_->setBounds(Layout::kFaderTrack.toRect().toIntBounds(full));
    cursorCluster_->setBounds(Layout::kCursorCluster.toRect().toIntBounds(full));

    for (int i = 0; i < kNumPhysicalPads; ++i) {
        pads_[static_cast<size_t>(i)]->setBounds(Layout::getPadRect(i).toIntBounds(full));
    }

    const auto& defs = Layout::getButtonDefs();
    for (size_t i = 0; i < defs.size() && i < buttons_.size(); ++i) {
        buttons_[i]->setBounds(defs[i].box.toRect().toIntBounds(full));
    }
}

void GS2XLLAudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xff0b0c0e));
    if (imgChassis_.isValid()) {
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(imgChassis_, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
    }
}

void GS2XLLAudioProcessorEditor::drawHardwareLed(juce::Graphics& g, float nx, float ny, float rNorm,
                                                 bool on, juce::Colour col) {
    if (!on) return;
    const float w = static_cast<float>(getWidth());
    const float h = static_cast<float>(getHeight());
    const float cx = nx * w;
    const float cy = ny * h;
    const float r  = rNorm * w;

    // Soft radial LED halo
    juce::ColourGradient halo(col.withAlpha(0.85f), cx, cy, col.withAlpha(0.0f), cx + r * 3.0f, cy, true);
    g.setGradientFill(halo);
    g.fillEllipse(cx - r * 3.0f, cy - r * 3.0f, r * 6.0f, r * 6.0f);

    // Bright LED core
    g.setColour(col.interpolatedWith(juce::Colours::white, 0.45f));
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
}

void GS2XLLAudioProcessorEditor::paintOverChildren(juce::Graphics& g) {
    // Physical hardware LED domes (exact MPC500 positions!)
    const auto& c = Layout::kRCols;
    drawHardwareLed(g, c[2] - 0.0320f, 0.3040f, 0.0055f, lastLedState_.fullLevel,   juce::Colour(0xffff3322));
    drawHardwareLed(g, c[3] - 0.0320f, 0.3040f, 0.0055f, lastLedState_.twelveLevel, juce::Colour(0xffff3322));
    drawHardwareLed(g, Layout::kLeftCx - 0.0290f, 0.5380f, 0.0045f, lastLedState_.qAfterLed, juce::Colour(0xffff9922));

    // Classic glowing emerald-green PLAY LED right above PLAY button (pulses brighter on beat!)
    if (lastLedState_.playLed) {
        juce::Colour playCol = lastLedState_.playBeat ? juce::Colour(0xff99ff66) : juce::Colour(0xff28e048);
        drawHardwareLed(g, c[3], 0.8060f, 0.0065f, true, playCol);
    }
}

void GS2XLLAudioProcessorEditor::timerCallback() {
    auto& os = processor_.getOsController();
    lcd_->setLcdState(os.buildLcdState());
    lastLedState_ = os.buildLedState();

    // Update pad visual highlights & Track Mute indicators
    const bool inTrackMute = (os.getMode() == OperatingMode::TrackMute);
    const int bank = os.getActivePadBank();
    const int selPad = os.getSelectedPadGlobal();
    const auto& seq = processor_.getSequencer().currentSequence();

    for (int i = 0; i < kNumPhysicalPads; ++i) {
        pads_[static_cast<size_t>(i)]->setActivityHighlight(lastLedState_.padIndicators[static_cast<size_t>(i)]);
        pads_[static_cast<size_t>(i)]->setSelectedBorder((bank * 12 + i) == selPad);
        pads_[static_cast<size_t>(i)]->setMutedIndicator(inTrackMute && seq.tracks[static_cast<size_t>(bank * 12 + i)].muted);
    }

    // Update subtle button status glows (Pad Banks A/B/C/D, REC, OVERDUB, MODE, SHIFT, NUMERIC)
    const auto& defs = Layout::getButtonDefs();
    for (size_t i = 0; i < defs.size() && i < buttons_.size(); ++i) {
        bool glow = false;
        juce::Colour col = juce::Colour(0xff44ee66);
        switch (defs[i].id) {
            case HardwareButton::BankA:     glow = (lastLedState_.activeBank == 0); col = juce::Colour(0xffff5533); break;
            case HardwareButton::BankB:     glow = (lastLedState_.activeBank == 1); col = juce::Colour(0xffff5533); break;
            case HardwareButton::BankC:     glow = (lastLedState_.activeBank == 2); col = juce::Colour(0xffff5533); break;
            case HardwareButton::BankD:     glow = (lastLedState_.activeBank == 3); col = juce::Colour(0xffff5533); break;
            case HardwareButton::Rec:       glow = lastLedState_.recLed;            col = juce::Colour(0xffff3322); break;
            case HardwareButton::Overdub:   glow = lastLedState_.overdubLed;        col = juce::Colour(0xffff7722); break;
            case HardwareButton::Mode:      glow = lastLedState_.modePending;       col = juce::Colour(0xffe8c030); break;
            case HardwareButton::Shift:     glow = lastLedState_.shiftHeld;         col = juce::Colour(0xff66ccff); break;
            case HardwareButton::Numeric:    glow = lastLedState_.numericMode;       col = juce::Colour(0xff48dd66); break;
            case HardwareButton::TrackMute:  glow = inTrackMute;                     col = juce::Colour(0xffff4444); break;
            case HardwareButton::EraseUndo:  glow = lastLedState_.eraseActive;       col = juce::Colour(0xffff3322); break;
            case HardwareButton::NoteRepeat: glow = lastLedState_.noteRepeat;        col = juce::Colour(0xffffaa22); break;
            default: break;
        }
        buttons_[i]->setLatchedGlow(glow, col);
    }

    repaint();
}

// ============================================================================
// Computer Keyboard Mapping for Instant Playability!
// Z,X,C = Pads 1..3 | A,S,D = Pads 4..6 | Q,W,E = Pads 7..9 | 1,2,3 = Pads 10..12
// Space = Play/Stop | Arrows = Cursor | +/- = Data Wheel | Enter = DO IT | Esc = CANCEL
// Delete/Backspace = ERASE | Ctrl+Z = UNDO | F12 = Audio/ASIO Settings
// ============================================================================
static int keyCodeToPad(int keyCode) {
    switch (keyCode) {
        case 'z': case 'Z': return 0;
        case 'x': case 'X': return 1;
        case 'c': case 'C': return 2;
        case 'a': case 'A': return 3;
        case 's': case 'S': return 4;
        case 'd': case 'D': return 5;
        case 'q': case 'Q': return 6;
        case 'w': case 'W': return 7;
        case 'e': case 'E': return 8;
        case '1':           return 9;
        case '2':           return 10;
        case '3':           return 11;
        default:            return -1;
    }
}

bool GS2XLLAudioProcessorEditor::keyPressed(const juce::KeyPress& key) {
    auto& os = processor_.getOsController();

    // Ctrl+Z = UNDO / REDO (check before Pad 1 'Z' mapping!)
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'z' || key.getKeyCode() == 'Z')) {
        os.triggerUndoRedo();
        return true;
    }

    int pad = keyCodeToPad(key.getKeyCode());
    if (pad >= 0 && !key.getModifiers().isCommandDown()) {
        if (!keyHeldPads_[static_cast<size_t>(pad)]) {
            keyHeldPads_[static_cast<size_t>(pad)] = true;
            os.onPadPressed(pad, 112);
        }
        return true;
    }

    if (key == juce::KeyPress::spaceKey) {
        if (processor_.getSequencer().isPlaying()) os.onButtonPressed(HardwareButton::Stop);
        else os.onButtonPressed(HardwareButton::PlayStart);
        return true;
    }
    if (key == juce::KeyPress::returnKey) { os.triggerDoIt();   return true; }
    if (key == juce::KeyPress::escapeKey) { os.triggerCancel(); return true; }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        os.onButtonPressed(HardwareButton::EraseUndo);
        return true;
    }
    if (key == juce::KeyPress::leftKey)  { os.onButtonPressed(HardwareButton::CursorLeft);  return true; }
    if (key == juce::KeyPress::rightKey) { os.onButtonPressed(HardwareButton::CursorRight); return true; }
    if (key == juce::KeyPress::upKey)    { os.onButtonPressed(HardwareButton::CursorUp);    return true; }
    if (key == juce::KeyPress::downKey)  { os.onButtonPressed(HardwareButton::CursorDown);  return true; }
    if (key == juce::KeyPress::F12Key)   { openAudioSettingsDialog();                       return true; }
    if (key.getTextCharacter() == '+' || key.getTextCharacter() == '=') { os.onDataWheelTurned(+1); return true; }
    if (key.getTextCharacter() == '-' || key.getTextCharacter() == '_') { os.onDataWheelTurned(-1); return true; }
    return false;
}

bool GS2XLLAudioProcessorEditor::keyStateChanged(bool /*isKeyDown*/) {
    static constexpr int kPadKeys[12] = { 'Z','X','C','A','S','D','Q','W','E','1','2','3' };
    for (int i = 0; i < 12; ++i) {
        if (keyHeldPads_[static_cast<size_t>(i)] && !juce::KeyPress::isKeyCurrentlyDown(kPadKeys[i])) {
            keyHeldPads_[static_cast<size_t>(i)] = false;
            processor_.getOsController().onPadReleased(i);
        }
    }
    return false;
}

// ============================================================================
// Standalone Audio / ASIO / WASAPI / DirectSound / MIDI Settings Dialog
// ============================================================================
void GS2XLLAudioProcessorEditor::openAudioSettingsDialog() {
    if (auto* holder = juce::StandalonePluginHolder::getInstance()) {
        holder->showAudioSettingsDialog();
    }
}

// ============================================================================
// Native WAV & Project File Dialogs (LOAD / SAVE / BOUNCE WAV / Right-Click Pad)
// ============================================================================
void GS2XLLAudioProcessorEditor::openPadWavChooser(int physicalPadIdx) {
    int gPad = processor_.getOsController().getActivePadBank() * 12 + physicalPadIdx;
    activeChooser_ = std::make_unique<juce::FileChooser>(
        "Load Audio Sample to Pad", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
    auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    activeChooser_->launchAsync(flags, [this, gPad](const juce::FileChooser& fc) {
        auto f = fc.getResult();
        if (f.existsAsFile()) {
            processor_.getOsController().loadWavToPad(f, gPad);
        }
    });
}

void GS2XLLAudioProcessorEditor::openPadContextMenu(int physicalPadIdx) {
    auto& os = processor_.getOsController();
    const int bank = os.getActivePadBank();
    const int gPad = bank * 12 + physicalPadIdx;
    const auto& padCfg = os.currentProgram().pads[static_cast<size_t>(gPad)];

    int firstSmpIdx = -1;
    for (const auto& lay : padCfg.layers) {
        if (lay.sampleIndex >= 0) { firstSmpIdx = lay.sampleIndex; break; }
    }
    auto smp = (firstSmpIdx >= 0) ? processor_.getSampleMemory().getSample(firstSmpIdx) : nullptr;
    const char bankChar = static_cast<char>('A' + bank);
    juce::String padLabel = juce::String::charToString(bankChar) + juce::String(physicalPadIdx + 1).paddedLeft('0', 2);

    juce::PopupMenu menu;
    menu.addSectionHeader("PAD " + padLabel + (smp ? ("  —  " + juce::String(smp->name)) : "  —  (Empty)"));
    menu.addItem(1, "Load Audio Sample (WAV / AIFF / FLAC)...");
    menu.addSeparator();
    menu.addItem(2, "Clear Pad (Remove Sample from Pad)", smp != nullptr);
    menu.addItem(3, smp ? ("Delete \"" + juce::String(smp->name) + "\" from RAM (Permanent)") : "Delete Sample from RAM (Permanent)",
                 smp != nullptr);
    menu.addSeparator();
    menu.addItem(4, "Clear All 12 Pads in Bank " + juce::String::charToString(bankChar));
    menu.addItem(5, "Purge Unused Samples from RAM");

    juce::Component::SafePointer<GS2XLLAudioProcessorEditor> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, physicalPadIdx, gPad, bank](int result) {
        if (safeThis == nullptr || result == 0) return;
        auto& ctrl = safeThis->processor_.getOsController();
        switch (result) {
            case 1: safeThis->openPadWavChooser(physicalPadIdx); break;
            case 2: ctrl.clearPadSamples(gPad); break;
            case 3: ctrl.deletePadSampleFromMemory(gPad); break;
            case 4: ctrl.clearBankSamples(bank); break;
            case 5: ctrl.purgeUnusedSamplesFromMemory(); break;
            default: break;
        }
    });
}

void GS2XLLAudioProcessorEditor::openFileDialog(bool isSave, int subtype) {
    if (!isSave) {
        const int mode = subtype % 4;
        auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
        if (mode == 0) {
            int gPad = processor_.getOsController().getSelectedPadGlobal();
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Load Sample (WAV/AIFF/FLAC)", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
            activeChooser_->launchAsync(flags, [this, gPad](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f.existsAsFile()) processor_.getOsController().loadWavToPad(f, gPad);
            });
        } else if (mode == 1) {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Load Akai MPC Program (.PGM)", juce::File(), "*.pgm;*.PGM");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f.existsAsFile()) processor_.getOsController().loadPgmFile(f);
            });
        } else if (mode == 2) {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Load Sequence (.MID / .SEQ)", juce::File(), "*.mid;*.midi;*.seq;*.MID;*.SEQ");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f.existsAsFile()) processor_.getOsController().loadSequenceFile(f);
            });
        } else {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Load Project", juce::File(), "*.gs2xll;*.json");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f.existsAsFile()) processor_.getOsController().loadProjectJson(f);
            });
        }
    } else {
        const int mode = subtype % 5;
        auto flags = juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting;
        if (mode == 0) {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Save Sample (16-bit 44.1kHz WAV)", juce::File("sample.wav"), "*.wav");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f != juce::File()) processor_.getOsController().saveCurrentSampleWav(f);
            });
        } else if (mode == 1) {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Save Akai MPC Program (.PGM + Companion WAVs)", juce::File("program.pgm"), "*.pgm");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f != juce::File()) processor_.getOsController().savePgmFile(f);
            });
        } else if (mode == 2) {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Save 96 PPQ Sequence (.MID / .SEQ)", juce::File("sequence.mid"), "*.mid;*.seq");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f != juce::File()) processor_.getOsController().saveSequenceFile(f);
            });
        } else if (mode == 3) {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Save Project", juce::File("project.gs2xll"), "*.gs2xll");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f != juce::File()) processor_.getOsController().saveProjectJson(f);
            });
        } else {
            activeChooser_ = std::make_unique<juce::FileChooser>(
                "GS-2XLL Bounce Sequence to Stereo WAV (16-bit 44.1kHz)", juce::File("sequence_bounce.wav"), "*.wav");
            activeChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
                auto f = fc.getResult();
                if (f != juce::File()) processor_.getOsController().bounceCurrentSequenceToWav(f);
            });
        }
    }
}

} // namespace gs2xll
