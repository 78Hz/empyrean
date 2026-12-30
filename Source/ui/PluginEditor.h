#pragma once

#include "CurveDisplay.h"
#include "PresetBar.h"
#include "ResponsePanel.h"

/** Input or output level, with a slow fall. */
class LevelMeter : public juce::Component
{
public:
    void update (float peak);
    void paint (juce::Graphics&) override;

private:
    float level = -90.0f;
};

/** The complete interface at its design size. The editor scales it as a whole. */
class MainPanel : public juce::Component,
                  private juce::Timer
{
public:
    explicit MainPanel (EmpyreanProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

    ResponsePanel& getResponsePanel() noexcept { return response; }

    static constexpr int kWidth = 1080, kHeight = 700;

private:
    void timerCallback() override;

    EmpyreanProcessor& processor;
    PresetBar presets;
    CurveDisplay display;

    SegmentedChoice style;
    juce::Slider blend { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
    juce::AudioProcessorValueTreeState::SliderAttachment blendAttachment;
    ParameterChoice routing;
    juce::Rectangle<int> algorithmLabel, responseLabel;

    Knob space, decay, distance, brightness, character, thickness, shimmer, preDelay, width, mix;
    Knob shimmerPitch;
    ParameterChoice preDelaySync;
    ParameterToggle freeze;

    ResponsePanel response;

    Knob duck, duckRelease;
    ParameterToggle gate;
    Knob gateThreshold, gateHold, gateRelease;
    ParameterChoice gateHoldSync;
    Knob output;
    LevelMeter inputMeter, outputMeter;
    juce::Rectangle<int> mainArea, dynamicsArea;
};

class EmpyreanEditor final : public juce::AudioProcessorEditor,
                              public juce::FileDragAndDropTarget
{
public:
    explicit EmpyreanEditor (EmpyreanProcessor&);
    ~EmpyreanEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    EmpyreanProcessor& plugin;
    EmpyreanLookAndFeel lookAndFeel;
    MainPanel panel;
    juce::TooltipWindow tooltips { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EmpyreanEditor)
};
