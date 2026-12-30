#pragma once

#include "Common.h"
#include "Fft.h"
#include <atomic>
#include <vector>

namespace emp
{

/** Partition layout of the convolver.

    The first 128 taps run in the time domain, so there is no latency. The rest is split into three
    uniformly partitioned stages. The larger two start two partitions into the response, which leaves a
    whole partition period in which to compute each result: their work is cut into small jobs and spread
    evenly over that time. The load per callback stays flat, with no worker threads to be scheduled late. */
struct PartitionLayout
{
    static constexpr int kHead = 128;
    static constexpr int kStages = 3;

    struct Stage
    {
        int partition;        // samples
        int offset;           // first tap covered by the stage
        int end;              // one past the last tap, or 0 for "all that remain"
        int fadeBlocks;       // length of the cross-fade between kernels, in partitions
        bool distributed;
    };

    static constexpr std::array<Stage, kStages> stages { {
        { 128,  128,   2048,  8, false },
        { 1024, 2048,  16384, 2, true },
        { 8192, 16384, 0,     1, true }
    } };
};

/** An impulse response prepared for the convolver. Immutable once built. */
class ConvolutionKernel
{
public:
    /** A silent kernel, used until a response is loaded. */
    ConvolutionKernel();

    /** Paths are LL and RR for one- or two-channel responses, and LL, LR, RL, RR for true stereo. */
    ConvolutionKernel (const std::vector<std::vector<float>>& channels, int maxSamples);

    struct Path { int input, output; std::size_t channel; };

    int numPaths() const noexcept              { return pathCount; }
    const Path& path (int i) const noexcept    { return paths[static_cast<std::size_t> (i)]; }
    int length() const noexcept                { return numSamples; }

    /** Increases with every kernel built, so "older" is well defined. */
    std::uint64_t serial() const noexcept      { return serialNumber; }

    const float* head (int path) const noexcept
    {
        return heads[paths[static_cast<std::size_t> (path)].channel].data();
    }

    int partitions (int stage) const noexcept  { return partitionCount[static_cast<std::size_t> (stage)]; }

    const float* spectrum (int stage, int path, int partition) const noexcept
    {
        const auto s = static_cast<std::size_t> (stage);
        const auto stride = 2 * static_cast<std::size_t> (PartitionLayout::stages[s].partition);
        return spectra[s][paths[static_cast<std::size_t> (path)].channel].data() + stride * static_cast<std::size_t> (partition);
    }

private:
    std::uint64_t serialNumber = 0;
    int numSamples = 0, pathCount = 0;
    std::array<Path, 4> paths {};
    std::vector<std::array<float, PartitionLayout::kHead>> heads;
    std::array<int, PartitionLayout::kStages> partitionCount {};
    std::array<std::vector<AlignedBuffer>, PartitionLayout::kStages> spectra;
};

/** Zero-latency stereo and true-stereo convolution with glitch-free kernel changes.

    All kernels share one history of input spectra. A new kernel can therefore start in mid-tail, as
    though it had always been running, and is simply cross-faded with the old one. */
class Convolver
{
public:
    using KernelPtr = std::shared_ptr<const ConvolutionKernel>;

    void prepare (double sampleRate, double maxSeconds);   // not concurrently with anything else
    int maxSamples() const noexcept { return maxLength; }

    /** Hands a kernel to the audio thread; call from one non-real-time thread. Superseded kernels are
        released here, never on the audio thread. */
    void setKernel (KernelPtr);

    /** Forgets all input in constant time. */
    void reset() noexcept;

    /** `numSamples` must not exceed kMaxBlock. */
    void process (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept;

    /** Length of the kernel in use, for tail and sleep decisions on the audio thread. */
    int activeLength() const noexcept { return headKernel->length(); }

private:
    class Stage
    {
    public:
        void prepare (const PartitionLayout::Stage&, int index, int longestKernel);
        void reset() noexcept;
        void setPending (const ConvolutionKernel* k) noexcept { pending = k; }
        std::uint64_t oldestSerial() const noexcept;

        void process (const float* const* source, float* const* destination, int numSamples) noexcept;
        int samplesToBoundary() const noexcept { return layout.partition - position; }

    private:
        static constexpr int kPartitionsPerJob = 4;

        void beginCycle() noexcept;
        void runJobs (int upTo) noexcept;
        void runJob (int job) noexcept;
        void publishOutput() noexcept;
        const ConvolutionKernel& kernelAt (int slot) const noexcept { return slot == 0 ? *current : *previous; }
        int numSlots() const noexcept { return previous != nullptr ? 2 : 1; }
        int macJobsPerPath (const ConvolutionKernel&) const noexcept;

        PartitionLayout::Stage layout {};
        int stageIndex = 0;
        std::unique_ptr<RealFft> fft;

        std::array<AlignedBuffer, 2> input, snapshot, history, playing;
        std::array<std::array<AlignedBuffer, 2>, 2> accumulator;   // [kernel slot][output channel]

        int historyLength = 0, historyPosition = 0, historyValid = 0;
        int position = 0, jobsDone = 0, jobCount = 0, fadeBlock = 0;

        // `previous` is only set while fading from one kernel to the next.
        const ConvolutionKernel* current = nullptr;
        const ConvolutionKernel* previous = nullptr;
        const ConvolutionKernel* pending = nullptr;
    };

    void processHead (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept;
    void addHead (const ConvolutionKernel&, StereoBlock& output, int numSamples) const noexcept;
    void acceptNewKernel() noexcept;

    static constexpr int kHeadHistory = PartitionLayout::kHead + kMaxBlock;

    const ConvolutionKernel silence;
    int maxLength = 0;
    std::array<Stage, PartitionLayout::kStages> stages;

    std::array<std::array<float, kHeadHistory>, 2> headHistory {};
    const ConvolutionKernel* headKernel = &silence;
    const ConvolutionKernel* oldHeadKernel = nullptr;
    int headFadePosition = 0;

    // Hand-over: the audio thread only sees raw pointers, and publishes the serial number of the
    // oldest kernel that it still uses. `owned` keeps everything from there on alive.
    std::atomic<const ConvolutionKernel*> incoming { nullptr };
    std::atomic<std::uint64_t> oldestInUse { 0 };
    std::vector<KernelPtr> owned;
};

} // namespace emp
