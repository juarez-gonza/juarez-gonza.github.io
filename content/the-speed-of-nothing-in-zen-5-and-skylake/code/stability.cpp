#include <vector>
#include <cstdint>
#include <immintrin.h>

struct Clock {
  static std::uint64_t start() { return 0; }
  static std::uint64_t end() { return 0; }
};

int main() {

  static constexpr std::size_t N = 1'000'000;
  static constexpr std::size_t M = 1000;

  std::vector<std::vector<std::uint64_t>> ensemble(M, std::vector<std::uint64_t>(N, 0));
  for (auto& run : ensemble) {
    for (auto & d : run) {
      // The serialization lives in Clock::start()/Clock::end().
      std::uint64_t const begin = Clock::start();
      std::uint64_t const end   = Clock::end();
      d                         = end - begin;
    }

    _mm_lfence(); // serialize runs
  }
}
