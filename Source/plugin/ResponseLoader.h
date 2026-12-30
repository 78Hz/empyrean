#pragma once

#include "../dsp/Convolver.h"
#include "../ir/ImpulseResponse.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>

/** An impulse response as loaded, with everything derived from it once. Immutable. */
struct LoadedResponse
{
    emp::ImpulseResponse audio;
    emp::ResponseAnalysis analysis;
    juce::String name;
    juce::File file;
    juce::MemoryBlock embedded;     // FLAC copy for the session, empty if the response is too long
};

/** Loads impulse responses and renders the shaped kernel for the convolver on a background thread.
    Broadcasts a change message whenever the response or the status changes. */
class ResponseLoader : public juce::ChangeBroadcaster,
                       private juce::Thread
{
public:
    explicit ResponseLoader (emp::Convolver&);
    ~ResponseLoader() override;

    void loadFile (const juce::File&);
    void clear();

    /** Requests a new kernel if the shape differs from the last one. Cheap to call often. */
    void setShape (const emp::ResponseShape&);

    /** Renders the kernel for a new sample rate before returning, so that offline renders are
        complete from the first sample. Call while no audio is being processed. */
    void prepare (double sampleRate, const emp::ResponseShape&);

    std::shared_ptr<const LoadedResponse> getResponse() const;
    juce::String getErrorMessage() const;

    juce::ValueTree getState() const;
    void setState (const juce::ValueTree&);

    juce::String getWildcard() const { return formats.getWildcardForAllFormats(); }

    static inline const juce::Identifier stateType { "ImpulseResponse" };

private:
    void run() override;
    void render (const std::shared_ptr<const LoadedResponse>&, const emp::ResponseShape&, double sampleRate, std::uint32_t request);
    std::shared_ptr<const LoadedResponse> read (std::unique_ptr<juce::AudioFormatReader>, const juce::String& name, const juce::File&,
                                                 juce::MemoryBlock embedded = {}) const;
    void setResponse (std::shared_ptr<const LoadedResponse>, const juce::String& error = {});
    void setError (const juce::String&);
    void requestRender();

    static juce::MemoryBlock encode (const emp::ImpulseResponse&);

    static constexpr double kMaxFileSeconds = 60.0;
    static constexpr std::size_t kMaxEmbeddedSamples = 6'000'000;

    emp::Convolver& convolver;
    juce::AudioFormatManager formats;

    mutable std::mutex stateMutex;              // guards the members up to `kernelMutex`
    std::shared_ptr<const LoadedResponse> response;
    juce::File pendingFile;
    emp::ResponseShape shape;
    double sampleRate = 0.0;
    juce::String error;

    std::mutex kernelMutex;                     // serialises calls to Convolver::setKernel
    std::atomic<std::uint32_t> latestRequest { 0 };
    std::uint32_t lastRendered = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ResponseLoader)
};
