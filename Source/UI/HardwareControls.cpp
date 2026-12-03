#include "HardwareControls.h"
#include <algorithm>
#include <cmath>

namespace gs2xll {

static constexpr float kPiUi = 3.14159265358979323846f;

// ============================================================================
// 1. MpcPadComponent
// ============================================================================
MpcPadComponent::MpcPadComponent(int physicalPadIndex, const juce::Image& idleImg, const juce::Image& pressedImg)
    : padIndex_(physicalPadIndex), idleImg_(idleImg), pressedImg_(pressedImg) {}

void MpcPadComponent::setActivityHighlight(bool active) {
    if (activityLit_ != active) { activityLit_ = active; repaint(); }
}

void MpcPadComponent::setSelectedBorder(bool selected) {
    if (selected_ != selected) { selected_ = selected; repaint(); }
}

void MpcPadComponent::setMutedIndicator(bool muted) {
    if (muted_ != muted) { muted_ = muted; repaint(); }
}

void MpcPadComponent::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    const auto& img = isPressed_ ? pressedImg_ : idleImg_;
    if (img.isValid()) {
        g.drawImage(img, b, juce::RectanglePlacement::stretchToFit);
    } else {
        g.setColour(isPressed_ ? juce::Colour(0xff808488) : juce::Colour(0xffa4a8ac));
        g.fillRoundedRectangle(b.reduced(2.0f), 4.0f);
    }

    if (isPressed_ || activityLit_) {
        g.setColour(juce::Colour(0x40ffaa22));
        g.fillRoundedRectangle(b.reduced(4.0f), 4.0f);
        g.setColour(juce::Colour(0xbbffaa22));
        g.drawRoundedRectangle(b.reduced(4.0f), 4.0f, 1.8f);
    } else if (selected_) {
        g.setColour(juce::Colour(0x552299ff));
        g.drawRoundedRectangle(b.reduced(4.0f), 4.0f, 1.5f);
    }

    if (muted_) {
        g.setColour(juce::Colour(0x55dd2222));
        g.fillRoundedRectangle(b.reduced(5.0f), 3.0f);
    }

    if (dragHover_) {
        g.setColour(juce::Colour(0x6633ff88));
        g.fillRoundedRectangle(b.reduced(3.0f), 4.0f);
        g.setColour(juce::Colours::lime);
        g.drawRoundedRectangle(b.reduced(3.0f), 4.0f, 2.0f);
    }
}

void MpcPadComponent::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown()) {
        if (onRightClickLoad) onRightClickLoad(padIndex_);
        return;
    }
    isPressed_ = true;
    repaint();
    // Vertical hit position maps naturally to velocity (top = softer, bottom/center = harder)
    float normY = std::clamp(e.position.y / std::max(1.0f, static_cast<float>(getHeight())), 0.0f, 1.0f);
    int vel = std::clamp(static_cast<int>(std::llround(48.0f + normY * 79.0f)), 20, 127);
    if (onPress) onPress(padIndex_, vel);
}

void MpcPadComponent::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown()) return;
    isPressed_ = false;
    repaint();
    if (onRelease) onRelease(padIndex_);
}

bool MpcPadComponent::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        if (f.endsWithIgnoreCase(".wav") || f.endsWithIgnoreCase(".aif") ||
            f.endsWithIgnoreCase(".aiff") || f.endsWithIgnoreCase(".flac")) {
            return true;
        }
    }
    return false;
}

void MpcPadComponent::filesDropped(const juce::StringArray& files, int, int) {
    dragHover_ = false;
    repaint();
    for (const auto& f : files) {
        juce::File file(f);
        if (file.existsAsFile() && onFileDropped) {
            onFileDropped(padIndex_, file);
            break;
        }
    }
}

// ============================================================================
// 2. RotarySpriteKnob (MAIN VOLUME / REC GAIN)
// ============================================================================
RotarySpriteKnob::RotarySpriteKnob(const juce::Image& spriteImg, float initialNorm)
    : sprite_(spriteImg), value_(std::clamp(initialNorm, 0.0f, 1.0f)) {}

void RotarySpriteKnob::setValue(float norm0to1, bool notify) {
    float v = std::clamp(norm0to1, 0.0f, 1.0f);
    if (std::abs(v - value_) > 1e-4f) {
        value_ = v;
        repaint();
        if (notify && onValueChanged) onValueChanged(value_);
    }
}

