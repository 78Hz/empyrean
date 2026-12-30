#include "PluginEditor.h"

void LevelMeter::update (float peak)
{
    const auto wanted = juce::Decibels::gainToDecibels (peak, -90.0f);
    const auto next = juce::jmax (wanted, level - 1.6f, -90.0f);
    if (std::abs (next - level) > 0.05f)
    {
        level = next;
        repaint();
    }
}

void LevelMeter::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff0c1015));
    g.fillRoundedRectangle (area, 2.0f);

    const auto fraction = juce::jlimit (0.0f, 1.0f, (level + 60.0f) / 63.0f);
    g.setColour (level > 0.0f ? colours::warning : colours::neutral.withAlpha (0.85f));
    g.fillRoundedRectangle (area.withTrimmedTop (area.getHeight() * (1.0f - fraction)), 2.0f);
}

//==============================================================================
MainPanel::MainPanel (EmpyreanProcessor& p)
    : processor (p), presets (p), display (p),
      style (p.getParameters(), param::style, { "Natural and wide, with gentle movement",
                                                "Short paths and strong early reflections",
                                                "Dense and even, slightly dark",
                                                "Immediate density, no early reflections, metallic shimmer",
                                                "Coarse, chorused and band-limited, like early digital units" }),
      blendAttachment (p.getParameters(), param::blend, blend),
      routing (p.getParameters(), param::routing, "Parallel: both engines hear the input. IR into Algorithm: the response feeds the algorithm, for example real early reflections into an endless tail"),
      space (p.getParameters(), param::space, "Space", "Size of the room", colours::decay),
      decay (p.getParameters(), param::decay, "Decay", "Time for the middle of the spectrum to fall by 60 dB", colours::decay),
      distance (p.getParameters(), param::distance, "Distance", "From close to the source to far away in the room"),
      brightness (p.getParameters(), param::brightness, "Brightness", "Makes the treble ring shorter or longer", colours::decay),
      character (p.getParameters(), param::character, "Character", "From still and transparent to moving and chorused"),
      thickness (p.getParameters(), param::thickness, "Thickness", "Adds density and saturation inside the reverb"),
      shimmer (p.getParameters(), param::shimmer, "Shimmer", "Feeds a pitch-shifted copy of the tail back into the reverb"),
      preDelay (p.getParameters(), param::preDelay, "Pre-delay", "Time before the reverb starts"),
      width (p.getParameters(), param::width, "Width", "Stereo width of the reverb"),
      mix (p.getParameters(), param::mix, "Mix", "Balance of dry signal and reverb"),
      shimmerPitch (p.getParameters(), param::shimmerPitch, {}, "Pitch of the shimmer in semitones"),
      preDelaySync (p.getParameters(), param::preDelaySync, "Locks the pre-delay to the tempo"),
      freeze (p.getParameters(), param::freeze, "Freeze", "Holds the current tail of the algorithm forever, and mutes its input", colours::decay),
      response (p),
      duck (p.getParameters(), param::duck, "Ducking", "Lowers the reverb while the input is loud"),
      duckRelease (p.getParameters(), param::duckRelease, "Release", "How quickly the reverb returns after ducking"),
      gate (p.getParameters(), param::gate, "Gate", "Cuts the reverb off after the input falls below the threshold", colours::neutral),
      gateThreshold (p.getParameters(), param::gateThreshold, "Threshold", "Input level that opens the gate"),
      gateHold (p.getParameters(), param::gateHold, "Hold", "How long the gate stays open"),
      gateRelease (p.getParameters(), param::gateRelease, "Release", "How quickly the gate closes"),
      gateHoldSync (p.getParameters(), param::gateHoldSync, "Locks the hold time to the tempo"),
      output (p.getParameters(), param::output, "Output", "Overall output level")
{
    blend.setTitle ("Engine blend");
    blend.setTooltip ("Balance of the algorithm and the impulse response. Double-click for the algorithm alone");
    blend.setDoubleClickReturnValue (true, 0.0);

    // The pitch is a small draggable number under the shimmer amount.
    shimmerPitch.slider.setSliderStyle (juce::Slider::LinearBar);
    shimmerPitch.slider.setSliderSnapsToMousePosition (false);
    shimmerPitch.slider.setTitle ("Shimmer pitch");

    for (auto* c : std::initializer_list<juce::Component*> {
             &presets, &display, &style, &blend, &routing, &space, &decay, &distance, &brightness, &character, &thickness, &shimmer, &preDelay,
             &width, &mix, &shimmerPitch, &preDelaySync, &freeze, &response, &duck, &duckRelease, &gate, &gateThreshold, &gateHold, &gateRelease,
             &gateHoldSync, &output, &inputMeter, &outputMeter })
        addAndMakeVisible (c);

    timerCallback();
    startTimerHz (30);
}

void MainPanel::timerCallback()
{
    auto& meters = processor.getMeters();
    inputMeter.update (meters.inputPeak.exchange (0.0f));
    outputMeter.update (meters.outputPeak.exchange (0.0f));

    // Controls that have no effect at the moment are dimmed.
    const auto s = processor.getReader().engineSettings (processor.getTempo());
    const auto algorithm = s.blend < 1.0f;
    const auto set = [] (juce::Component& c, bool enabled)
    {
        if (c.isEnabled() != enabled)
        {
            c.setEnabled (enabled);
            c.repaint();
        }
    };
    const auto setKnob = [&] (Knob& knob, bool enabled) { set (knob.slider, enabled); set (knob, enabled); };

    for (auto* knob : { &space, &decay, &distance, &character, &thickness, &shimmer })
        setKnob (*knob, algorithm);
    set (style, algorithm);
    set (freeze, algorithm);
    setKnob (shimmerPitch, algorithm && s.shimmer > 0.0f);
    setKnob (duckRelease, s.dynamics.duckDecibels > 0.0f);
    for (auto* knob : { &gateThreshold, &gateRelease })
        setKnob (*knob, s.dynamics.gateEnabled);
    set (gateHoldSync, s.dynamics.gateEnabled);
    setKnob (gateHold, s.dynamics.gateEnabled && gateHoldSync.getSelectedItemIndex() <= 0);
    setKnob (preDelay, preDelaySync.getSelectedItemIndex() <= 0);
}

void MainPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (mainArea.toFloat(), 8.0f);
    g.fillRoundedRectangle (dynamicsArea.toFloat(), 8.0f);

    g.setFont (EmpyreanLookAndFeel::font (13.0f));
    g.setColour (colours::decay);
    g.drawText ("Algorithm", algorithmLabel, juce::Justification::centredRight);
    g.setColour (colours::response);
    g.drawText ("Impulse response", responseLabel, juce::Justification::centredLeft);
}

void MainPanel::resized()
{
    auto area = getLocalBounds();
    presets.setBounds (area.removeFromTop (48));
    area = area.withTrimmedLeft (12).withTrimmedRight (12).withTrimmedBottom (12);

    display.setBounds (area.removeFromTop (312));
    area.removeFromTop (10);

    auto engines = area.removeFromTop (28);
    style.setBounds (engines.removeFromLeft (360));
    engines.removeFromLeft (8);
    freeze.setBounds (engines.removeFromLeft (64));
    routing.setBounds (engines.removeFromRight (150));
    engines.removeFromRight (16);
    algorithmLabel = engines.removeFromLeft (92);
    responseLabel = engines.removeFromRight (108);
    blend.setBounds (engines.reduced (8, 0));
    area.removeFromTop (10);

    mainArea = area.removeFromTop (146);
    auto knobs = mainArea.reduced (8, 8);
    Knob* row[] { &space, &decay, &distance, &brightness, &character, &thickness, &shimmer, &preDelay, &width, &mix };
    const auto column = knobs.getWidth() / static_cast<int> (std::size (row));
    for (auto* knob : row)
    {
        auto cell = knobs.removeFromLeft (column);
        const auto isPrimary = knob == &space || knob == &decay || knob == &mix;
        knob->setBounds (isPrimary ? cell : cell.reduced (8, 0).withHeight (104));
        auto footer = cell.withTop (cell.getBottom() - 22).withSizeKeepingCentre (72, 20);
        if (knob == &shimmer)
            shimmerPitch.setBounds (footer.withTop (footer.getY() - 16));
        else if (knob == &preDelay)
            preDelaySync.setBounds (footer);
    }
    area.removeFromTop (10);

    response.setBounds (area.removeFromLeft (560));
    area.removeFromLeft (10);
    dynamicsArea = area;
    auto dynamics = area.reduced (8, 8);

    auto meterArea = dynamics.removeFromRight (18).reduced (0, 4);
    outputMeter.setBounds (meterArea.removeFromRight (7));
    inputMeter.setBounds (meterArea.removeFromRight (7 + 4).withTrimmedRight (4));
    dynamics.removeFromRight (4);

    const auto cell = dynamics.getWidth() / 6;
    const auto place = [&dynamics, cell] (Knob& knob) { knob.setBounds (dynamics.removeFromLeft (cell).withHeight (86)); };
    place (duck);
    place (duckRelease);
    place (gateThreshold);
    place (gateHold);
    place (gateRelease);
    place (output);
    gate.setBounds (gateThreshold.getBounds().withY (gateThreshold.getBottom() + 2).withHeight (20).reduced (6, 0));
    gateHoldSync.setBounds (gateHold.getBounds().withY (gateHold.getBottom() + 2).withHeight (20).reduced (2, 0));
}

//==============================================================================
EmpyreanEditor::EmpyreanEditor (EmpyreanProcessor& p)
    : AudioProcessorEditor (p), plugin (p), panel (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (panel);

    // Setting the limits resizes the editor, so the stored size has to be read first.
    const auto storedSize = plugin.editorSize;
    constexpr auto width = MainPanel::kWidth, height = MainPanel::kHeight;
    setResizable (true, true);
    setResizeLimits (width * 6 / 10, height * 6 / 10, width * 2, height * 2);
    getConstrainer()->setFixedAspectRatio (static_cast<double> (width) / height);
    setSize (storedSize.x, storedSize.y);
}

EmpyreanEditor::~EmpyreanEditor()
{
    setLookAndFeel (nullptr);
}

void EmpyreanEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
}

void EmpyreanEditor::resized()
{
    plugin.editorSize = { getWidth(), getHeight() };
    const auto scale = juce::jmin (static_cast<float> (getWidth()) / MainPanel::kWidth, static_cast<float> (getHeight()) / MainPanel::kHeight);
    panel.setTransform (juce::AffineTransform::scale (scale));
    panel.setBounds (0, 0, MainPanel::kWidth, MainPanel::kHeight);
}

bool EmpyreanEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && panel.getResponsePanel().accepts (juce::File (files[0]));
}

void EmpyreanEditor::fileDragEnter (const juce::StringArray&, int, int)   { panel.getResponsePanel().setDropHighlight (true); }
void EmpyreanEditor::fileDragExit (const juce::StringArray&)              { panel.getResponsePanel().setDropHighlight (false); }

void EmpyreanEditor::filesDropped (const juce::StringArray& files, int, int)
{
    panel.getResponsePanel().setDropHighlight (false);
    panel.getResponsePanel().load (juce::File (files[0]));
}
