// blitz - ReXGlue Recompiled Project
//
// Single-core speed measurement. See blitz_cpu_speed.h.

#include "blitz_cpu_speed.h"

#include <algorithm>
#include <chrono>
#include <cstdint>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace blitz {
namespace {

// MeasureCpuRounds() on the reference PC (score 100), clang -O3, 2026-12-05. Changing
// Work() or the compiler flags means measuring it again.
constexpr double kReferenceRounds = 506.3;

constexpr uint32_t kWords = 4096;  // 16 KiB: stays in the first-level cache

// Work like the game's: several independent integer chains, loads and stores at
// computed addresses, a branch that depends on the data and some float maths. A
// core that runs more per clock scores higher, not only a faster clock.
uint32_t Work(uint32_t* mem, uint32_t rounds, uint32_t seed) {
  uint32_t a = seed, b = seed * 3 + 1, c = seed ^ 0x9E3779B9u, d = seed + 7;
  float f = 1.0f, g = 0.5f;
  for (uint32_t i = 0; i < rounds; i++) {
    a = a * 1664525u + 1013904223u;
    b ^= b << 13;
    b ^= b >> 17;
    b ^= b << 5;
    c += mem[(a >> 20) & (kWords - 1)];
    d = (d << 7 | d >> 25) + mem[(b >> 8) & (kWords - 1)];
    if (c & 0x100) {
      d ^= a;
    } else {
      c += b;
    }
    mem[(c >> 4) & (kWords - 1)] = d;
    f = f * 0.999f + static_cast<float>(a >> 24) * 0.001f;
    g = g * f * 0.001f + 0.5f;
  }
  return a ^ b ^ c ^ d ^ static_cast<uint32_t>(f + g);
}

volatile uint32_t g_seed = 0x12345678u;
volatile uint32_t g_sink = 0;

}  // namespace

double MeasureCpuRounds() {
  using Clock = std::chrono::steady_clock;
  constexpr uint32_t kRounds = 20000;
  constexpr auto kWarmUp = std::chrono::milliseconds(30);  // let the clock ramp up
  constexpr auto kMeasure = std::chrono::milliseconds(80);
  static uint32_t mem[kWords];
  for (uint32_t i = 0; i < kWords; i++) mem[i] = i * 2654435761u;
#ifdef _WIN32
  // Fewer interruptions while timing; restored below.
  const int priority = GetThreadPriority(GetCurrentThread());
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#endif
  uint32_t seed = g_seed;
  const auto start = Clock::now();
  while (Clock::now() - start < kWarmUp) seed = Work(mem, kRounds, seed);
  // Best slice: a slice another program interrupted doesn't count against the PC.
  double best = 0;
  const auto measure = Clock::now();
  auto t0 = measure;
  while (t0 - measure < kMeasure) {
    seed = Work(mem, kRounds, seed);
    const auto t1 = Clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    if (us > 0) best = (std::max)(best, kRounds / us);
    t0 = t1;
  }
  g_sink = seed;
#ifdef _WIN32
  if (priority != THREAD_PRIORITY_ERROR_RETURN) SetThreadPriority(GetCurrentThread(), priority);
#endif
  return best;
}

double CpuSpeedScore() {
  static const double score = MeasureCpuRounds() * 100.0 / kReferenceRounds;
  return score;
}

}  // namespace blitz
