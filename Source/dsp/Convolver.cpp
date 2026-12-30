#include "Convolver.h"
#include <cstring>

namespace emp
{

//==============================================================================
namespace
{
    std::uint64_t nextSerial() noexcept
    {
        static std::atomic<std::uint64_t> counter { 0 };
        return ++counter;
    }
}

ConvolutionKernel::ConvolutionKernel() : serialNumber (nextSerial()) {}

ConvolutionKernel::ConvolutionKernel (const std::vector<std::vector<float>>& channels, int maxSamples)
    : serialNumber (nextSerial())
{
    if (channels.empty() || channels.front().empty())
        return;

    numSamples = std::min (static_cast<int> (channels.front().size()), maxSamples);
    const auto numChannels = channels.size() >= 4 ? 4u : std::min<std::size_t> (channels.size(), 2);

    if (numChannels == 4)
    {
        paths = { { { 0, 0, 0 }, { 0, 1, 1 }, { 1, 0, 2 }, { 1, 1, 3 } } };
        pathCount = 4;
    }
    else
    {
        paths[0] = { 0, 0, 0 };
        paths[1] = { 1, 1, numChannels - 1 };
        pathCount = 2;
    }

    heads.resize (numChannels);
    for (std::size_t c = 0; c < numChannels; ++c)
    {
        heads[c].fill (0.0f);
        std::copy_n (channels[c].begin(), std::min (numSamples, PartitionLayout::kHead), heads[c].begin());
    }

    for (std::size_t s = 0; s < PartitionLayout::kStages; ++s)
    {
        const auto& stage = PartitionLayout::stages[s];
        const auto end = stage.end > 0 ? std::min (stage.end, numSamples) : numSamples;
        const auto count = std::max (0, (end - stage.offset + stage.partition - 1) / stage.partition);
        partitionCount[s] = count;
        if (count == 0)
            continue;

        const auto size = 2 * static_cast<std::size_t> (stage.partition);
        RealFft fft (static_cast<int> (size));
        AlignedBuffer block (size);

        for (std::size_t c = 0; c < numChannels; ++c)
        {
            AlignedBuffer spectrum (size * static_cast<std::size_t> (count));
            for (int p = 0; p < count; ++p)
            {
                const auto start = stage.offset + p * stage.partition;
                block.clear();
                std::copy_n (channels[c].begin() + start, std::min (stage.partition, end - start), block.data());
                fft.forward (block.data(), spectrum.data() + size * static_cast<std::size_t> (p));
            }
            spectra[s].push_back (std::move (spectrum));
        }
    }
}

//==============================================================================
void Convolver::Stage::prepare (const PartitionLayout::Stage& stageLayout, int index, int longestKernel)
{
    layout = stageLayout;
    stageIndex = index;

    const auto size = 2 * static_cast<std::size_t> (layout.partition);
    fft = std::make_unique<RealFft> (static_cast<int> (size));

    const auto end = layout.end > 0 ? layout.end : longestKernel;
    historyLength = std::max (1, (end - layout.offset + layout.partition - 1) / layout.partition);

    for (std::size_t c = 0; c < 2; ++c)
    {
        input[c] = AlignedBuffer (size);
        snapshot[c] = AlignedBuffer (size);
        history[c] = AlignedBuffer (size * static_cast<std::size_t> (historyLength));
        playing[c] = AlignedBuffer (static_cast<std::size_t> (layout.partition));
        for (auto& slot : accumulator)
            slot[c] = AlignedBuffer (size);
    }

    reset();
}

void Convolver::Stage::reset() noexcept
{
    for (auto* buffers : { &input, &snapshot, &playing, &accumulator[0], &accumulator[1] })
        for (auto& buffer : *buffers)
            buffer.clear();

    historyPosition = historyValid = 0;
    position = jobsDone = jobCount = 0;

    // Nothing is sounding, so there is nothing to fade.
    if (pending != nullptr)
        current = pending;
    pending = previous = nullptr;
}

std::uint64_t Convolver::Stage::oldestSerial() const noexcept
{
    auto oldest = current->serial();
    for (const auto* k : { previous, pending })
        if (k != nullptr)
            oldest = std::min (oldest, k->serial());
    return oldest;
}

int Convolver::Stage::macJobsPerPath (const ConvolutionKernel& kernel) const noexcept
{
    const auto useful = std::min (kernel.partitions (stageIndex), historyValid);
    return (useful + kPartitionsPerJob - 1) / kPartitionsPerJob;
}

void Convolver::Stage::process (const float* const* source, float* const* destination, int numSamples) noexcept
{
    for (std::size_t c = 0; c < 2; ++c)
    {
        std::memcpy (input[c].data() + layout.partition + position, source[c], static_cast<std::size_t> (numSamples) * sizeof (float));

        const auto* ready = playing[c].data() + position;
        for (int n = 0; n < numSamples; ++n)
            destination[c][n] += ready[n];
    }

    position += numSamples;

    if (layout.distributed)
        runJobs (static_cast<int> (static_cast<std::int64_t> (jobCount) * position / layout.partition));

    if (position == layout.partition)
    {
        position = 0;
        beginCycle();
    }
}

void Convolver::Stage::beginCycle() noexcept
{
    if (layout.distributed)
        publishOutput();

    if (previous == nullptr && pending != nullptr)
    {
        previous = current;
        current = pending;
        pending = nullptr;
        fadeBlock = 0;
    }

    const auto partition = static_cast<std::size_t> (layout.partition);
    for (std::size_t c = 0; c < 2; ++c)
    {
        std::memcpy (snapshot[c].data(), input[c].data(), 2 * partition * sizeof (float));
        std::memcpy (input[c].data(), input[c].data() + partition, partition * sizeof (float));
    }

    historyPosition = (historyPosition + 1) % historyLength;
    historyValid = std::min (historyValid + 1, historyLength);

    jobsDone = 0;
    jobCount = 2;
    for (int slot = 0; slot < numSlots(); ++slot)
        jobCount += macJobsPerPath (kernelAt (slot)) * kernelAt (slot).numPaths() + 2;

    if (! layout.distributed)
    {
        runJobs (jobCount);
        publishOutput();
    }
}

void Convolver::Stage::runJobs (int upTo) noexcept
{
    while (jobsDone < upTo)
        runJob (jobsDone++);
}

void Convolver::Stage::runJob (int job) noexcept
{
    const auto size = 2 * static_cast<std::size_t> (layout.partition);

    // Jobs 0 and 1: transform the newest input block of each channel.
    if (job < 2)
    {
        const auto c = static_cast<std::size_t> (job);
        fft->forward (snapshot[c].data(), history[c].data() + size * static_cast<std::size_t> (historyPosition));
        for (auto& slot : accumulator)
            slot[c].clear();
        return;
    }

    job -= 2;

    for (int slot = 0; slot < numSlots(); ++slot)
    {
        const auto& kernel = kernelAt (slot);
        auto& outputs = accumulator[static_cast<std::size_t> (slot)];
        const auto perPath = macJobsPerPath (kernel);
        const auto macJobs = perPath * kernel.numPaths();

        if (job < macJobs)
        {
            const auto pathIndex = job / perPath;
            const auto first = (job % perPath) * kPartitionsPerJob;
            const auto last = std::min ({ first + kPartitionsPerJob, kernel.partitions (stageIndex), historyValid });
            const auto& path = kernel.path (pathIndex);
            const auto& past = history[static_cast<std::size_t> (path.input)];
            const auto scale = 1.0f / static_cast<float> (size);

            for (int p = first; p < last; ++p)
            {
                const auto age = (historyPosition - p + historyLength) % historyLength;
                fft->multiplyAccumulate (past.data() + size * static_cast<std::size_t> (age),
                                         kernel.spectrum (stageIndex, pathIndex, p),
                                         outputs[static_cast<std::size_t> (path.output)].data(), scale);
            }
            return;
        }

        job -= macJobs;

        if (job < 2)
        {
            auto* data = outputs[static_cast<std::size_t> (job)].data();
            if (macJobs > 0)
                fft->inverse (data, data);
            return;
        }

        job -= 2;
    }
}

void Convolver::Stage::publishOutput() noexcept
{
    const auto length = layout.partition;

    for (std::size_t c = 0; c < 2; ++c)
    {
        // Overlap-save: the second half is free of wrap-around.
        const auto* now = accumulator[0][c].data() + length;
        const auto* before = accumulator[1][c].data() + length;
        auto* out = playing[c].data();

        if (previous == nullptr)
        {
            std::memcpy (out, now, static_cast<std::size_t> (length) * sizeof (float));
            continue;
        }

        const auto step = 1.0f / static_cast<float> (length * layout.fadeBlocks);
        const auto start = static_cast<float> (fadeBlock) / static_cast<float> (layout.fadeBlocks);
        for (int n = 0; n < length; ++n)
            out[n] = lerp (before[n], now[n], start + step * static_cast<float> (n));
    }

    if (previous != nullptr && ++fadeBlock >= layout.fadeBlocks)
        previous = nullptr;
}

//==============================================================================
void Convolver::prepare (double sampleRate, double maxSeconds)
{
    maxLength = static_cast<int> (sampleRate * maxSeconds);

    // Nothing is processing now, so a kernel that is waiting can be installed straight away.
    if (const auto* waiting = incoming.exchange (nullptr))
        headKernel = waiting;
    oldHeadKernel = nullptr;

    for (std::size_t s = 0; s < stages.size(); ++s)
    {
        stages[s].setPending (headKernel);
        stages[s].prepare (PartitionLayout::stages[s], static_cast<int> (s), maxLength);
    }

    reset();
}

void Convolver::reset() noexcept
{
    for (auto& stage : stages)
        stage.reset();

    headHistory = {};
    oldHeadKernel = nullptr;
}

void Convolver::setKernel (KernelPtr kernel)
{
    const auto oldest = oldestInUse.load (std::memory_order_acquire);
    const auto* unseen = incoming.exchange (nullptr, std::memory_order_acq_rel);

    owned.erase (std::remove_if (owned.begin(), owned.end(),
                                 [=] (const KernelPtr& k) { return k.get() == unseen || k->serial() < oldest; }),
                 owned.end());

    const auto* raw = kernel.get();
    owned.push_back (std::move (kernel));
    incoming.store (raw, std::memory_order_release);
}

void Convolver::acceptNewKernel() noexcept
{
    if (oldHeadKernel != nullptr)
        return;

    if (const auto* kernel = incoming.exchange (nullptr, std::memory_order_acq_rel))
    {
        oldHeadKernel = headKernel;
        headKernel = kernel;
        headFadePosition = 0;
        for (auto& stage : stages)
            stage.setPending (kernel);
    }
}

void Convolver::addHead (const ConvolutionKernel& kernel, StereoBlock& output, int numSamples) const noexcept
{
    const auto taps = std::min (PartitionLayout::kHead, kernel.length());

    for (int p = 0; p < kernel.numPaths(); ++p)
    {
        const auto& path = kernel.path (p);
        const auto* h = kernel.head (p);
        const auto* x = headHistory[static_cast<std::size_t> (path.input)].data() + PartitionLayout::kHead;
        auto* y = output.ch[path.output];

        // Four taps per pass keep loads and stores of the accumulator to a minimum.
        for (int k = 0; k < taps; k += 4)
        {
            const auto h0 = h[k], h1 = h[k + 1], h2 = h[k + 2], h3 = h[k + 3];
            const auto* past = x - k;
            for (int n = 0; n < numSamples; ++n)
                y[n] += h0 * past[n] + h1 * past[n - 1] + h2 * past[n - 2] + h3 * past[n - 3];
        }
    }
}

void Convolver::processHead (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept
{
    const auto count = static_cast<std::size_t> (numSamples);
    for (std::size_t c = 0; c < 2; ++c)
        std::memcpy (headHistory[c].data() + PartitionLayout::kHead, input.ch[c], count * sizeof (float));

    addHead (*headKernel, output, numSamples);

    if (oldHeadKernel != nullptr)
    {
        constexpr auto fadeLength = 1024;
        StereoBlock old;
        old.clear();
        addHead (*oldHeadKernel, old, numSamples);

        for (int n = 0; n < numSamples; ++n)
        {
            const auto t = std::min (1.0f, static_cast<float> (headFadePosition + n) / fadeLength);
            for (int c = 0; c < 2; ++c)
                output.ch[c][n] = lerp (old.ch[c][n], output.ch[c][n], t);
        }

        if ((headFadePosition += numSamples) >= fadeLength)
            oldHeadKernel = nullptr;
    }

    for (auto& h : headHistory)
        std::memmove (h.data(), h.data() + count, PartitionLayout::kHead * sizeof (float));
}

void Convolver::process (const StereoBlock& input, StereoBlock& output, int numSamples) noexcept
{
    acceptNewKernel();

    output.clear();
    processHead (input, output, numSamples);

    for (auto& stage : stages)
        for (int done = 0; done < numSamples;)
        {
            const auto count = std::min (numSamples - done, stage.samplesToBoundary());
            const float* source[] { input.ch[0] + done, input.ch[1] + done };
            float* destination[] { output.ch[0] + done, output.ch[1] + done };
            stage.process (source, destination, count);
            done += count;
        }

    auto oldest = headKernel->serial();
    if (oldHeadKernel != nullptr)
        oldest = std::min (oldest, oldHeadKernel->serial());
    for (const auto& stage : stages)
        oldest = std::min (oldest, stage.oldestSerial());
    oldestInUse.store (oldest, std::memory_order_release);
}

} // namespace emp
