#include "EmpyreanLookAndFeel.h"

EmpyreanLookAndFeel::EmpyreanLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, colours::background);
    setColour (juce::Slider::rotarySliderFillColourId, colours::neutral);
    setColour (juce::Slider::textBoxTextColourId, colours::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, colours::decay.withAlpha (0.35f));
    setColour (juce::Label::textColourId, colours::text);
    setColour (juce::TextButton::buttonColourId, colours::raised);
    setColour (juce::TextButton::buttonOnColourId, colours::neutral);
    setColour (juce::TextButton::textColourOffId, colours::dimText);
    setColour (juce::TextButton::textColourOnId, colours::background);
    setColour (juce::ComboBox::backgroundColourId, colours::raised);
    setColour (juce::ComboBox::textColourId, colours::text);
    setColour (juce::PopupMenu::backgroundColourId, colours::raised);
    setColour (juce::PopupMenu::textColourId, colours::text);
    setColour (juce::PopupMenu::headerTextColourId, colours::dimText);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, colours::outline.brighter (0.15f));
    setColour (juce::PopupMenu::highlightedTextColourId, colours::text);
    setColour (juce::TooltipWindow::backgroundColourId, colours::raised);
    setColour (juce::TooltipWindow::textColourId, colours::text);
    setColour (juce::TooltipWindow::outlineColourId, colours::outline);
    setColour (juce::TextEditor::backgroundColourId, colours::background);
    setColour (juce::TextEditor::textColourId, colours::text);
    setColour (juce::CaretComponent::caretColourId, colours::text);
}

juce::Font EmpyreanLookAndFeel::font (float height, bool bold)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

void EmpyreanLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float position, float startAngle, float endAngle, juce::Slider& slider)
{
    const auto area = juce::Rectangle<int> (x, y, width, height).toFloat();
    const auto radius = 0.5f * juce::jmin (area.getWidth(), area.getHeight()) - 3.0f;
    const auto centre = area.getCentre();
    const auto angle = startAngle + position * (endAngle - startAngle);
    const auto thickness = juce::jmax (2.5f, radius * 0.11f);
    const auto isActive = slider.isMouseOverOrDragging() && slider.isEnabled();
    const auto colour = slider.findColour (juce::Slider::rotarySliderFillColourId).withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.3f);

    const auto arc = [&] (float from, float to, juce::Colour c)
    {
        juce::Path path;
        path.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, from, to, true);
        g.setColour (c);
        g.strokePath (path, { thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded });
    };

    arc (startAngle, endAngle, colours::outline);

    // Ranges that extend to both sides of zero fill from zero.
    const auto isBipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
    const auto origin = isBipolar ? startAngle + static_cast<float> (slider.valueToProportionOfLength (0.0)) * (endAngle - startAngle) : startAngle;
    if (std::abs (angle - origin) > 0.01f)
        arc (juce::jmin (angle, origin), juce::jmax (angle, origin), isActive ? colour.brighter (0.25f) : colour);

    const auto body = radius - thickness * 1.6f;
    g.setGradientFill ({ colours::raised.brighter (isActive ? 0.16f : 0.09f), centre.x, centre.y - body,
                         colours::raised.darker (0.25f), centre.x, centre.y + body, false });
    g.fillEllipse (juce::Rectangle<float> (2.0f * body, 2.0f * body).withCentre (centre));

    juce::Path pointer;
    pointer.addRoundedRectangle (-1.25f, -body * 0.92f, 2.5f, body * 0.42f, 1.25f);
    g.setColour (slider.isEnabled() ? colours::text : colours::dimText.withAlpha (0.5f));
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (centre));
}

void EmpyreanLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float position, float minimum, float maximum,
                                        juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style != juce::Slider::LinearHorizontal)
    {
        // Bars are used as draggable numbers.
        const auto area = juce::Rectangle<int> (x, y, width, height).toFloat();
        g.setColour (colours::raised.brighter (slider.isMouseOverOrDragging() ? 0.1f : 0.0f));
        g.fillRoundedRectangle (area, 4.0f);
        juce::ignoreUnused (minimum, maximum);
        return;
    }

    const auto centreY = static_cast<float> (y) + 0.5f * static_cast<float> (height);
    const auto track = juce::Rectangle<float> (static_cast<float> (x), centreY - 2.0f, static_cast<float> (width), 4.0f);
    g.setGradientFill (juce::ColourGradient::horizontal (colours::decay, colours::response, track));
    g.setOpacity (0.8f);
    g.fillRoundedRectangle (track, 2.0f);
    g.setOpacity (1.0f);

    const auto thumb = juce::Rectangle<float> (12.0f, 20.0f).withCentre ({ position, centreY });
    g.setColour (slider.isMouseOverOrDragging() ? juce::Colours::white : colours::text);
    g.fillRoundedRectangle (thumb, 4.0f);
    g.setColour (colours::background);
    g.fillRect (thumb.withSizeKeepingCentre (1.5f, 10.0f));
}

