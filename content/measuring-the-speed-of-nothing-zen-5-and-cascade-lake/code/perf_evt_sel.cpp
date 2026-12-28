#include <cstdint>

struct IA32_PerfEvtSel {
  std::uint8_t event;
  std::uint8_t umask;
  bool edge{false};
  bool any{false};
  bool inv{false};
  std::uint8_t cmask{0};

  constexpr operator std::uint64_t() const noexcept {
    std::uint64_t ret  = 0;
    ret               |= event;
    ret               |= (static_cast<std::uint64_t>(umask) << 8);
    ret               |= (static_cast<std::uint64_t>(edge) << 18);
    ret               |= (static_cast<std::uint64_t>(any) << 21);
    ret               |= (static_cast<std::uint64_t>(inv) << 23);
    ret               |= (static_cast<std::uint64_t>(cmask) << 24);
    return ret;
  }
};

struct AmdPerfCtl {
  std::uint16_t event;  // 12 bits used
  std::uint8_t umask;
  bool edge{false};
  bool inv{false};
  std::uint8_t cmask{0};

  constexpr operator std::uint64_t() const noexcept {
    std::uint64_t ret  = 0;
    ret               |= (static_cast<std::uint64_t>(event) & 0xFFULL);
    ret               |= (static_cast<std::uint64_t>(umask) << 8);
    ret               |= (static_cast<std::uint64_t>(edge) << 18);
    ret               |= (static_cast<std::uint64_t>(inv) << 23);
    ret               |= (static_cast<std::uint64_t>(cmask) << 24);
    ret               |= ((static_cast<std::uint64_t>(event) >> 8) & 0xFULL) << 32;
    return ret;
  }
};

inline constexpr AmdPerfCtl amd_cycles_not_halted{.event = 0x076, .umask = 0x00};
inline constexpr IA32_PerfEvtSel intel_unhalted_core_cycles{.event = 0x3C, .umask = 0x00};

struct EventInfo {
  std::string_view name;
  perf_type_id type;
  std::uint64_t ev;
};

inline constexpr EventInfo amd_cycles_not_halted_evt{"LsNotHaltedCyc", PERF_TYPE_RAW, amd_cycles_not_halted};
inline constexpr EventInfo intel_unhalted_core_cycles_evt{"UnHalted Core Cycles", PERF_TYPE_RAW, intel_unhalted_core_cycles};

inline int perf_event_open(perf_event_attr * hw, pid_t pid, int cpu, int group_fd, unsigned long flags) {
  int fd = static_cast<int>(syscall(__NR_perf_event_open, hw, pid, cpu, group_fd, flags));
  if (fd == -1) {
    perror("Error creating event");
    throw std::runtime_error("Error creating event");
  }
  return fd;
}

// Helper function to setup a perf event structure (perf_event_attr; see man
// perf_open_event)
inline perf_event_attr configure_event(std::uint32_t type, std::uint64_t config, bool leader) {
  perf_event_attr pe;
  std::memset(&pe, 0, sizeof(pe));
  pe.type           = type;
  pe.config         = config;
  pe.disabled       = 1;
  pe.size           = sizeof(pe);
  pe.exclude_kernel = 1;
  pe.exclude_hv     = 1;

  if (leader) { pe.read_format = PERF_FORMAT_ID | PERF_FORMAT_GROUP; }
  return pe;
}

int main() {
  bool is_amd = false;

  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(sched_getcpu(), &set);
  if (sched_setaffinity(0, sizeof(set), &set) != 0)
    throw std::runtime_error("Could not pin thread to a cpu");

  EventInfo info = is_amd ? amd_cycles_not_halted_evt : intel_unhalted_core_cycles_evt ;
  perf_event_attr attr = configure_event(info.type, info.ev, false);
  attr.pinned = 1;
  int fd = perf_event_open(&attr, pid, cpu, -1, 0);
  ioctl(fd, PERF_EVENT_IOC_RESET, 0);
  ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);

  // Now we can take measurements

  _mm_lfence(); // LFENCE 1
  std::uint64_t begin = _rdpmc(0);

  // ... Code to measure ...

  _mm_lfence(); // LFENCE 2
  std::uint64_t end = _rdpmc(0);
  _mm_lfence(); // LFENCE 3

  std::uint64_t total_access_cycles = end - begin;

  // Disable after we are done taking measurements

  ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
}
