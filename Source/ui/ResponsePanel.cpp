#include "ResponsePanel.h"

ResponsePanel::ResponsePanel (EmpyreanProcessor& p)
    : processor (p),
      reverse (p.getParameters(), param::irReverse, "Reverse", "Play the impulse response backwards", colours::response),
      size (p.getParameters(), param::irStretch, "Size", "Stretches the response, as if the room were larger or smaller", colours::response),
      decay (p.getParameters(), param::irDecay, "Decay", "Shortens or lengthens the tail without changing its colour", colours::response),
      attack (p.getParameters(), param::irAttack, "Attack", "Fades the response in", colours::response),
      level (p.getParameters(), param::irGain, "Level", "Level of the impulse response in the blend", colours::response)
{
    setTitle ("Impulse response");
    loadButton.setTooltip ("Load a WAV, AIFF, FLAC or Ogg file. Four-channel files are treated as true stereo (LL, LR, RL, RR)");
    loadButton.onClick = [this] { browse(); };
    clearButton.setTooltip ("Remove the impulse response");
    clearButton.onClick = [this] { processor.getResponseLoader().clear(); };
    matchButton.setTooltip ("Set up the algorithm to imitate this impulse response: decay times, tone and pre-delay");
    matchButton.onClick = [this] { processor.matchLoadedResponse(); };

    for (auto* c : std::initializer_list<juce::Component*> { &loadButton, &clearButton, &matchButton, &reverse, &size, &decay, &attack, &level })
        addAndMakeVisible (c);

    processor.getResponseLoader().addChangeListener (this);
    shape = processor.getReader().responseShape();
    changeListenerCallback (nullptr);
    startTimerHz (20);
}

ResponsePanel::~ResponsePanel()
{
    processor.getResponseLoader().removeChangeListener (this);
}

void ResponsePanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    response = processor.getResponseLoader().getResponse();
    const auto isLoaded = response != nullptr;
    for (auto* c : std::initializer_list<juce::Component*> { &clearButton, &matchButton, &reverse })
        c->setEnabled (isLoaded);
    for (auto* knob : { &size, &decay, &attack, &level })
    {
        knob->slider.setEnabled (isLoaded);
        knob->repaint();
    }
    rebuildWaveform();
    repaint();
}

void ResponsePanel::timerCallback()
{
    if (const auto newShape = processor.getReader().responseShape(); ! (newShape == shape))
    {
        shape = newShape;
        repaint (waveform);
    }
}

void ResponsePanel::rebuildWaveform()
{
    peaks.assign (static_cast<std::size_t> (juce::jmax (0, waveform.getWidth())), 0.0f);
    if (response == nullptr)
        return;

    const auto length = response->audio.length();
    for (std::size_t x = 0; x < peaks.size(); ++x)
    {
        const auto from = x * length / peaks.size(), to = juce::jmax (from + 1, (x + 1) * length / peaks.size());
        for (const auto& channel : response->audio.channels)
            for (auto i = from; i < to && i < length; ++i)
                peaks[x] = juce::jmax (peaks[x], std::abs (channel[i]));

        // Shown over a 60 dB range: on a linear scale, most of a tail is invisible.
        peaks[x] = juce::jlimit (0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels (peaks[x], -100.0f) / 60.0f);
    }
}

void ResponsePanel::resized()
{
    auto area = getLocalBounds().reduced (12, 8);
    auto knobs = area.removeFromRight (248);
    area.removeFromRight (10);
    for (auto* knob : { &size, &decay, &attack, &level })
        knob->setBounds (knobs.removeFromLeft (62).withTrimmedTop (14).withHeight (92));

    area.removeFromTop (20);
    auto buttons = area.removeFromBottom (24);
    area.removeFromBottom (7);
    waveform = area;

    const auto width = (buttons.getWidth() - 15) / 4;
    for (auto* button : std::initializer_list<juce::Button*> { &loadButton, &matchButton, &reverse, &clearButton })
    {
        button->setBounds (buttons.removeFromLeft (width));
        buttons.removeFromLeft (5);
    }
    rebuildWaveform();
}

float ResponsePanel::xFor (float position) const
{
    return static_cast<float> (waveform.getX()) + position * static_cast<float> (waveform.getWidth());
}

