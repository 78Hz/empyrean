// Tests of the plug-in around the engine. With a path as argument, also writes images of the editor there.

#include "plugin/PluginProcessor.h"
#include "ui/PluginEditor.h"

#include <cstdio>

static int failures = 0;

static void check (bool condition, const juce::String& description)
{
    std::printf ("%s  %s\n", condition ? "ok    " : "FAILED", description.toRawUTF8());
    failures += condition ? 0 : 1;
}

static void runMessages (int milliseconds)
{
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (milliseconds);
    while (juce::Time::getMillisecondCounter() < end)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
}

static bool waitFor (const std::function<bool()>& condition)
{
    for (int i = 0; i < 400 && ! condition(); ++i)
        runMessages (10);
    return condition();
}

static juce::File writeResponse (int channels)
{
    juce::Random random (1);
    juce::AudioBuffer<float> audio (channels, 48000 * 2);
    for (int c = 0; c < channels; ++c)
        for (int n = 0; n < audio.getNumSamples(); ++n)
            audio.setSample (c, n, (random.nextFloat() - 0.5f) * std::exp (-6.9f * static_cast<float> (n) / 72000.0f));

    const auto file = juce::File::createTempFile (".wav");
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    const auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (channels).withBitsPerSample (24));
    writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    return file;
}

/** Response to an impulse, starting with the very first block after preparing. */
static juce::AudioBuffer<float> impulseResponse (EmpyreanProcessor& p, double sampleRate, int length)
{
    p.setRateAndBufferSizeDetails (sampleRate, 512);
    p.prepareToPlay (sampleRate, 512);

    juce::AudioBuffer<float> result (2, length);
    result.clear();
    result.setSample (0, 0, 0.5f);
    result.setSample (1, 0, 0.5f);

    juce::MidiBuffer midi;
    for (int start = 0; start < length; start += 512)
    {
        juce::AudioBuffer<float> block (result.getArrayOfWritePointers(), 2, start, juce::jmin (512, length - start));
        p.processBlock (block, midi);
    }
    return result;
}

static float difference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    auto worst = 0.0f;
    for (int n = 0; n < a.getNumSamples(); ++n)
        worst = juce::jmax (worst, std::abs (a.getSample (0, n) - b.getSample (0, n)));
    return worst;
}

static void testState()
{
    const auto file = writeResponse (2);
    EmpyreanProcessor a;
    a.setParameterValue (param::blend, 1.0f);
    a.setParameterValue (param::mix, 1.0f);
    a.setParameterValue (param::space, 0.77f);
    a.getResponseLoader().loadFile (file);
    check (waitFor ([&] { return a.getResponseLoader().getResponse() != nullptr; }), "a WAV file loads");

    const auto expected = impulseResponse (a, 48000.0, 60000);
    check (expected.getMagnitude (0, 1000) > 0.001f, "convolution sounds from the first block after preparing");

    juce::MemoryBlock saved;
    a.getStateInformation (saved);
    file.deleteFile();

    EmpyreanProcessor b;
    b.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    check (b.getResponseLoader().getResponse() != nullptr, "the session contains the impulse response, even when its file is gone");
    check (std::abs (b.getParameters().getRawParameterValue (param::space)->load() - 0.77f) < 1.0e-5f, "parameters are restored");
    check (difference (expected, impulseResponse (b, 48000.0, 60000)) < 1.0e-4f, "a restored session sounds the same");

    juce::MemoryBlock again;
    b.getStateInformation (again);
    check (saved == again, "saving a restored session gives identical data");

    const juce::String garbage ("not a session at all, just some text");
    b.setStateInformation (garbage.toRawUTF8(), static_cast<int> (garbage.getNumBytesAsUTF8()));
    check (b.getResponseLoader().getResponse() != nullptr, "invalid data leaves the settings alone");
}