juce::Label* EmpyreanLookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    auto* label = LookAndFeel_V4::createSliderTextBox (slider);
    label->setFont (font (12.5f));
    label->setJustificationType (juce::Justification::centred);
    label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return label;
}

void EmpyreanLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& colour, bool highlighted, bool down)
{
    const auto area = button.getLocalBounds().toFloat().reduced (0.5f);
    const auto radius = 5.0f;
    const auto left = button.isConnectedOnLeft(), right = button.isConnectedOnRight();
    juce::Path shape;
    shape.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), radius, radius, ! left, ! right, ! left, ! right);

    g.setColour (colour.brighter (down ? 0.2f : (highlighted ? 0.1f : 0.0f)).withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.4f));
    g.fillPath (shape);
}

void EmpyreanLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont (font (13.0f, button.getToggleState()));
    g.setColour (button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                       .withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.4f));
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (4, 0), juce::Justification::centred, 1);
}

void EmpyreanLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto area = juce::Rectangle<int> (width, height).toFloat().reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId).brighter (box.isMouseOver (true) ? 0.1f : 0.0f));
    g.fillRoundedRectangle (area, 5.0f);

    juce::Path arrow;
    const auto x = area.getRight() - 11.0f, y = area.getCentreY();
    arrow.addTriangle (x - 3.5f, y - 2.0f, x + 3.5f, y - 2.0f, x, y + 2.5f);
    g.setColour (colours::dimText);
    g.fillPath (arrow);
}

void EmpyreanLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (box.getLocalBounds().withTrimmedLeft (4).withTrimmedRight (17));
    label.setFont (getComboBoxFont (box));
}

//==============================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& name, const juce::String& help, juce::Colour colour)
    : slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow),
      title (name),
      attachment (state, id, slider)
{
    slider.setColour (juce::Slider::rotarySliderFillColourId, colour);
    slider.setTitle (name);
    slider.setTooltip (help);
    slider.setMouseDragSensitivity (220);
    slider.setVelocityModeParameters (1.0, 1, 0.0, true, juce::ModifierKeys::shiftModifier);

    if (const auto* p = state.getParameter (id))
        slider.setDoubleClickReturnValue (true, static_cast<double> (p->convertFrom0to1 (p->getDefaultValue())));

    addAndMakeVisible (slider);
}

void Knob::resized()
{
    slider.setBounds (getLocalBounds().withTrimmedTop (16));
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, getWidth(), 17);
}

void Knob::paint (juce::Graphics& g)
{
    g.setFont (EmpyreanLookAndFeel::font (12.5f));
    g.setColour (colours::dimText.withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (title, getLocalBounds().removeFromTop (16), juce::Justification::centred, 1);
}

ParameterToggle::ParameterToggle (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& label, const juce::String& help, juce::Colour colour)
    : juce::TextButton (label), attachment (state, id, *this)
{
    setClickingTogglesState (true);
    setTooltip (help);
    setColour (buttonOnColourId, colour);
}

ParameterChoice::ParameterChoice (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& help)
{
    if (const auto* choice = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id)))
    {
        addItemList (choice->choices, 1);
        setTitle (choice->getName (64));
    }
    setTooltip (help);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, id, *this);
}

SegmentedChoice::SegmentedChoice (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::StringArray& help)
    : attachment (*state.getParameter (id), [this] (float value)
      {
          for (int i = 0; i < buttons.size(); ++i)
              buttons[i]->setToggleState (i == juce::roundToInt (value), juce::dontSendNotification);
      })
{
    const auto& choices = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id))->choices;
    for (int i = 0; i < choices.size(); ++i)
    {
        auto* button = buttons.add (new juce::TextButton (choices[i], help[i]));
        button->setConnectedEdges ((i > 0 ? juce::Button::ConnectedOnLeft : 0) | (i < choices.size() - 1 ? juce::Button::ConnectedOnRight : 0));
        button->onClick = [this, i] { attachment.setValueAsCompleteGesture (static_cast<float> (i)); };
        addAndMakeVisible (button);
    }
    attachment.sendInitialUpdate();
}

void SegmentedChoice::resized()
{
    for (int i = 0; i < buttons.size(); ++i)
    {
        const auto left = i * getWidth() / buttons.size(), right = (i + 1) * getWidth() / buttons.size();
        buttons[i]->setBounds (left, 0, right - left - (i < buttons.size() - 1 ? 1 : 0), getHeight());
    }
}
