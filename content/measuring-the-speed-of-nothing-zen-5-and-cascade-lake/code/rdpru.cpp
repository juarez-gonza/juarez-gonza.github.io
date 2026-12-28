__attribute__((always_inline)) static inline std::uint64_t read_rdpru(std::uint32_t reg_id) {
  std::uint32_t lo, hi;
  // - Opcode: '0x0f, 0x01, 0xfd' corresponds to RDPRU as per
  //
  // ```
  // # CHECK: rdpru
  // 0x0f,0x01,0xfd
  // ```
  // in https://reviews.llvm.org/D128934
  //
  // - Input:  ECX = reg_id (e.g., 0 for MPERF, 1 for APERF)
  //
  // As per the same commit (https://reviews.llvm.org/D128934) we
  // get the register numbers for MPERF and APERF
  //
  // ```
  // #define __RDPRU_MPERF 0
  // #define __RDPRU_APERF 1
  // ```
  //
  // - Output: EDX:EAX = 64-bit register value

  __asm__ __volatile__ (
			".byte 0x0f, 0x01, 0xfd"
			: "=a" (lo), "=d" (hi)
			: "c" (reg_id)
			: // No additional clobbers
		       );
  return ((std::uint64_t)hi << 32) | lo;
}

int main() {
  constexpr std::uint32_t aperf_reg = 1;

  // setup before measuring...

  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(sched_getcpu(), &set);
  if (sched_setaffinity(0, sizeof(set), &set) != 0)
    throw std::runtime_error("Could not pin thread to a cpu");

  // ...

  _mm_lfence(); // LFENCE 1
  std::uint64_t begin = read_rdpru(aperf_reg);

  // ... Code to measure ...

  _mm_lfence(); // LFENCE 2
  std::uint64_t end = read_rdpru(aperf_reg);
  _mm_lfence(); // LFENCE 3

  std::uint64_t total_access_cycles = end - begin;
}
