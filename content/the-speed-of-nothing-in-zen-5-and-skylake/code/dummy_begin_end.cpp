/* -*- tab-width: 2; indent-tabs-mode: nil; -*- */

#include <cstdint>
#include <x86intrin.h>

std::uint64_t now() { return 0ULL; }

int main() {
  int cache_line_idx = 0;
  char cache_lines[64 * 64] = {};

  {
    // Measure time to access a given cache line
    std::uint64_t begin = now();
    *(volatile char*)cache_lines[cache_line_idx];
    std::uint64_t end = now();
    std::uint64_t total_access_time = end - begin;
  }

  {
    // Measure cycles to access a given cache line
    std::uint64_t begin = __rdtsc();
    *(volatile char*)cache_lines[cache_line_idx];
    std::uint64_t end = __rdtsc();
    std::uint64_t total_access_cycles = end - begin;
  }

  {
    // Measure cycles to access a given cache line
    _mm_lfence(); // LFENCE 1
    std::uint64_t begin = __rdtsc();

    *(volatile char*)cache_lines[cache_line_idx];

    _mm_lfence(); // LFENCE 2
    std::uint64_t end = __rdtsc();
    _mm_lfence(); // LFENCE 3

    std::uint64_t total_access_cycles = end - begin;
  }

  {
    // Measure cycles to access a given cache line
    std::uint64_t begin = __rdtscp();

    *(volatile char*)cache_lines[cache_line_idx];

    std::uint64_t end = __rdtscp();
    _mm_lfence();

    std::uint64_t total_access_cycles = end - begin;
  }
}
