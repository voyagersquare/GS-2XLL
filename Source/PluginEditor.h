#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "UI/LayoutMetrics.h"
#include "UI/LcdDisplayComponent.h"
#include "UI/HardwareControls.h"
#include <array>
#include <memory>
#include <vector>

namespace gs2xll {

class GS2XLLAudioProcessorEditor : public juce::AudioProcessorEditor,
                                   private juce::Timer {
public:
    explicit GS2XLLAudioProcessorEditor(GS2XLLAudioProcessor&);
    ~GS2XLLAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

private:
    void timerCallback() override;
    void loadAssets();
    void openFileDialog(bool isSave, int subtype);
    void openPadWavChooser(int physicalPadIdx);
    void openPadContextMenu(int physicalPadIdx);
    void openAudioSettingsDialog();
    void drawHardwareLed(juce::Graphics& g, float nx, float ny, float rNorm, bool on, juce::Colour col);

    GS2XLLAudioProcessor& processor_;
    juce::TooltipWindow tooltipWindow_{ this, 650 };

    // Embedded Blender Cycles images
    juce::Image imgChassis_;
    juce::Image imgKnobMainVol_;
    juce::Image imgKnobRecGain_;
    juce::Image imgDataWheel_;
    juce::Image imgFaderCap_;
    juce::Image imgPadIdle_;
    juce::Image imgPadPressed_;
    juce::Image imgPillIdle_;
    juce::Image imgPillDown_;
    juce::Image imgSqWhiteIdle_;
    juce::Image imgSqWhiteDown_;
    juce::Image imgSqRedIdle_;
    juce::Image imgSqRedDown_;
    juce::Image imgCursorCluster_;

    // Interactive Hardware Components
    std::unique_ptr<LcdDisplayComponent> lcd_;
    std::unique_ptr<RotarySpriteKnob> knobMainVol_;
    std::unique_ptr<RotarySpriteKnob> knobRecGain_;
    std::unique_ptr<DataJogWheel> dataWheel_;
    std::unique_ptr<QLinkFader> qLinkFader_;
    std::unique_ptr<CursorClusterComponent> cursorCluster_;
    std::array<std::unique_ptr<MpcPadComponent>, kNumPhysicalPads> pads_{};
    std::vector<std::unique_ptr<HardwareButtonComponent>> buttons_;

    HardwareLedState lastLedState_;
    std::array<bool, kNumPhysicalPads> keyHeldPads_{};
    std::unique_ptr<juce::FileChooser> activeChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GS2XLLAudioProcessorEditor)
};

} // namespace gs2xll