static void testTrueStereoAndMatch()
{
    const auto file = writeResponse (4);
    EmpyreanProcessor p;
    p.getResponseLoader().loadFile (file);
    check (waitFor ([&] { return p.getResponseLoader().getResponse() != nullptr; }) && p.getResponseLoader().getResponse()->audio.channels.size() == 4,
           "a four-channel file loads as true stereo");

    p.matchLoadedResponse();
    const auto decay = p.getParameters().getRawParameterValue (param::decay)->load();
    check (std::abs (decay - 1.5f) < 0.15f, "matching finds the decay time (1.5 s expected, " + juce::String (decay, 2) + " s found)");

    p.getResponseLoader().loadFile (juce::File::getSpecialLocation (juce::File::currentExecutableFile));
    check (waitFor ([&] { return p.getResponseLoader().getErrorMessage().isNotEmpty(); }) && p.getResponseLoader().getResponse() != nullptr,
           "a file that is not audio is reported, and the old response stays");
    file.deleteFile();
}

static void testPresets()
{
    EmpyreanProcessor p;
    auto allGood = true;
    for (int i = 0; i < static_cast<int> (p.getPresets().entries().size()); ++i)
    {
        p.getPresets().load (i);
        p.setParameterValue (param::mix, 1.0f);
        const auto ir = impulseResponse (p, 44100.0, 44100);
        const auto energy = 2.0 * std::pow (ir.getRMSLevel (0, 0, 44100), 2.0f) * 44100.0;
        const auto good = std::isfinite (energy) && energy > 0.01 && ir.getMagnitude (0, 44100) < 2.0f;
        if (! good)
            std::printf ("        %s: energy %.4f\n", p.getPresets().currentName().toRawUTF8(), energy);
        allGood = allGood && good;
    }
    check (allGood, "every preset produces a sane reverb");

    p.getPresets().mixLocked = true;
    p.setParameterValue (param::mix, 0.9f);
    p.getPresets().step (1);
    check (std::abs (p.getParameters().getRawParameterValue (param::mix)->load() - 0.9f) < 1.0e-4f, "a locked mix survives a preset change");
}

static void testComparisonAndUndo()
{
    EmpyreanProcessor p;
    const auto space = [&] { return p.getParameters().getRawParameterValue (param::space)->load(); };
    p.setParameterValue (param::space, 0.2f);
    p.switchComparison();
    p.setParameterValue (param::space, 0.9f);
    p.switchComparison();
    const auto first = space();
    p.switchComparison();
    check (std::abs (first - 0.2f) < 1.0e-4f && std::abs (space() - 0.9f) < 1.0e-4f, "A and B keep their own settings");

    runMessages (200);
    p.setParameterValue (param::space, 0.4f);
    runMessages (700);
    p.getUndoManager().undo();
    runMessages (100);
    check (std::abs (space() - 0.9f) < 1.0e-4f, "undo restores the previous value");
}

static void testLayouts()
{
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    for (const auto& [in, out] : { std::pair { mono, mono }, std::pair { mono, stereo }, std::pair { stereo, stereo } })
    {
        EmpyreanProcessor p;
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (in);
        layout.outputBuses.add (out);
        auto good = p.setBusesLayout (layout);
        p.setRateAndBufferSizeDetails (96000.0, 300);
        p.prepareToPlay (96000.0, 300);

        juce::AudioBuffer<float> buffer (juce::jmax (in.size(), out.size()), 300);
        juce::MidiBuffer midi;
        auto peak = 0.0f;
        for (int i = 0; i < 100; ++i)
        {
            buffer.clear();
            if (i == 0)
                buffer.setSample (0, 0, 1.0f);
            p.processBlock (buffer, midi);
            peak = juce::jmax (peak, buffer.getMagnitude (out.size() - 1, 0, 300));
        }
        check (good && peak > 1.0e-4f, in.getDescription() + " to " + out.getDescription() + " works");
    }
}

