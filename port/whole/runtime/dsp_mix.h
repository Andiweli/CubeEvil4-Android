// The DSP's two volume steps of a voice (runtime/dsp.cpp), one millisecond (32 samples) at a time: the volume
// envelope in place, and the mix of the samples into a bus. Each sample is multiplied by a 16-bit volume
// (0x8000 = 1.0), shifted right by 15 and clamped to 16 bits; when the volume ramps it steps by its delta after each
// sample, wrapping at 16 bits.
//
// (1.3.7-OUYA) With NEON four samples at a time, the same integer steps: a 16-bit sample times a 16-bit volume fits
// in 32 bits exactly, the shift is arithmetic as in the scalar code, the clamp is a saturating narrow, the four
// volumes of a step wrap at 16 bits as the scalar u16 does, and the bus adds wrap at 32 bits. The result is the same
// bit for bit; port/ouya/tools/dsp_mix_check.cpp compares both on ARM (qemu and the OUYA). The scalar code is the
// one dsp.cpp had before; other builds (the PC's i686, RE4_DSP_MIX_SCALAR) keep it.
#pragma once

#include <stdint.h>

#if defined(__ARM_NEON) && !defined(RE4_DSP_MIX_SCALAR)
#include <arm_neon.h>
#define RE4_DSP_MIX_NEON 1
#else
#define RE4_DSP_MIX_NEON 0
#endif

namespace re4dsp {

const int kMixSamples = 32;  // one millisecond at 32 kHz

inline int16_t Clamp16(int32_t v)
{
    return (int16_t) (v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

// The volume envelope: s[i] times the volume, which steps by delta after each sample.
inline void EnvelopeScalar(int16_t* s, uint16_t& volume, uint16_t delta)
{
    uint16_t ve = volume;
    for (int i = 0; i < kMixSamples; i++) {
        s[i] = Clamp16((int32_t) s[i] * (int32_t) ve >> 15);
        ve = (uint16_t) (ve + delta);
    }
    volume = ve;
}

// One bus: the samples times the volume added to it, the volume stepped by delta per sample when ramping; returns
// the last scaled sample (the voice's depop value for the bus). Bus: a 32-bit integer (dsp.cpp's s32 is a long).
template <class Bus>
inline int16_t MixScalar(Bus* bus, const int16_t* in, uint16_t& volume, uint16_t delta, bool ramp)
{
    static_assert(sizeof(Bus) == 4, "a 32-bit bus");
    int32_t v = 0;
    for (int i = 0; i < kMixSamples; i++) {
        v = Clamp16((int32_t) in[i] * (int32_t) volume >> 15);
        bus[i] += v;
        if (ramp) {
            volume = (uint16_t) (volume + delta);
        }
    }
    return (int16_t) v;
}

#if RE4_DSP_MIX_NEON
// volume, volume + delta, volume + 2 delta, volume + 3 delta, each wrapped at 16 bits
inline uint16x4_t Ramp4(uint16_t volume, uint16_t delta)
{
    const uint16_t lanes[4] = {volume, (uint16_t) (volume + delta), (uint16_t) (volume + 2 * delta),
                               (uint16_t) (volume + 3 * delta)};
    return vld1_u16(lanes);
}

// four samples times four volumes, >> 15, clamped to 16 bits
inline int16x4_t Scale4(int16x4_t s, uint16x4_t volume)
{
    const int32x4_t product = vmulq_s32(vmovl_s16(s), vreinterpretq_s32_u32(vmovl_u16(volume)));
    return vqmovn_s32(vshrq_n_s32(product, 15));
}

inline void EnvelopeNeon(int16_t* s, uint16_t& volume, uint16_t delta)
{
    uint16x4_t v = Ramp4(volume, delta);
    const uint16x4_t step = vdup_n_u16((uint16_t) (delta * 4));
    for (int i = 0; i < kMixSamples; i += 4) {
        vst1_s16(s + i, Scale4(vld1_s16(s + i), v));
        v = vadd_u16(v, step);
    }
    volume = (uint16_t) (volume + delta * kMixSamples);
}

template <class Bus>
inline int16_t MixNeon(Bus* bus, const int16_t* in, uint16_t& volume, uint16_t delta, bool ramp)
{
    static_assert(sizeof(Bus) == 4, "a 32-bit bus");
    int32_t* const out = reinterpret_cast<int32_t*>(bus);
    uint16x4_t v = ramp ? Ramp4(volume, delta) : vdup_n_u16(volume);
    const uint16x4_t step = vdup_n_u16(ramp ? (uint16_t) (delta * 4) : (uint16_t) 0);
    int16x4_t scaled = vdup_n_s16(0);
    for (int i = 0; i < kMixSamples; i += 4) {
        scaled = Scale4(vld1_s16(in + i), v);
        vst1q_s32(out + i, vaddq_s32(vld1q_s32(out + i), vmovl_s16(scaled)));
        v = vadd_u16(v, step);
    }
    if (ramp) {
        volume = (uint16_t) (volume + delta * kMixSamples);
    }
    return vget_lane_s16(scaled, 3);
}
#endif

inline void Envelope(int16_t* s, uint16_t& volume, uint16_t delta)
{
#if RE4_DSP_MIX_NEON
    EnvelopeNeon(s, volume, delta);
#else
    EnvelopeScalar(s, volume, delta);
#endif
}

template <class Bus>
inline int16_t Mix(Bus* bus, const int16_t* in, uint16_t& volume, uint16_t delta, bool ramp)
{
#if RE4_DSP_MIX_NEON
    return MixNeon(bus, in, volume, delta, ramp);
#else
    return MixScalar(bus, in, volume, delta, ramp);
#endif
}

}  // namespace re4dsp
