#pragma once

#include "../plugin/PluginProcessor.h"
#include "EmpyreanLookAndFeel.h"

/** Everything about the impulse response: loading, trimming, shaping, and matching the algorithm to it. */
class ResponsePanel : public juce::Component,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    explicit ResponsePanel (EmpyreanProcessor&);
    ~ResponsePanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /** Loads a file and makes sure that it can be heard. */
    void load (const juce::File&);
    void setDropHighlight (bool);
    bool accepts (const juce::File&) const;

private:
    enum class Handle { none, start, end };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void browse();
    void rebuildWaveform();
    Handle handleAt (juce::Point<int>) const;
    float xFor (float position) const;

    EmpyreanProcessor& processor;
    emp::ResponseShape shape;
    std::shared_ptr<const LoadedResponse> response;
    std::vector<float> peaks;
    juce::Rectangle<int> waveform;
    Handle dragging = Handle::none;
    bool dropHighlight = false;

    juce::TextButton loadButton { "Load" }, clearButton { "Clear" }, matchButton { "Match" };
    ParameterToggle reverse;
    Knob size, decay, attack, level;
    std::unique_ptr<juce::FileChooser> chooser;
};