void RotarySpriteKnob::paint(juce::Graphics& g) {
    if (!sprite_.isValid()) return;
    auto b = getLocalBounds().toFloat();
    // -135 deg (MIN) to +135 deg (MAX), 0 deg = 12 o'clock (pointer straight UP in Blender sprite!)
    float angleRad = (-135.0f + value_ * 270.0f) * (kPiUi / 180.0f);
    float scaleX = b.getWidth()  / static_cast<float>(sprite_.getWidth());
    float scaleY = b.getHeight() / static_cast<float>(sprite_.getHeight());
    float sc = std::min(scaleX, scaleY);

    auto xf = juce::AffineTransform::translation(-sprite_.getWidth() * 0.5f, -sprite_.getHeight() * 0.5f)
                  .scaled(sc)
                  .rotated(angleRad)
                  .translated(b.getCentreX(), b.getCentreY());
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImageTransformed(sprite_, xf);
}

void RotarySpriteKnob::mouseDown(const juce::MouseEvent& e) {
    dragStartVal_ = value_;
    dragStartY_ = e.getPosition().y;
}

void RotarySpriteKnob::mouseDrag(const juce::MouseEvent& e) {
    float delta = static_cast<float>(dragStartY_ - e.getPosition().y) / 140.0f;
    if (e.mods.isShiftDown()) delta *= 0.25f;
    setValue(dragStartVal_ + delta, true);
}

void RotarySpriteKnob::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) {
    setValue(value_ + wheel.deltaY * 0.08f, true);
}

// ============================================================================
// 3. DataJogWheel (Infinite Rotary Encoder)
// ============================================================================
DataJogWheel::DataJogWheel(const juce::Image& spriteImg)
    : sprite_(spriteImg) {}

void DataJogWheel::paint(juce::Graphics& g) {
    if (!sprite_.isValid()) return;
    auto b = getLocalBounds().toFloat();
    float sc = std::min(b.getWidth() / static_cast<float>(sprite_.getWidth()),
                        b.getHeight() / static_cast<float>(sprite_.getHeight()));
    auto xf = juce::AffineTransform::translation(-sprite_.getWidth() * 0.5f, -sprite_.getHeight() * 0.5f)
                  .scaled(sc)
                  .rotated(visualAngle_)
                  .translated(b.getCentreX(), b.getCentreY());
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImageTransformed(sprite_, xf);
}

void DataJogWheel::mouseDown(const juce::MouseEvent& e) {
    auto c = getLocalBounds().toFloat().getCentre();
    lastDragAngle_ = std::atan2(e.position.y - c.y, e.position.x - c.x);
    accumSteps_ = 0.0f;
}

void DataJogWheel::mouseDrag(const juce::MouseEvent& e) {
    auto c = getLocalBounds().toFloat().getCentre();
    float ang = std::atan2(e.position.y - c.y, e.position.x - c.x);
    float dAng = ang - lastDragAngle_;
    while (dAng >  kPiUi) dAng -= 2.0f * kPiUi;
    while (dAng < -kPiUi) dAng += 2.0f * kPiUi;
    lastDragAngle_ = ang;

    visualAngle_ += dAng;
    accumSteps_ += dAng / 0.22f; // ~28 detents per full revolution (authentic MPC jog feel!)
    int whole = static_cast<int>(std::trunc(accumSteps_));
    if (whole != 0) {
        accumSteps_ -= static_cast<float>(whole);
        if (onSteps) onSteps(whole);
    }
    repaint();
}

void DataJogWheel::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) {
    int dir = (wheel.deltaY > 0.0f) ? 1 : ((wheel.deltaY < 0.0f) ? -1 : 0);
    if (dir != 0) {
        visualAngle_ += dir * 0.22f;
        if (onSteps) onSteps(dir);
        repaint();
    }
}

// ============================================================================
// 4. QLinkFader
// ============================================================================
QLinkFader::QLinkFader(const juce::Image& capSprite)
    : capSprite_(capSprite) {}

void QLinkFader::setValue(float norm0to1, bool notify) {
    float v = std::clamp(norm0to1, 0.0f, 1.0f);
    if (std::abs(v - value_) > 1e-4f) {
        value_ = v;
        repaint();
        if (notify && onValueChanged) onValueChanged(value_);
    }
}

void QLinkFader::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    float capH = b.getHeight() * 0.31f;
    float capW = b.getWidth() * 0.88f;
    float travel = std::max(1.0f, b.getHeight() - capH);
    float topY = b.getY() + (1.0f - value_) * travel;
    juce::Rectangle<float> capRect(b.getCentreX() - capW * 0.5f, topY, capW, capH);

    if (capSprite_.isValid()) {
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(capSprite_, capRect, juce::RectanglePlacement::centred);
    } else {
        g.setColour(juce::Colour(0xff9da2a8));
        g.fillRoundedRectangle(capRect, 3.0f);
    }
}

