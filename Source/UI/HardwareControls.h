#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Engine/MpcTypes.h"
#include <functional>

namespace gs2xll {

// ============================================================================
// 1. Velocity- & Pressure-Sensitive MPC Drum Pad (with Drag-and-Drop WAV!)
// ============================================================================
class MpcPadComponent : public juce::Component,
                        public juce::SettableTooltipClient,
                        public juce::FileDragAndDropTarget {
public:
    MpcPadComponent(int physicalPadIndex, const juce::Image& idleImg, const juce::Image& pressedImg);

    std::function<void(int padIndex, int velocity)> onPress;
    std::function<void(int padIndex)> onRelease;
    std::function<void(int padIndex, const juce::File& wavFile)> onFileDropped;
    std::function<void(int padIndex)> onRightClickLoad;

    void setActivityHighlight(bool active);
    void setSelectedBorder(bool selected);
    void setMutedIndicator(bool muted);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { dragHover_ = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { dragHover_ = false; repaint(); }
    void filesDropped(const juce::StringArray& files, int, int) override;

private:
    int padIndex_;
    juce::Image idleImg_;
    juce::Image pressedImg_;
    bool isPressed_ = false;
    bool activityLit_ = false;
    bool selected_ = false;
    bool muted_ = false;
    bool dragHover_ = false;
};

// ============================================================================
// 2. Blender-Rendered Rotary Knob (MAIN VOLUME & REC GAIN)
// ============================================================================
class RotarySpriteKnob : public juce::Component,
                         public juce::SettableTooltipClient {
public:
    RotarySpriteKnob(const juce::Image& spriteImg, float initialNorm);

    std::function<void(float norm0to1)> onValueChanged;

    void setValue(float norm0to1, bool notify = false);
    float getValue() const { return value_; }

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    juce::Image sprite_;
    float value_ = 0.5f;
    float dragStartVal_ = 0.5f;
    int dragStartY_ = 0;
};

// ============================================================================
// 3. Infinite Brushed-Aluminum DATA Jog Wheel (Drag Circular/Vertical + Scroll)
// ============================================================================
class DataJogWheel : public juce::Component,
                     public juce::SettableTooltipClient {
public:
    explicit DataJogWheel(const juce::Image& spriteImg);

    std::function<void(int deltaSteps)> onSteps;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    juce::Image sprite_;
    float visualAngle_ = 0.0f;
    float lastDragAngle_ = 0.0f;
    float accumSteps_ = 0.0f;
};

// ============================================================================
// 4. Vertical Q-Link Slider Fader
// ============================================================================
class QLinkFader : public juce::Component,
                   public juce::SettableTooltipClient {
public:
    explicit QLinkFader(const juce::Image& capSprite);

    std::function<void(float norm0to1)> onValueChanged;

    void setValue(float norm0to1, bool notify = false);
    float getValue() const { return value_; }

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    void updateFromY(float y);
    juce::Image capSprite_;
    float value_ = 0.85f;
};

// ============================================================================
// 5. Tactile Hardware Button (Pill / Square White / Square Red)
// ============================================================================
class HardwareButtonComponent : public juce::Component,
                                public juce::SettableTooltipClient {
public:
    HardwareButtonComponent(HardwareButton id, const juce::Image& idleImg, const juce::Image& downImg);

    std::function<void(HardwareButton)> onPress;
    std::function<void(HardwareButton)> onRelease;

    void setLatchedGlow(bool lit, juce::Colour glowColour);
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    HardwareButton id_;
    juce::Image idleImg_;
    juce::Image downImg_;
    bool isDown_ = false;
    bool latchedGlow_ = false;
    juce::Colour glowCol_ = juce::Colours::limegreen;
};

// ============================================================================
// 6. 4-Way Metallic CURSOR Directional Cluster
// ============================================================================
class CursorClusterComponent : public juce::Component,
                               public juce::SettableTooltipClient {
public:
    explicit CursorClusterComponent(const juce::Image& clusterSprite);

    std::function<void(HardwareButton)> onDirectionPressed;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    juce::Image sprite_;
    int pressedRegion_ = -1; // 0=L, 1=R, 2=U, 3=D
};

} // namespace gs2xll
