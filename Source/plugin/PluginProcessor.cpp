#include "PluginProcessor.h"
#include "../ui/PluginEditor.h"

EmpyreanProcessor::EmpyreanProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, &undoManager, "Parameters", param::createLayout()),
      reader (parameters),
      bypassParameter (parameters.getParameter (param::bypass)),
      responseLoader (engine.getConvolver()),
      presets (*this)
{
    // Kernels are rendered in the background, so shape parameters only need polling.
    startTimerHz (20);
}

EmpyreanProcessor::~EmpyreanProcessor()
{
    stopTimer();
}

bool EmpyreanProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    return (out == stereo && (in == stereo || in == mono)) || (out == mono && in == mono);
}

void EmpyreanProcessor::prepareToPlay (double sampleRate, int)
{
    // The kernel comes first, so that the engine can install it before the first block.
    responseLoader.prepare (sampleRate, reader.responseShape());
    lastSettings = reader.engineSettings (tempo);
    engine.setSettings (lastSettings);
    engine.prepare (sampleRate);
}

void EmpyreanProcessor::reset()
{
    engine.reset();
}

double EmpyreanProcessor::getTailLengthSeconds() const
{
    const auto s = reader.engineSettings (tempo);
    if (s.freeze && s.blend < 1.0f)
        return std::numeric_limits<double>::infinity();

    auto tail = 0.0;
    if (s.blend < 1.0f)
        for (int k = 0; k < emp::FrequencyGrid::points; k += emp::FrequencyGrid::pointsPerBand)
            tail = juce::jmax (tail, emp::algorithmDecaySeconds (s, emp::FrequencyGrid::point (k)));

    if (const auto response = responseLoader.getResponse(); response != nullptr && s.blend > 0.0f)
        tail = juce::jmax (tail, juce::jmin (emp::ReverbEngine::kMaxResponseSeconds, response->audio.seconds() * reader.responseShape().stretch));

    return tail + 0.001 * s.preDelayMs;
}

void EmpyreanProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numInputs = getTotalNumInputChannels(), numOutputs = getTotalNumOutputChannels();

    if (const auto* transport = getPlayHead())
        if (const auto position = transport->getPosition())
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 1.0)
                tempo = *bpm;

    if (const auto settings = reader.engineSettings (tempo); ! (settings == lastSettings))
    {
        lastSettings = settings;
        engine.setSettings (settings);
    }

    if (numOutputs >= 2)
    {
        if (numInputs == 1)
            buffer.copyFrom (1, 0, buffer, 0, 0, numSamples);
        engine.process (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples);
        return;
    }

    // Mono: the engine is stereo inside, and the left output is a complete reverb of its own.
    std::array<float, 256> right;
    auto* left = buffer.getWritePointer (0);
    for (int start = 0; start < numSamples; start += static_cast<int> (right.size()))
    {
        const auto count = juce::jmin (static_cast<int> (right.size()), numSamples - start);
        std::copy_n (left + start, count, right.begin());
        engine.process (left + start, right.data(), count);
    }
}

juce::AudioProcessorEditor* EmpyreanProcessor::createEditor()
{
    return new EmpyreanEditor (*this);
}

void EmpyreanProcessor::timerCallback()
{
    responseLoader.setShape (reader.responseShape());

    // Everything between two pauses in the user's movements becomes one undo step.
    if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown() && undoManager.getNumActionsInCurrentTransaction() > 0)
        undoManager.beginNewTransaction();
}

//==============================================================================
/** Mapping a value to the host's 0..1 range and back changes its last digits. Rounding to more
    precision than anyone can hear makes saving, loading and saving again give identical data. */
static double roundToSixDigits (double value)
{
    return juce::exactlyEqual (value, 0.0) ? 0.0 : juce::String::toDecimalStringWithSignificantFigures (value, 6).getDoubleValue();
}

juce::ValueTree EmpyreanProcessor::captureState()
{
    juce::ValueTree state ("Empyrean");
    state.setProperty ("version", kStateVersion, nullptr);
    state.setProperty ("preset", presetName, nullptr);

    auto values = parameters.copyState();
    for (auto value : values)
        value.setProperty ("value", roundToSixDigits (value["value"]), nullptr);

    state.appendChild (values, nullptr);
    state.appendChild (responseLoader.getState(), nullptr);
    return state;
}

void EmpyreanProcessor::applyState (const juce::ValueTree& state, bool keepMix)
{
    if (! state.hasType ("Empyrean"))
        return;

    const auto* mixValue = parameters.getRawParameterValue (param::mix);
    const auto mix = mixValue->load();

    if (const auto values = state.getChildWithName (parameters.state.getType()); values.isValid())
        parameters.replaceState (values.createCopy());

    presetName = state.getProperty ("preset", "Default").toString();
    responseLoader.setState (state.getChildWithName (ResponseLoader::stateType));

    if (keepMix)
        setParameterValue (param::mix, mix);

    undoManager.clearUndoHistory();
}

void EmpyreanProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    auto state = captureState();
    state.setProperty ("width", editorSize.x, nullptr);
    state.setProperty ("height", editorSize.y, nullptr);
    juce::MemoryOutputStream stream (destination, false);
    state.writeToStream (stream);
}

void EmpyreanProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::ValueTree::readFromData (data, static_cast<std::size_t> (size));
    if (! state.hasType ("Empyrean"))
        return;

    editorSize = { static_cast<int> (state.getProperty ("width", editorSize.x)), static_cast<int> (state.getProperty ("height", editorSize.y)) };
    applyState (state);
}

void EmpyreanProcessor::setParameterValue (const juce::String& id, float value)
{
    if (auto* p = parameters.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

void EmpyreanProcessor::matchLoadedResponse()
{
    const auto response = responseLoader.getResponse();
    if (response == nullptr || ! response->analysis.valid)
        return;

    const auto match = emp::matchAlgorithm (response->analysis);
    undoManager.beginNewTransaction();

    setParameterValue (param::style, static_cast<float> (match.style));
    setParameterValue (param::space, match.space);
    setParameterValue (param::decay, match.decaySeconds);
    setParameterValue (param::preDelay, match.preDelayMs);
    setParameterValue (param::preDelaySync, 0.0f);
    setParameterValue (param::brightness, 0.0f);
    setParameterValue (param::thickness, 0.0f);
    setParameterValue (param::shimmer, 0.0f);
    setParameterValue (param::blend, 0.0f);
    setParameterValue (param::routing, 0.0f);

    for (const auto curve : { param::Curve::decayEq, param::Curve::outputEq })
        for (int i = 0; i < emp::kEqBands; ++i)
        {
            const auto ids = param::bandIds (curve, i);
            const auto& band = (curve == param::Curve::decayEq ? match.decayEq : match.outputEq)[static_cast<std::size_t> (i)];
            setParameterValue (ids.enabled, band.enabled ? 1.0f : 0.0f);
            setParameterValue (ids.shape, static_cast<float> (band.shape));
            setParameterValue (ids.frequency, band.frequency);
            setParameterValue (ids.gain, band.gain);
            setParameterValue (ids.q, band.q);
        }
}

void EmpyreanProcessor::switchComparison()
{
    const auto current = captureState();
    applyState (otherSlot.isValid() ? otherSlot : current);
    otherSlot = current;
    showingB = ! showingB;
}

void EmpyreanProcessor::copyToOtherSlot()
{
    otherSlot = captureState();
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new EmpyreanProcessor();
}
