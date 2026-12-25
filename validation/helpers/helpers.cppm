module;

#include <cstddef>
#include <stdexcept>
#include <unordered_map>
#include <vector>

export module PixelForge.validation_helpers;

namespace pf_vh {

export class LifeTimeTracker {
public:
  enum class OpType : char {
    DefaultConstruct,
    Construct,
    CopyConstruct,
    CopyAssign,
    MoveConstruct,
    MoveAssign,
    Destruct
  };

  struct OpInfo {
    std::size_t id;
    OpType type;

    bool
    operator==(const OpInfo&) const = default;
  };

  static const std::unordered_map<const LifeTimeTracker*, std::vector<OpInfo>>&
  opLogs() {
    return s_opLogs;
  }

  struct DeferClear {
    ~DeferClear() noexcept {
      s_opLogs.clear();
      s_counter = 0;
    }
  };

  LifeTimeTracker() : m_id(s_counter++) { log_(OpType::DefaultConstruct); }

  LifeTimeTracker(int /*unused*/) : m_id(s_counter++) { log_(OpType::Construct); }

  LifeTimeTracker(LifeTimeTracker&& /*unused*/) : m_id(s_counter++) {
    log_(OpType::MoveConstruct);
  }

  LifeTimeTracker(const LifeTimeTracker& /*unused*/) : m_id(s_counter++) {
    log_(OpType::CopyConstruct);
  }

  LifeTimeTracker&
  operator=([[maybe_unused]] const LifeTimeTracker& other) {
    log_(OpType::CopyAssign);
    return *this;
  }

  LifeTimeTracker&
  operator=([[maybe_unused]] LifeTimeTracker&& other) {
    log_(OpType::MoveAssign);
    return *this;
  }

  ~LifeTimeTracker() { log_(OpType::Destruct); }

private:
  void
  log_(const OpType& type) {
    s_opLogs[this].push_back({.id = m_id, .type = type});
  }

  std::size_t m_id;
  static std::unordered_map<const LifeTimeTracker*, std::vector<OpInfo>> s_opLogs;
  static std::size_t s_counter;
};

export struct ThrowOnCopy {
  static inline bool armed{false};
  static inline std::size_t remaining{0};

  int value{0};

  ThrowOnCopy() = default;
  explicit ThrowOnCopy(int v) : value(v) {}

  ThrowOnCopy(const ThrowOnCopy& other) : value(other.value) {
    if (armed && remaining-- == 0) {
      throw std::runtime_error("ThrowOnCopy");
    }
  }

  ThrowOnCopy(ThrowOnCopy&& other) noexcept : value(other.value) {}
  ThrowOnCopy&
  operator=(const ThrowOnCopy&) = default;
  ThrowOnCopy&
  operator=(ThrowOnCopy&&) noexcept = default;
  ~ThrowOnCopy() = default;
};

export struct ThrowOnMoveAssign {
  static inline bool armed{false};
  static inline std::size_t remaining{0};

  int value{0};

  ThrowOnMoveAssign() = default;
  explicit ThrowOnMoveAssign(int v) : value(v) {}
  ThrowOnMoveAssign(const ThrowOnMoveAssign&) = default;
  ThrowOnMoveAssign(ThrowOnMoveAssign&&) noexcept = default;

  ThrowOnMoveAssign&
  // NOLINTNEXTLINE(bugprone-exception-escape) - intentionally throws on demand
  operator=(ThrowOnMoveAssign&& other) {
    if (armed && remaining-- == 0) {
      throw std::runtime_error("ThrowOnMoveAssign");
    }
    value = other.value;
    return *this;
  }
  ~ThrowOnMoveAssign() = default;
};

export struct alignas(LifeTimeTracker) LifeTimeTrackerStorage {
  std::byte data[sizeof(LifeTimeTracker)];
};

std::unordered_map<const LifeTimeTracker*, std::vector<LifeTimeTracker::OpInfo>>
    LifeTimeTracker::s_opLogs;

std::size_t LifeTimeTracker::s_counter{0};

}
