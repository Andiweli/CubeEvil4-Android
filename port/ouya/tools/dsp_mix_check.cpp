// (1.3.7-OUYA) The DSP's mixing with NEON (port/whole/runtime/dsp_mix.h) against the scalar code it replaces on ARM:
// the volume envelope and the mix into a bus, with and without a ramp, for every volume and delta at the edges
// (0, 1, 0x7FFF, 0x8000, 0xFFFF ...), samples at the edges (-32768, 32767) and many random ones. Every output sample,
// every bus value, the volume after the millisecond and the depop value must be the same bit for bit. Then the time
// of both per millisecond of one voice and one bus.
//
//   dsp_mix_check [ROUNDS]     ROUNDS of random cases (default 200000); exit 0 when all are equal
//
// Built for the OUYA with the NDK r23c (armeabi-v7a, NEON) and run there or under qemu-arm; on a build without NEON
// there is nothing to compare (it says so and exits 0).
#include "dsp_mix.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

#if RE4_DSP_MIX_NEON
unsigned long long gState = 0x9E3779B97F4A7C15ull;

unsigned Next()
{
    gState ^= gState << 13;
    gState ^= gState >> 7;
    gState ^= gState << 17;
    return (unsigned) (gState >> 16);
}

const unsigned short kEdgeVolumes[] = {0, 1, 2, 0x3FFF, 0x4000, 0x7FFE, 0x7FFF, 0x8000, 0x8001, 0xC000, 0xFFFE, 0xFFFF};
const unsigned short kEdgeDeltas[] = {0, 1, 2, 3, 0x7FF, 0x800, 0x7FFF, 0x8000, 0xFFFF, 0xFFFE, 0xF800};

void Samples(int16_t* s, int kind)
{
    for (int i = 0; i < re4dsp::kMixSamples; i++) {
        switch (kind) {
        case 0: s[i] = (int16_t) Next(); break;
        case 1: s[i] = (i & 1) ? 32767 : -32768; break;
        case 2: s[i] = -32768; break;
        case 3: s[i] = 32767; break;
        default: s[i] = (int16_t) ((int) (Next() % 512) - 256); break;
        }
    }
}

unsigned long gCases, gBad;

void One(const int16_t* in, uint16_t volume, uint16_t delta, bool ramp)
{
    // the envelope
    int16_t a[re4dsp::kMixSamples], b[re4dsp::kMixSamples];
    std::memcpy(a, in, sizeof(a));
    std::memcpy(b, in, sizeof(b));
    uint16_t va = volume, vb = volume;
    re4dsp::EnvelopeScalar(a, va, delta);
    re4dsp::EnvelopeNeon(b, vb, delta);
    gCases++;
    if (std::memcmp(a, b, sizeof(a)) || va != vb) {
        if (gBad++ < 10)
            std::printf("envelope differs: volume %04x delta %04x\n", volume, delta);
    }
    // the mix, onto a bus that already holds something
    int32_t busA[re4dsp::kMixSamples], busB[re4dsp::kMixSamples];
    for (int i = 0; i < re4dsp::kMixSamples; i++)
        busA[i] = busB[i] = (int32_t) (Next() % 2000001) - 1000000;
    uint16_t ma = volume, mb = volume;
    const int16_t da = re4dsp::MixScalar(busA, in, ma, delta, ramp);
    const int16_t db = re4dsp::MixNeon(busB, in, mb, delta, ramp);
    gCases++;
    if (std::memcmp(busA, busB, sizeof(busA)) || ma != mb || da != db) {
        if (gBad++ < 10)
            std::printf("mix differs: volume %04x delta %04x ramp %d\n", volume, delta, ramp ? 1 : 0);
    }
}

template <class F>
double Time(F f)
{
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
}
#endif

}  // namespace

int main(int argc, char** argv)
{
#if !RE4_DSP_MIX_NEON
    (void) argc;
    (void) argv;
    std::printf("dsp_mix_check: no NEON in this build, nothing to compare\n");
    return 0;
#else
    const long rounds = argc > 1 ? std::atol(argv[1]) : 200000;
    int16_t in[re4dsp::kMixSamples];
    // every edge volume and delta with every kind of samples, ramp on and off
    for (int kind = 0; kind < 5; kind++)
        for (unsigned short v : kEdgeVolumes)
            for (unsigned short d : kEdgeDeltas)
                for (int ramp = 0; ramp < 2; ramp++) {
                    Samples(in, kind);
                    One(in, v, d, ramp != 0);
                }
    // every volume once (no ramp and a ramp of 1)
    for (unsigned v = 0; v < 0x10000; v++) {
        Samples(in, (int) (v % 5));
        One(in, (uint16_t) v, (uint16_t) (v & 1), (v & 2) != 0);
    }
    // random
    for (long r = 0; r < rounds; r++) {
        Samples(in, (int) (Next() % 5));
        One(in, (uint16_t) Next(), (uint16_t) (Next() % 3 ? Next() % 64 : Next()), (Next() & 1) != 0);
    }
    std::printf("dsp_mix_check: %lu cases, %lu different\n", gCases, gBad);

    // the time: 100000 milliseconds of one voice on one bus (with a ramp) and its envelope
    static int16_t samples[re4dsp::kMixSamples];
    static int32_t bus[re4dsp::kMixSamples];
    Samples(samples, 0);
    const int n = 100000;
    uint16_t volume = 0x6000;
    volatile int16_t sink = 0;
    const double mixScalar = Time([&] {
        for (int i = 0; i < n; i++) {
            if (!(i & 1023))
                std::memset(bus, 0, sizeof(bus));  // no overflow
            sink = (int16_t) (sink + re4dsp::MixScalar(bus, samples, volume, 3, true));
        }
    });
    const double mixNeon = Time([&] {
        for (int i = 0; i < n; i++) {
            if (!(i & 1023))
                std::memset(bus, 0, sizeof(bus));
            sink = (int16_t) (sink + re4dsp::MixNeon(bus, samples, volume, 3, true));
        }
    });
    const double envScalar = Time([&] {
        for (int i = 0; i < n; i++) {
            re4dsp::EnvelopeScalar(samples, volume, 1);
            samples[i & 31] ^= 0x1234;
        }
    });
    const double envNeon = Time([&] {
        for (int i = 0; i < n; i++) {
            re4dsp::EnvelopeNeon(samples, volume, 1);
            samples[i & 31] ^= 0x1234;
        }
    });
    std::printf("time per millisecond of a voice: mix scalar %.3f us, NEON %.3f us (%.1fx); envelope scalar %.3f us, "
                "NEON %.3f us (%.1fx)\n",
                mixScalar / n, mixNeon / n, mixScalar / mixNeon, envScalar / n, envNeon / n, envScalar / envNeon);
    return gBad ? 1 : 0;
#endif
}
