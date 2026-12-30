#include "ResponseLoader.h"
#include "../dsp/ReverbEngine.h"

ResponseLoader::ResponseLoader (emp::Convolver& c)
    : juce::Thread ("Impulse response loader"), convolver (c)
{
    formats.registerBasicFormats();
    startThread (Priority::low);
}

ResponseLoader::~ResponseLoader()
{
    ++latestRequest;        // makes a running render give up
    stopThread (5000);
}

void ResponseLoader::requestRender()
{
    ++latestRequest;
    notify();
}

void ResponseLoader::loadFile (const juce::File& file)
{
    {
        const std::scoped_lock lock (stateMutex);
        pendingFile = file;
    }
    notify();
}

void ResponseLoader::clear()
{
    setResponse (nullptr);
}

void ResponseLoader::setError (const juce::String& message)
{
    {
        const std::scoped_lock lock (stateMutex);
        error = message;
    }
    sendChangeMessage();
}

void ResponseLoader::setResponse (std::shared_ptr<const LoadedResponse> newResponse, const juce::String& newError)
{
    {
        const std::scoped_lock lock (stateMutex);
        response = std::move (newResponse);
        error = newError;
    }
    requestRender();
    sendChangeMessage();
}

void ResponseLoader::setShape (const emp::ResponseShape& newShape)
{
    {
        const std::scoped_lock lock (stateMutex);
        if (shape == newShape)
            return;
        shape = newShape;
    }
    requestRender();
}

void ResponseLoader::prepare (double newSampleRate, const emp::ResponseShape& newShape)
{
    std::shared_ptr<const LoadedResponse> current;
    {
        const std::scoped_lock lock (stateMutex);
        if (juce::exactlyEqual (sampleRate, newSampleRate) && shape == newShape && latestRequest == lastRendered)
            return;
        sampleRate = newSampleRate;
        shape = newShape;
        current = response;
    }
    render (current, newShape, newSampleRate, ++latestRequest);
}

void ResponseLoader::run()
{
    while (! threadShouldExit())
    {
        juce::File file;
        std::shared_ptr<const LoadedResponse> current;
        emp::ResponseShape currentShape;
        auto currentRate = 0.0;
        std::uint32_t request = 0;
        auto renderNeeded = false;

        {
            const std::scoped_lock lock (stateMutex);
            file = std::exchange (pendingFile, juce::File());
            request = latestRequest;
            renderNeeded = request != lastRendered && sampleRate > 0.0;
            current = response;
            currentShape = shape;
            currentRate = sampleRate;
        }

        if (file != juce::File())
        {
            auto loaded = read (std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file)), file.getFileNameWithoutExtension(), file);

            // A file that cannot be read must not take away the response that is in use.
            if (loaded != nullptr)
                setResponse (std::move (loaded));
            else
                setError ("Could not read \"" + file.getFileName() + "\"");
        }
        else if (renderNeeded)
        {
            render (current, currentShape, currentRate, request);
        }
        else
        {
            wait (-1);
        }
    }
}

void ResponseLoader::render (const std::shared_ptr<const LoadedResponse>& source, const emp::ResponseShape& currentShape, double rate, std::uint32_t request)
{
    const auto superseded = [this, request] { return latestRequest != request; };
    std::shared_ptr<const emp::ConvolutionKernel> kernel;

    if (source != nullptr)
    {
        constexpr auto maxSeconds = emp::ReverbEngine::kMaxResponseSeconds;
        const auto shaped = emp::shapeResponse (source->audio, source->analysis, currentShape, rate, maxSeconds, superseded);
        if (superseded())
            return;
        kernel = std::make_shared<const emp::ConvolutionKernel> (shaped.channels, static_cast<int> (maxSeconds * rate));
    }
    else
    {
        kernel = std::make_shared<const emp::ConvolutionKernel>();
    }

    const std::scoped_lock lock (kernelMutex, stateMutex);
    if (superseded())
        return;
    convolver.setKernel (std::move (kernel));
    lastRendered = request;
}