static void testEditor (const juce::File& imageFolder)
{
    EmpyreanProcessor p;
    const auto file = writeResponse (2).getSiblingFile ("Stone Chapel.wav");
    writeResponse (2).moveFileTo (file);
    p.getResponseLoader().loadFile (file);
    waitFor ([&] { return p.getResponseLoader().getResponse() != nullptr; });

    const auto setBand = [&] (param::Curve curve, int index, float shape, float frequency, float gain, float q)
    {
        const auto ids = param::bandIds (curve, index);
        p.setParameterValue (ids.enabled, 1.0f);
        p.setParameterValue (ids.shape, shape);
        p.setParameterValue (ids.frequency, frequency);
        p.setParameterValue (ids.gain, gain);
        p.setParameterValue (ids.q, q);
    };
    setBand (param::Curve::decayEq, 0, 1, 170.0f, -1.0f, 0.7f);
    setBand (param::Curve::decayEq, 1, 0, 900.0f, 0.7f, 1.0f);
    setBand (param::Curve::decayEq, 2, 2, 7000.0f, 0.6f, 0.7f);
    setBand (param::Curve::outputEq, 0, 3, 90.0f, 0.0f, 0.71f);
    setBand (param::Curve::outputEq, 1, 0, 2600.0f, -5.0f, 0.9f);
    p.setParameterValue (param::blend, 0.35f);
    p.setParameterValue (param::mix, 0.5f);

    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    const std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditorAndMakeActive());
    check (editor != nullptr && editor->getWidth() == MainPanel::kWidth, "the editor opens at its design size");
    editor->addToDesktop (0);
    editor->setVisible (true);

    juce::Random random (2);
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    auto low = 0.0f;
    const auto play = [&] (int blocks)
    {
        for (int i = 0; i < blocks; ++i)
        {
            for (int n = 0; n < 512; ++n)
            {
                low += 0.05f * ((random.nextFloat() - 0.5f) - low);
                const auto x = 0.8f * low + 0.05f * (random.nextFloat() - 0.5f);
                buffer.setSample (0, n, x);
                buffer.setSample (1, n, x);
            }
            p.processBlock (buffer, midi);
            runMessages (8);
        }
    };
    play (120);

    const auto snapshot = [&] (const juce::String& name)
    {
        if (imageFolder == juce::File())
            return;
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.5f);
        const auto target = imageFolder.getChildFile (name);
        target.deleteFile();
        juce::FileOutputStream stream (target);
        juce::PNGImageFormat().writeImageToStream (image, stream);
    };
    snapshot ("editor.png");

    // A click on the first decay point selects it and shows its controls.
    std::function<CurveDisplay* (juce::Component&)> find = [&] (juce::Component& c) -> CurveDisplay*
    {
        if (auto* d = dynamic_cast<CurveDisplay*> (&c))
            return d;
        for (auto* child : c.getChildren())
            if (auto* d = find (*child))
                return d;
        return nullptr;
    };
    auto* display = find (*editor);
    const auto event = [&] (juce::Point<float> position, juce::Point<float> down, int clicks)
    {
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 display, display, juce::Time::getCurrentTime(), down, juce::Time::getCurrentTime(), clicks, position != down);
    };

    const juce::Point<float> empty { 0.62f * static_cast<float> (display->getWidth()), 100.0f };
    const auto ids = param::bandIds (param::Curve::decayEq, 3);
    display->mouseDoubleClick (event (empty, empty, 2));
    check (p.getParameters().getRawParameterValue (ids.enabled)->load() > 0.5f, "a double-click adds a decay point");

    const auto before = p.getParameters().getRawParameterValue (ids.frequency)->load();
    const auto gainBefore = p.getParameters().getRawParameterValue (ids.gain)->load();
    display->mouseDown (event (empty, empty, 1));
    display->mouseDrag (event (empty.translated (60.0f, 60.0f), empty, 1));
    display->mouseUp (event (empty.translated (60.0f, 60.0f), empty, 1));
    check (p.getParameters().getRawParameterValue (ids.frequency)->load() > before && p.getParameters().getRawParameterValue (ids.gain)->load() < gainBefore,
           "dragging it changes frequency and decay time");
    play (20);
    snapshot ("editor-band.png");

    p.setParameterValue (param::blend, 1.0f);
    p.setParameterValue (param::gate, 1.0f);
    p.setParameterValue (param::duck, 6.0f);
    play (20);
    snapshot ("editor-response.png");
    file.deleteFile();
}

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI initialiser;
    testState();
    testTrueStereoAndMatch();
    testPresets();
    testComparisonAndUndo();
    testLayouts();

   #if JUCE_LINUX
    const auto hasDisplay = juce::SystemStats::getEnvironmentVariable ("DISPLAY", {}).isNotEmpty();
   #else
    constexpr auto hasDisplay = true;
   #endif
    if (hasDisplay)
        testEditor (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]) : juce::File());

    std::printf ("\n%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
