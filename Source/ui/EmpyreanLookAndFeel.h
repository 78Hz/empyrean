#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

/** The palette carries meaning: ice blue is always decay, amber is always the output EQ, and violet
    is always the impulse response. */
namespace colours
{
    inline const juce::Colour background { 0xff11151b }, panel { 0xff191f28 }, raised { 0xff232b36 }, outline { 0xff2d3744 },
                              text { 0xffdbe3ec }, dimText { 0xff8a98a9 },
                              decay { 0xff62d0ff }, output { 0xffffb454 }, response { 0xffb79bff }, neutral { 0xffc3ceda },
                              warning { 0xffff7a6b };
}

class EmpyreanLookAndFeel : public juce::LookAndFeel_V4
{
public:
    EmpyreanLookAndFeel();

    static juce::Font font (float height, bool bold = false);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float position, float startAngle, float endAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float position, float minimum, float maximum,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool down, int x, int y, int w, int h, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override       { return font (12.5f); }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getPopupMenuFont() override                      { return font (14.0f); }
};

//==============================================================================
/** A titled rotary control bound to a parameter. */
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& id, const juce::String& title, const juce::String& help,
          juce::Colour colour = colours::neutral);

    void resized() override;
    void paint (juce::Graphics&) override;

    juce::Slider slider;

private:
    juce::String title;
    juce::AudioProcessorValueTreeState::SliderAttachment attachment;
};

/** A button that switches a parameter on and off. */
class ParameterToggle : public juce::TextButton
{
public:
    ParameterToggle (juce::AudioProcessorValueTreeState&, const juce::String& id, const juce::String& text, const juce::String& help, juce::Colour);

private:
    juce::AudioProcessorValueTreeState::ButtonAttachment attachment;
};

/** A drop-down for a choice parameter. */
class ParameterChoice : public juce::ComboBox
{
public:
    ParameterChoice (juce::AudioProcessorValueTreeState&, const juce::String& id, const juce::String& help);

private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
};

/** A choice parameter shown as a row of buttons. */
class SegmentedChoice : public juce::Component
{
public:
    SegmentedChoice (juce::AudioProcessorValueTreeState&, const juce::String& id, const juce::StringArray& help);

    void resized() override;

private:
    juce::OwnedArray<juce::TextButton> buttons;
    juce::ParameterAttachment attachment;
};
