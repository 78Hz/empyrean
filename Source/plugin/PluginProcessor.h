#pragma once

#include "Parameters.h"
#include "PresetManager.h"
#include "ResponseLoader.h"

class EmpyreanProcessor final : public juce::AudioProcessor,
                                 private juce::Timer
{
public:
    EmpyreanProcessor();
    ~EmpyreanProcessor() override;

    void prepareToPlay (double sampleRate, int maximumBlockSize) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParameter; }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                             { return true; }

    const juce::String getName() const override                 { return JucePlugin_Name; }
    bool acceptsMidi() const override                           { return false; }
    bool producesMidi() const override                          { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override                               { return 1; }
    int getCurrentProgram() override                            { return 0; }
    void setCurrentProgram (int) override                       {}
    const juce::String getProgramName (int) override            { return {}; }
    void changeProgramName (int, const juce::String&) override  {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================
    juce::AudioProcessorValueTreeState& getParameters() noexcept   { return parameters; }
    const ParameterReader& getReader() const noexcept              { return reader; }
    juce::UndoManager& getUndoManager() noexcept                   { return undoManager; }
    ResponseLoader& getResponseLoader() noexcept                   { return responseLoader; }
    PresetManager& getPresets() noexcept                           { return presets; }
    emp::EngineMeters& getMeters() noexcept                       { return engine.getMeters(); }
    double getTempo() const noexcept                               { return tempo; }

    /** Everything that makes up a sound: parameters, impulse response and preset name. */
    juce::ValueTree captureState();
    void applyState (const juce::ValueTree&, bool keepMix = false);

    /** Sets a parameter from its natural value as one complete, undoable gesture. */
    void setParameterValue (const juce::String& id, float value);

    /** Sets up the algorithm to imitate the loaded impulse response. */
    void matchLoadedResponse();

    /** A/B comparison. */
    void switchComparison();
    void copyToOtherSlot();
    bool isShowingSlotB() const noexcept                           { return showingB; }

    juce::Point<int> editorSize { 1080, 700 };
    juce::String presetName { "Default" };

private:
    void timerCallback() override;

    emp::ReverbEngine engine;
    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState parameters;
    ParameterReader reader;
    juce::AudioProcessorParameter* bypassParameter = nullptr;
    ResponseLoader responseLoader;
    PresetManager presets;

    emp::EngineSettings lastSettings;
    std::atomic<double> tempo { 120.0 };
    juce::ValueTree otherSlot;
    bool showingB = false;

    static constexpr int kStateVersion = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EmpyreanProcessor)
};
