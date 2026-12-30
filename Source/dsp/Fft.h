#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <pffft/pffft.h>

namespace emp
{

/** Heap array with the alignment that the FFT library requires. */
class AlignedBuffer
{
public:
    AlignedBuffer() = default;
    explicit AlignedBuffer (std::size_t size) : count (size),
        data_ (static_cast<float*> (pffft_aligned_malloc (std::max<std::size_t> (size, 1) * sizeof (float))))
    {
        clear();
    }

    void clear() noexcept                     { std::fill (data_.get(), data_.get() + count, 0.0f); }
    float* data() noexcept                    { return data_.get(); }
    const float* data() const noexcept        { return data_.get(); }
    std::size_t size() const noexcept         { return count; }

private:
    struct Free { void operator() (float* p) const noexcept { pffft_aligned_free (p); } };
    std::size_t count = 0;
    std::unique_ptr<float[], Free> data_;
};

/** Real FFT. Spectra stay in the library's internal order, which is all that convolution needs. */
class RealFft
{
public:
    explicit RealFft (int size) : length (size), setup (pffft_new_setup (size, PFFFT_REAL)), work (static_cast<std::size_t> (size)) {}

    int size() const noexcept { return length; }

    void forward (const float* time, float* spectrum) noexcept
    {
        pffft_transform (setup.get(), time, spectrum, work.data(), PFFFT_FORWARD);
    }

    /** Unscaled inverse. */
    void inverse (const float* spectrum, float* time) noexcept
    {
        pffft_transform (setup.get(), spectrum, time, work.data(), PFFFT_BACKWARD);
    }

    /** As `forward`, but with bins in the order: DC, Nyquist, re1, im1, re2, im2, ... */
    void forwardOrdered (const float* time, float* spectrum) noexcept
    {
        pffft_transform_ordered (setup.get(), time, spectrum, work.data(), PFFFT_FORWARD);
    }

    void inverseOrdered (const float* spectrum, float* time) noexcept
    {
        pffft_transform_ordered (setup.get(), spectrum, time, work.data(), PFFFT_BACKWARD);
    }

    /** accumulator += a * b * scale */
    void multiplyAccumulate (const float* a, const float* b, float* accumulator, float scale) const noexcept
    {
        pffft_zconvolve_accumulate (setup.get(), a, b, accumulator, scale);
    }

private:
    struct Destroy { void operator() (PFFFT_Setup* s) const noexcept { pffft_destroy_setup (s); } };
    int length;
    std::unique_ptr<PFFFT_Setup, Destroy> setup;
    AlignedBuffer work;
};

} // namespace emp
