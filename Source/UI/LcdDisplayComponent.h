#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Engine/MpcTypes.h"

namespace gs2xll {

// ============================================================================
// Authentic 2-Line x 16-Character HD44780 Blue Backlit Dot-Matrix LCD Display
// Renders authentic 5x8 pixel character cells, custom quarter-note ♩ glyph,
// inverted field selection highlight, subtle glass reflection & pad bar 1..12!
// ============================================================================
class LcdDisplayComponent : public juce::Component {
public:
    LcdDisplayComponent();

    void setLcdState(const LcdState& state);
    void paint(juce::Graphics& g) override;

private:
    static const uint8_t* getGlyph5x7(unsigned char ch);

    LcdState state_;
};

} // namespace gs2xll
