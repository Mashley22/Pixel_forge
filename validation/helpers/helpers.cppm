module;

#include <cstddef>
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

export struct alignas(LifeTimeTracker) LifeTimeTrackerStorage {
  std::byte data[sizeof(LifeTimeTracker)];
};

std::unordered_map<const LifeTimeTracker*, std::vector<LifeTimeTracker::OpInfo>>
    LifeTimeTracker::s_opLogs;

std::size_t LifeTimeTracker::s_counter{0};

}