void QLinkFader::updateFromY(float y) {
    float capH = getHeight() * 0.31f;
    float travel = std::max(1.0f, static_cast<float>(getHeight()) - capH);
    float norm = 1.0f - std::clamp((y - capH * 0.5f) / travel, 0.0f, 1.0f);
    setValue(norm, true);
}

void QLinkFader::mouseDown(const juce::MouseEvent& e) { updateFromY(e.position.y); }
void QLinkFader::mouseDrag(const juce::MouseEvent& e) { updateFromY(e.position.y); }
void QLinkFader::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) {
    setValue(value_ + wheel.deltaY * 0.06f, true);
}

// ============================================================================
// 5. HardwareButtonComponent
// ============================================================================
HardwareButtonComponent::HardwareButtonComponent(HardwareButton id, const juce::Image& idleImg, const juce::Image& downImg)
    : id_(id), idleImg_(idleImg), downImg_(downImg) {}

void HardwareButtonComponent::setLatchedGlow(bool lit, juce::Colour glowColour) {
    if (latchedGlow_ != lit || glowCol_ != glowColour) {
        latchedGlow_ = lit;
        glowCol_ = glowColour;
        repaint();
    }
}

void HardwareButtonComponent::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    const auto& img = isDown_ ? downImg_ : idleImg_;
    if (img.isValid()) {
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(img, b, juce::RectanglePlacement::stretchToFit);
    } else {
        g.setColour(isDown_ ? juce::Colours::grey : juce::Colours::lightgrey);
        g.fillRoundedRectangle(b.reduced(1.0f), 3.0f);
    }
    if (latchedGlow_) {
        g.setColour(glowCol_.withAlpha(0.32f));
        g.fillRoundedRectangle(b.reduced(2.0f), 3.0f);
        g.setColour(glowCol_.withAlpha(0.85f));
        g.drawRoundedRectangle(b.reduced(2.0f), 3.0f, 1.4f);
    }
}

void HardwareButtonComponent::mouseDown(const juce::MouseEvent&) {
    isDown_ = true;
    repaint();
    if (onPress) onPress(id_);
}

void HardwareButtonComponent::mouseUp(const juce::MouseEvent&) {
    isDown_ = false;
    repaint();
    if (onRelease) onRelease(id_);
}

// ============================================================================
// 6. CursorClusterComponent (4-Way Directional Keys)
// ============================================================================
CursorClusterComponent::CursorClusterComponent(const juce::Image& clusterSprite)
    : sprite_(clusterSprite) {}

void CursorClusterComponent::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    if (sprite_.isValid()) {
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(sprite_, b, juce::RectanglePlacement::stretchToFit);
    }
    if (pressedRegion_ >= 0) {
        juce::Rectangle<float> hl;
        if (pressedRegion_ == 0)      hl = b.withWidth(b.getWidth() * 0.30f);
        else if (pressedRegion_ == 1) hl = b.withLeft(b.getRight() - b.getWidth() * 0.30f);
        else if (pressedRegion_ == 2) hl = b.reduced(b.getWidth() * 0.31f, 0).withHeight(b.getHeight() * 0.48f);
        else                          hl = b.reduced(b.getWidth() * 0.31f, 0).withTop(b.getCentreY());
        g.setColour(juce::Colours::black.withAlpha(0.24f));
        g.fillRoundedRectangle(hl.reduced(2.0f), 3.0f);
    }
}

void CursorClusterComponent::mouseDown(const juce::MouseEvent& e) {
    float nx = e.position.x / std::max(1.0f, static_cast<float>(getWidth()));
    float ny = e.position.y / std::max(1.0f, static_cast<float>(getHeight()));
    HardwareButton dir = HardwareButton::CursorRight;
    if (nx < 0.31f)      { pressedRegion_ = 0; dir = HardwareButton::CursorLeft; }
    else if (nx > 0.69f) { pressedRegion_ = 1; dir = HardwareButton::CursorRight; }
    else if (ny < 0.50f) { pressedRegion_ = 2; dir = HardwareButton::CursorUp; }
    else                 { pressedRegion_ = 3; dir = HardwareButton::CursorDown; }
    repaint();
    if (onDirectionPressed) onDirectionPressed(dir);
}

void CursorClusterComponent::mouseUp(const juce::MouseEvent&) {
    pressedRegion_ = -1;
    repaint();
}

} // namespace gs2xll