void ResponsePanel::paint (juce::Graphics& g)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);

    auto header = getLocalBounds().reduced (12, 8).removeFromTop (16).withRight (waveform.getRight());
    g.setFont (EmpyreanLookAndFeel::font (12.5f, true));
    g.setColour (colours::response);

    const auto error = processor.getResponseLoader().getErrorMessage();
    if (error.isNotEmpty())
    {
        g.setColour (colours::warning);
        g.drawFittedText (error, header, juce::Justification::centredLeft, 1);
    }
    else if (response != nullptr)
    {
        static const juce::String layouts[] { "mono", "stereo", "", "true stereo" };
        const auto details = juce::String (response->audio.seconds(), 2) + " s, " + layouts[juce::jlimit<std::size_t> (0, 3, response->audio.channels.size() - 1)];
        g.drawFittedText (response->name, header.withTrimmedRight (110), juce::Justification::centredLeft, 1);
        g.setFont (EmpyreanLookAndFeel::font (12.0f));
        g.setColour (colours::dimText);
        g.drawText (details, header, juce::Justification::centredRight);
    }
    else
    {
        g.drawText ("Impulse response", header, juce::Justification::centredLeft);
    }

    const auto area = waveform.toFloat();
    g.setColour (juce::Colour (0xff0c1015));
    g.fillRoundedRectangle (area, 5.0f);

    if (response == nullptr)
    {
        g.setColour (colours::dimText);
        g.setFont (EmpyreanLookAndFeel::font (12.5f));
        g.drawText ("Drop an audio file here, or press Load", area, juce::Justification::centred);
    }
    else
    {
        const auto centre = area.getCentreY();
        juce::Path outline;
        outline.startNewSubPath (area.getX(), centre);
        const auto x = [&area] (std::size_t i) { return area.getX() + static_cast<float> (i); };
        const auto half = [&] (std::size_t i) { return juce::jmax (0.5f, 0.46f * area.getHeight() * peaks[i]); };
        for (std::size_t i = 0; i < peaks.size(); ++i)
            outline.lineTo (x (i), centre - half (i));
        for (auto i = peaks.size(); i-- > 0;)
            outline.lineTo (x (i), centre + half (i));
        outline.closeSubPath();

        // The part between the handles is bright, the rest is dim.
        g.setColour (colours::response.withAlpha (0.2f));
        g.fillPath (outline);
        {
            const juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (juce::Rectangle<float>::leftTopRightBottom (xFor (shape.start), area.getY(), xFor (shape.end), area.getBottom()).toNearestInt());
            g.setColour (colours::response.withAlpha (0.85f));
            g.fillPath (outline);
        }

        g.setColour (colours::text);
        for (const auto position : { shape.start, shape.end })
        {
            const auto handle = juce::jlimit (area.getX() + 1.0f, area.getRight() - 1.0f, xFor (position));
            g.fillRect (handle - 1.0f, area.getY(), 2.0f, area.getHeight());
            g.fillRoundedRectangle (juce::Rectangle<float> (7.0f, 14.0f).withCentre ({ handle, centre }), 2.5f);
        }
    }

    if (dropHighlight)
    {
        g.setColour (colours::response);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 8.0f, 2.0f);
    }
}

ResponsePanel::Handle ResponsePanel::handleAt (juce::Point<int> p) const
{
    if (response == nullptr || ! waveform.expanded (6, 0).contains (p))
        return Handle::none;

    const auto toStart = std::abs (static_cast<float> (p.x) - xFor (shape.start)), toEnd = std::abs (static_cast<float> (p.x) - xFor (shape.end));
    if (juce::jmin (toStart, toEnd) > 9.0f)
        return Handle::none;
    return toStart < toEnd ? Handle::start : Handle::end;
}

void ResponsePanel::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (handleAt (e.getPosition()) != Handle::none ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void ResponsePanel::mouseDown (const juce::MouseEvent& e)
{
    dragging = handleAt (e.getPosition());
    if (dragging != Handle::none)
        processor.getParameters().getParameter (dragging == Handle::start ? param::irStart : param::irEnd)->beginChangeGesture();
    else if (response == nullptr && waveform.contains (e.getPosition()))
        browse();
}

void ResponsePanel::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Handle::none)
        return;

    const auto position = static_cast<float> (e.x - waveform.getX()) / static_cast<float> (waveform.getWidth());
    if (dragging == Handle::start)
        processor.getParameters().getParameter (param::irStart)->setValueNotifyingHost (juce::jlimit (0.0f, shape.end - 0.01f, position));
    else
        processor.getParameters().getParameter (param::irEnd)->setValueNotifyingHost (juce::jlimit (shape.start + 0.01f, 1.0f, position));
    timerCallback();
}

void ResponsePanel::mouseUp (const juce::MouseEvent&)
{
    if (dragging != Handle::none)
        processor.getParameters().getParameter (dragging == Handle::start ? param::irStart : param::irEnd)->endChangeGesture();
    dragging = Handle::none;
}

void ResponsePanel::browse()
{
    const auto folder = response != nullptr && response->file.existsAsFile() ? response->file.getParentDirectory()
                                                                             : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Load impulse response", folder, processor.getResponseLoader().getWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& result)
    {
        if (safe != nullptr && result.getResult() != juce::File())
            safe->load (result.getResult());
    });
}

void ResponsePanel::load (const juce::File& file)
{
    // Someone who loads a first response wants to hear it.
    const auto& state = processor.getParameters();
    if (response == nullptr && state.getRawParameterValue (param::blend)->load() <= 0.0f)
        processor.setParameterValue (param::blend, 1.0f);

    processor.setParameterValue (param::irStart, 0.0f);
    processor.setParameterValue (param::irEnd, 1.0f);
    processor.getResponseLoader().loadFile (file);
}

void ResponsePanel::setDropHighlight (bool shouldHighlight)
{
    dropHighlight = shouldHighlight;
    repaint();
}

bool ResponsePanel::accepts (const juce::File& file) const
{
    return file.hasFileExtension (processor.getResponseLoader().getWildcard().removeCharacters ("*"));
}