std::shared_ptr<const LoadedResponse> ResponseLoader::read (std::unique_ptr<juce::AudioFormatReader> reader, const juce::String& name, const juce::File& file,
                                                             juce::MemoryBlock embedded) const
{
    if (reader == nullptr || reader->numChannels == 0 || reader->sampleRate <= 0.0)
        return nullptr;

    const auto length = static_cast<int> (juce::jmin (reader->lengthInSamples, static_cast<juce::int64> (kMaxFileSeconds * reader->sampleRate)));
    if (length < 16)
        return nullptr;

    // Four channels are true stereo. Three, or five and more, are not a layout that is understood here.
    const auto channels = reader->numChannels == 1 ? 1 : (reader->numChannels == 4 ? 4 : 2);
    juce::AudioBuffer<float> buffer (channels, length);
    if (! reader->read (&buffer, 0, length, 0, true, true))
        return nullptr;

    const auto peak = buffer.getMagnitude (0, length);
    if (! (peak > 0.0f) || ! std::isfinite (peak))
        return nullptr;
    buffer.applyGain (0.99f / peak);

    auto result = std::make_shared<LoadedResponse>();
    result->audio.sampleRate = reader->sampleRate;
    for (int c = 0; c < channels; ++c)
        result->audio.channels.emplace_back (buffer.getReadPointer (c), buffer.getReadPointer (c) + length);
    result->analysis = emp::analyse (result->audio);
    result->name = name;
    result->file = file;
    result->embedded = embedded.isEmpty() ? encode (result->audio) : std::move (embedded);
    return result;
}

juce::MemoryBlock ResponseLoader::encode (const emp::ImpulseResponse& ir)
{
    juce::MemoryBlock block;
    if (ir.length() * ir.channels.size() > kMaxEmbeddedSamples)
        return block;

    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (block, false);
        const auto options = juce::AudioFormatWriterOptions().withSampleRate (ir.sampleRate)
                                                             .withNumChannels (static_cast<int> (ir.channels.size()))
                                                             .withBitsPerSample (24);
        const auto writer = juce::FlacAudioFormat().createWriterFor (stream, options);
        if (writer == nullptr)
            return {};

        std::vector<const float*> channels;
        for (const auto& c : ir.channels)
            channels.push_back (c.data());
        if (! writer->writeFromFloatArrays (channels.data(), static_cast<int> (channels.size()), static_cast<int> (ir.length())))
            return {};
    }

    return block;
}

std::shared_ptr<const LoadedResponse> ResponseLoader::getResponse() const
{
    const std::scoped_lock lock (stateMutex);
    return response;
}

juce::String ResponseLoader::getErrorMessage() const
{
    const std::scoped_lock lock (stateMutex);
    return error;
}

juce::ValueTree ResponseLoader::getState() const
{
    juce::ValueTree state (stateType);
    if (const auto r = getResponse())
    {
        state.setProperty ("name", r->name, nullptr);
        state.setProperty ("path", r->file.getFullPathName(), nullptr);
        if (! r->embedded.isEmpty())
            state.setProperty ("audio", juce::Base64::toBase64 (r->embedded.getData(), r->embedded.getSize()), nullptr);
    }
    return state;
}

void ResponseLoader::setState (const juce::ValueTree& state)
{
    const auto name = state["name"].toString();
    if (name.isEmpty())
    {
        if (getResponse() != nullptr)
            clear();
        return;
    }

    const auto path = state["path"].toString();
    const auto file = juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
    std::shared_ptr<const LoadedResponse> loaded;

    // The embedded copy comes first: it is what the session was made with.
    juce::MemoryOutputStream decoded;
    if (const auto audio = state["audio"].toString(); audio.isNotEmpty() && juce::Base64::convertFromBase64 (decoded, audio))
    {
        std::unique_ptr<juce::AudioFormatReader> reader (juce::FlacAudioFormat().createReaderFor (new juce::MemoryInputStream (decoded.getMemoryBlock()), true));
        loaded = read (std::move (reader), name, file, decoded.getMemoryBlock());
    }

    if (loaded == nullptr && file.existsAsFile())
        loaded = read (std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file)), name, file);

    if (loaded != nullptr)
        setResponse (std::move (loaded));
    else
        setResponse (nullptr, "\"" + name + "\" is missing");
}
