#pragma once

#include "../plugin/PluginProcessor.h"
#include "EmpyreanLookAndFeel.h"

/** The header: presets, undo, A/B comparison and bypass. */
class PresetBar : public juce::Component,
                  private juce::Timer
{
public:
    explicit PresetBar (EmpyreanProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void showMenu();
    void savePreset();

    EmpyreanProcessor& processor;
    juce::TextButton previous { "<" }, next { ">" }, menu, undo { "Undo" }, redo { "Redo" }, compare { "A" }, copy { "Copy" };
    ParameterToggle bypass;
    std::unique_ptr<juce::FileChooser> chooser;
};
