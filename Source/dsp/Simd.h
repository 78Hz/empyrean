#pragma once

// Minimal four-lane float vector. The engine only needs a handful of operations, so a thin
// wrapper keeps the kernels readable while compiling to SSE2 on x86-64 and NEON on ARM.

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
 #define EMP_SIMD_SSE 1
 #include <emmintrin.h>
#elif defined(__ARM_NEON) || defined(_M_ARM64)
 #define EMP_SIMD_NEON 1
 #include <arm_neon.h>
#endif

namespace emp
{

struct Vec4
{
   #if EMP_SIMD_SSE
    __m128 v;
    static Vec4 load (const float* p) noexcept        { return { _mm_loadu_ps (p) }; }
    static Vec4 set (float x) noexcept                { return { _mm_set1_ps (x) }; }
    void store (float* p) const noexcept              { _mm_storeu_ps (p, v); }
    friend Vec4 operator+ (Vec4 a, Vec4 b) noexcept   { return { _mm_add_ps (a.v, b.v) }; }
    friend Vec4 operator- (Vec4 a, Vec4 b) noexcept   { return { _mm_sub_ps (a.v, b.v) }; }
    friend Vec4 operator* (Vec4 a, Vec4 b) noexcept   { return { _mm_mul_ps (a.v, b.v) }; }
    float sum() const noexcept
    {
        const auto pairs = _mm_add_ps (v, _mm_movehl_ps (v, v));
        return _mm_cvtss_f32 (_mm_add_ss (pairs, _mm_shuffle_ps (pairs, pairs, 1)));
    }
    static void transpose (Vec4& a, Vec4& b, Vec4& c, Vec4& d) noexcept
    {
        _MM_TRANSPOSE4_PS (a.v, b.v, c.v, d.v);
    }
   #elif EMP_SIMD_NEON
    float32x4_t v;
    static Vec4 load (const float* p) noexcept        { return { vld1q_f32 (p) }; }
    static Vec4 set (float x) noexcept                { return { vdupq_n_f32 (x) }; }
    void store (float* p) const noexcept              { vst1q_f32 (p, v); }
    friend Vec4 operator+ (Vec4 a, Vec4 b) noexcept   { return { vaddq_f32 (a.v, b.v) }; }
    friend Vec4 operator- (Vec4 a, Vec4 b) noexcept   { return { vsubq_f32 (a.v, b.v) }; }
    friend Vec4 operator* (Vec4 a, Vec4 b) noexcept   { return { vmulq_f32 (a.v, b.v) }; }
    float sum() const noexcept
    {
        const auto pairs = vadd_f32 (vget_low_f32 (v), vget_high_f32 (v));
        return vget_lane_f32 (vpadd_f32 (pairs, pairs), 0);
    }
    static void transpose (Vec4& a, Vec4& b, Vec4& c, Vec4& d) noexcept
    {
        const auto ab = vtrnq_f32 (a.v, b.v);
        const auto cd = vtrnq_f32 (c.v, d.v);
        a.v = vcombine_f32 (vget_low_f32 (ab.val[0]),  vget_low_f32 (cd.val[0]));
        b.v = vcombine_f32 (vget_low_f32 (ab.val[1]),  vget_low_f32 (cd.val[1]));
        c.v = vcombine_f32 (vget_high_f32 (ab.val[0]), vget_high_f32 (cd.val[0]));
        d.v = vcombine_f32 (vget_high_f32 (ab.val[1]), vget_high_f32 (cd.val[1]));
    }
   #else
    float v[4];
    template <typename Op>
    static Vec4 map (const Vec4& a, const Vec4& b, Op op) noexcept
    {
        return { { op (a.v[0], b.v[0]), op (a.v[1], b.v[1]), op (a.v[2], b.v[2]), op (a.v[3], b.v[3]) } };
    }
    static Vec4 load (const float* p) noexcept        { return { { p[0], p[1], p[2], p[3] } }; }
    static Vec4 set (float x) noexcept                { return { { x, x, x, x } }; }
    void store (float* p) const noexcept              { for (int i = 0; i < 4; ++i) p[i] = v[i]; }
    friend Vec4 operator+ (Vec4 a, Vec4 b) noexcept   { return map (a, b, [] (float x, float y) { return x + y; }); }
    friend Vec4 operator- (Vec4 a, Vec4 b) noexcept   { return map (a, b, [] (float x, float y) { return x - y; }); }
    friend Vec4 operator* (Vec4 a, Vec4 b) noexcept   { return map (a, b, [] (float x, float y) { return x * y; }); }
    float sum() const noexcept                        { return v[0] + v[1] + v[2] + v[3]; }
    static void transpose (Vec4& a, Vec4& b, Vec4& c, Vec4& d) noexcept
    {
        Vec4* rows[] { &a, &b, &c, &d };
        for (int i = 0; i < 4; ++i)
            for (int j = i + 1; j < 4; ++j)
            {
                const auto t = rows[i]->v[j];
                rows[i]->v[j] = rows[j]->v[i];
                rows[j]->v[i] = t;
            }
    }
   #endif
};

} // namespace emp
