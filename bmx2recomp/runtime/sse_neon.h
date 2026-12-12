/* The SSE intrinsics vu.c uses, on NEON (arm64). Each one gives the lanes SSE
 * gives for the values vu.c passes. MAXPS/MINPS keep SSE's exact rule (a > b ? a : b),
 * which NEON's own FMAX/FMIN do not (they differ on -0 and NaN). CVTTPS2DQ
 * differs only for lanes >= 2^31, which the caller replaces, and NaN, which
 * fx4 rules out. Build with -ffp-contract=off: a fused multiply-add rounds once. */
#pragma once
#include <arm_neon.h>
#include <stdint.h>
typedef float32x4_t __m128;
typedef uint32x4_t __m128i;
#define SN static inline __attribute__((always_inline))
#define _MM_SHUFFLE(d, c, b, a) (((d) << 6) | ((c) << 4) | ((b) << 2) | (a))
#define _mm_shuffle_ps(x, y, i) __builtin_shufflevector((x), (y), (i) & 3, ((i) >> 2) & 3, 4 + (((i) >> 4) & 3), 4 + (((i) >> 6) & 3))
SN __m128i _mm_castps_si128(__m128 x) { return vreinterpretq_u32_f32(x); }
SN __m128 _mm_castsi128_ps(__m128i x) { return vreinterpretq_f32_u32(x); }
SN __m128i _mm_set1_epi32(int x) { return vdupq_n_u32((uint32_t)x); }
SN __m128i _mm_setzero_si128(void) { return vdupq_n_u32(0); }
SN __m128i _mm_set_epi32(int d, int c, int b, int a) { return (__m128i){ (uint32_t)a, (uint32_t)b, (uint32_t)c, (uint32_t)d }; }
SN __m128i _mm_and_si128(__m128i a, __m128i b) { return vandq_u32(a, b); }
SN __m128i _mm_or_si128(__m128i a, __m128i b) { return vorrq_u32(a, b); }
SN __m128i _mm_andnot_si128(__m128i a, __m128i b) { return vbicq_u32(b, a); }   /* ~a & b */
SN __m128i _mm_cmpeq_epi32(__m128i a, __m128i b) { return vceqq_u32(a, b); }
SN __m128i _mm_loadu_si128(const __m128i *p) { return vld1q_u32((const uint32_t *)p); }
SN __m128 _mm_set_ps(float d, float c, float b, float a) { return (__m128){ a, b, c, d }; }
SN __m128 _mm_set1_ps(float x) { return vdupq_n_f32(x); }
SN __m128 _mm_setzero_ps(void) { return vdupq_n_f32(0); }
SN __m128 _mm_loadu_ps(const float *p) { return vld1q_f32(p); }
SN void _mm_storeu_ps(float *p, __m128 x) { vst1q_f32(p, x); }
SN __m128 _mm_and_ps(__m128 a, __m128 b) { return _mm_castsi128_ps(vandq_u32(_mm_castps_si128(a), _mm_castps_si128(b))); }
SN __m128 _mm_or_ps(__m128 a, __m128 b) { return _mm_castsi128_ps(vorrq_u32(_mm_castps_si128(a), _mm_castps_si128(b))); }
SN __m128 _mm_andnot_ps(__m128 a, __m128 b) { return _mm_castsi128_ps(vbicq_u32(_mm_castps_si128(b), _mm_castps_si128(a))); }
SN __m128 _mm_add_ps(__m128 a, __m128 b) { return vaddq_f32(a, b); }
SN __m128 _mm_sub_ps(__m128 a, __m128 b) { return vsubq_f32(a, b); }
SN __m128 _mm_mul_ps(__m128 a, __m128 b) { return vmulq_f32(a, b); }
SN __m128 _mm_max_ps(__m128 a, __m128 b) { return vbslq_f32(vcgtq_f32(a, b), a, b); }
SN __m128 _mm_min_ps(__m128 a, __m128 b) { return vbslq_f32(vcltq_f32(a, b), a, b); }
SN __m128 _mm_cmpeq_ps(__m128 a, __m128 b) { return _mm_castsi128_ps(vceqq_f32(a, b)); }
SN __m128 _mm_cmpge_ps(__m128 a, __m128 b) { return _mm_castsi128_ps(vcgeq_f32(a, b)); }
SN __m128 _mm_cvtepi32_ps(__m128i a) { return vcvtq_f32_s32(vreinterpretq_s32_u32(a)); }
SN __m128i _mm_cvttps_epi32(__m128 a) { return vreinterpretq_u32_s32(vcvtq_s32_f32(a)); }
SN float _mm_cvtss_f32(__m128 a) { return vgetq_lane_f32(a, 0); }
SN int _mm_movemask_ps(__m128 a) {
    const int32x4_t sh = { 0, 1, 2, 3 };
    return (int)vaddvq_u32(vshlq_u32(vshrq_n_u32(_mm_castps_si128(a), 31), sh));
}
#undef SN
