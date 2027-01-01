#pragma once
#include <cpuid.h>
#include <immintrin.h>

// Private kernels for upscale.c. The scalar loops handle every tail.
// Do not enable AVX2 for the translation unit or the feature check.

[[gnu::target("xsave")]] static bool ymm_enabled(void)
{
    return (__builtin_ia32_xgetbv(0)&6)==6;
}

static bool avx2_available(void)
{
    unsigned a,b,c,d;
    const unsigned state=bit_XSAVE|bit_OSXSAVE|bit_AVX;
    return __get_cpuid(1,&a,&b,&c,&d) && (c&state)==state &&
           __get_cpuid_count(7,0,&a,&b,&c,&d) && (b&bit_AVX2) && ymm_enabled();
}

typedef struct {
    int16_t weight[3][16];
    uint8_t sample[3][16];
    uint16_t start[3];
} PackedKernel;

// Eight output components per group. For each pair of taps the input
// components fit inside one 16-byte source interval, including NV12 UV.
static PackedKernel *pack_avx2(const Kernel *f,int w,int width,int c)
{
    if (w<16) return nullptr;
    PackedKernel *plan=malloc((size_t)(width/8)*sizeof(*plan));
    if (!plan) return nullptr;
    for (int x=0;x<=width-8;x+=8) {
        PackedKernel *block=plan+x/8;
        for (int j=0;j<3;j++) {
            int from=f[x/c].at[j*2]*c;
            if (from>w-16) from=w-16;
            block->start[j]=(uint16_t)from;
            for (int i=0;i<16;i++) {
                int tap=2*j+i%2,component=x+i/2;
                const Kernel *k=f+component/c;
                unsigned offset=(unsigned)(k->at[tap]*c+component%c-from);
                if (offset>15) { free(plan); return nullptr; }
                block->sample[j][i]=(uint8_t)offset;
                block->weight[j][i]=k->coefficient[tap];
            }
        }
    }
    return plan;
}

[[gnu::target("avx2")]] static int horizontal_avx2(const PackedKernel *plan,
                    const uint8_t *restrict src,int16_t *restrict row,int width)
{
    int x=0;
    for (;x<=width-8;x+=8,++plan) {
        __m256i sum=_mm256_set1_epi32(128);
        for (int j=0;j<3;j++) {
            __m128i pixels=_mm_loadu_si128((const __m128i *)(src+plan->start[j]));
            __m128i mask=_mm_loadu_si128((const __m128i *)plan->sample[j]);
            __m256i samples=_mm256_cvtepu8_epi16(_mm_shuffle_epi8(pixels,mask));
            __m256i weights=_mm256_loadu_si256((const __m256i *)plan->weight[j]);
            sum=_mm256_add_epi32(sum,_mm256_madd_epi16(samples,weights));
        }
        sum=_mm256_srai_epi32(sum,8);
        _mm_storeu_si128((__m128i *)(row+x),_mm_packs_epi32(_mm256_castsi256_si128(sum),
                                                           _mm256_extracti128_si256(sum,1)));
    }
    return x;
}

[[gnu::target("avx2")]] static int vertical_avx2(const int16_t *const rows[TAPS],
                      const int16_t k[TAPS],uint8_t *restrict dst,int width)
{
    // Each signed multiply-add covers two taps. Interleaving the rows
    // inside each lane puts the outputs back in order when we pack them.
    __m256i pair[3];
    for (int j=0;j<3;j++) {
        uint32_t v=(uint16_t)k[2*j] | ((uint32_t)(uint16_t)k[2*j+1]<<16);
        pair[j]=_mm256_set1_epi32((int)v);
    }
    int x=0;
    for (;x<=width-16;x+=16) {
        __m256i lo=_mm256_set1_epi32(32768),hi=lo;
        for (int j=0;j<3;j++) {
            __m256i a=_mm256_loadu_si256((const __m256i *)(rows[2*j]+x));
            __m256i b=_mm256_loadu_si256((const __m256i *)(rows[2*j+1]+x));
            lo=_mm256_add_epi32(lo,_mm256_madd_epi16(_mm256_unpacklo_epi16(a,b),pair[j]));
            hi=_mm256_add_epi32(hi,_mm256_madd_epi16(_mm256_unpackhi_epi16(a,b),pair[j]));
        }
        __m256i values=_mm256_packs_epi32(_mm256_srai_epi32(lo,16),_mm256_srai_epi32(hi,16));
        _mm_storeu_si128((__m128i *)(dst+x),_mm_packus_epi16(_mm256_castsi256_si128(values),
                                                            _mm256_extracti128_si256(values,1)));
    }
    return x;
}

[[gnu::target("avx2")]] static inline __m256i expand_bytes(const uint8_t *p)
{
    return _mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i *)p));
}

[[gnu::target("avx2")]] static int enhance_avx2(const Bounds *bounds,const uint8_t *row,
                    const uint8_t *above,const uint8_t *below,int w,int strength,uint8_t *restrict dst)
{
    // On x86 the low byte of each word is the lower clipping bound.
    static_assert(sizeof(Bounds)==2);
    int x=0;
    for (;x<=w-16;x+=16) {
        __m256i v=expand_bytes(row+x);
        if (strength) {
            __m256i adjacent=_mm256_add_epi16(expand_bytes(above+x),expand_bytes(below+x));
            adjacent=_mm256_add_epi16(adjacent,_mm256_add_epi16(expand_bytes(row+x-1),expand_bytes(row+x+1)));
            __m256i lap=_mm256_sub_epi16(_mm256_slli_epi16(v,2),adjacent);
            __m256i weight=_mm256_subs_epu16(_mm256_abs_epi16(lap),_mm256_set1_epi16(5));
            weight=_mm256_srli_epi16(_mm256_mullo_epi16(weight,_mm256_set1_epi16((short)strength)),3);
            weight=_mm256_min_epi16(weight,_mm256_set1_epi16(12));
            v=_mm256_add_epi16(v,_mm256_sign_epi16(weight,lap));
        }
        __m256i range=_mm256_loadu_si256((const __m256i *)(bounds+x));
        v=_mm256_max_epi16(v,_mm256_and_si256(range,_mm256_set1_epi16(255)));
        v=_mm256_min_epi16(v,_mm256_srli_epi16(range,8));
        _mm_storeu_si128((__m128i *)(dst+x),_mm_packus_epi16(_mm256_castsi256_si128(v),
                                                             _mm256_extracti128_si256(v,1)));
    }
    return x;
}
