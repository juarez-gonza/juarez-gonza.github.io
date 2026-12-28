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

struct event_info {
  std::string_view name;
  perf_type_id type;
  std::uint64_t ev;
};

inline constexpr event_info intel_unhalted_core_cycles{"UnHalted Core Cycles",
                                                       PERF_TYPE_RAW,
                                                       IA32_PerfEvtSel{.event = 0x3C, .umask = 0x00}};

inline constexpr event_info amd_cycles_not_halted{"LsNotHaltedCyc",
                                                  PERF_TYPE_RAW,
                                                  AmdPerfCtl{.event = 0x076, .umask = 0x00}};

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
  // exclude_kernel, exclude_hv, and exclude_idle are set to 0 since
  // we care about such noise.

  if (leader)
    pe.read_format = PERF_FORMAT_ID | PERF_FORMAT_GROUP;
  return pe;
}

class perf_counter {

  event_info info_;
  int fd_{-1};
  const volatile perf_event_mmap_page *page_{nullptr};

  static std::uint64_t rdpmc_raw(std::uint32_t idx) noexcept {
    return _rdpmc(static_cast<int>(idx));
  }

  void ioctl_or_throw(unsigned long request) {
    if (::ioctl(fd_, request, 0) == -1)
      throw std::runtime_error("Error in event ioctl");
  }

  void release() noexcept {
    if (page_) {
      ::munmap(const_cast<perf_event_mmap_page *>(page_),
	       static_cast<std::size_t>(::sysconf(_SC_PAGESIZE)));
      page_ = nullptr;
    }
    if (fd_ != -1) {
      ::close(fd_);
      fd_ = -1;
    }
  }

  bool can_read_pmc() const {
    std::uint32_t seq;
    bool can_read_pmc{false};
    do {
      seq = page_->lock;
      asm volatile("" ::: "memory");
      can_read_pmc = page_->cap_user_rdpmc;
      asm volatile("" ::: "memory");
    } while (page_->lock != seq);
    return can_read_pmc;
  }

public:
  explicit perf_counter(const event_info &info, pid_t pid = 0, int cpu = -1)
    : info_{info} {
    perf_event_attr attr = configure_event(info.type, info.ev, false);
    attr.pinned = 1; // fix it to a hardware counter
    fd_ = perf_event_open(&attr, pid, cpu, -1, 0);

    void *p = ::mmap(nullptr, static_cast<std::size_t>(::sysconf(_SC_PAGESIZE)),
		     PROT_READ, MAP_SHARED, fd_, 0);
    if (p == MAP_FAILED) {
      ::close(fd_);
      throw std::runtime_error("Error mapping event");
    }

    page_ = static_cast<const volatile perf_event_mmap_page *>(p);
    if (not can_read_pmc()) {
      release();
      throw std::runtime_error("rdpmc is not allowed for this event "
			       "(see /sys/bus/event_source/devices/cpu/rdpmc)");
    }
  }

  perf_counter(const perf_counter &) = delete;
  perf_counter &operator=(const perf_counter &) = delete;

  perf_counter(perf_counter &&o) noexcept
    : info_{o.info_}, fd_{std::exchange(o.fd_, -1)}, page_{std::exchange(o.page_, nullptr)} {}

  perf_counter &operator=(perf_counter &&o) noexcept {
    if (this != &o) {
      release();
      info_ = o.info_;
      fd_   = std::exchange(o.fd_, -1);
      page_ = std::exchange(o.page_, nullptr);
    }
    return *this;
  }

  ~perf_counter() { release(); }

  const event_info &info() const noexcept { return info_; }

  void enable() { ioctl_or_throw(PERF_EVENT_IOC_ENABLE); }
  void disable() { ioctl_or_throw(PERF_EVENT_IOC_DISABLE); }
  void reset() { ioctl_or_throw(PERF_EVENT_IOC_RESET); }

  std::uint64_t read_rdpmc() const;

  std::uint64_t raw_delta(std::uint64_t begin, std::uint64_t end) const noexcept {
    std::uint32_t seq;
    std::uint32_t width;
    do {
      seq = page_->lock;
      asm volatile("" ::: "memory");
      width = page_->pmc_width;
      asm volatile("" ::: "memory");
    } while (page_->lock != seq);
    std::uint64_t mask = width >= 64 ? ~0ULL : ((1ULL << width) - 1);
    return (end - begin) & mask;
  }
};

std::uint64_t perf_counter::read_rdpmc() const {
  std::uint32_t seq;
  std::uint64_t count;
  do {
    seq = page_->lock;

    // compiler barrier as used in `man perf_event_open(2)`
    asm volatile("" ::: "memory");

    std::uint32_t idx = page_->index;
    if (idx != 0) {
      std::uint32_t width = page_->pmc_width;
      std::uint64_t pmc = _rdpmc(static_cast<int>(idx - 1));
      // Sign extend from the counter width
      pmc <<= (64 - width);
      pmc = static_cast<std::uint64_t>(static_cast<std::int64_t>(pmc) >> (64 - width));
      count = pmc + static_cast<std::uint64_t>(page_->offset);
    } else {
      throw std::runtime_error("Cannot use RDPMC instruction");
    }

    asm volatile("" ::: "memory");
  } while (page_->lock != seq);
  return count;
}

struct pmc_clock : perf_counter {
  static constexpr std::string_view name = "pmc";

  using perf_counter::perf_counter;

  __attribute__((always_inline)) inline std::uint64_t now() noexcept {
    return perf_counter::read_rdpmc();
  }

  __attribute__((always_inline)) inline std::uint64_t start() noexcept {
    _mm_lfence();
    return perf_counter::read_rdpmc();
  }

  __attribute__((always_inline)) inline std::uint64_t end() noexcept {
    _mm_lfence();
    std::uint64_t t = perf_counter::read_rdpmc();
    _mm_lfence();
    return t;
  }

  std::uint64_t delta(std::uint64_t b, std::uint64_t e) noexcept {
    return perf_counter::raw_delta(b, e);
  }

  void setup() {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(sched_getcpu(), &set);
    if (sched_setaffinity(0, sizeof(set), &set) != 0)
      throw std::runtime_error("Could not pin thread to a cpu");
  }
};

int main() {
  bool is_amd = false;

  event_info info = is_amd ? amd_cycles_not_halted : intel_unhalted_core_cycles;
  pmc_clock clk{ev};
  clk.setup();

  ioctl(fd, PERF_EVENT_IOC_RESET, 0);
  ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);

  // Now we can take measurements

  std::uint64_t begin = clk.start();

  // ... Code to measure ...

  std::uint64_t end = clk.end();

  // clk.delta() is morally equivalet to end - begin (but there is
  // some masking to PMC microarchitecture width going on in between)
  std::uint64_t total_access_cycles = clk.delta(begin, end);

  // Disable after we are done taking measurements

  ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
}
