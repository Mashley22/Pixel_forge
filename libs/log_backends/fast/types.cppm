module;

#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:types;

import PixelForge.core;
import PixelForge.containers;
import PixelForge.mem;
import PixelForge.logging;

namespace pf::log::fast_backend {

using clock = std::chrono::system_clock;
using size_type = std::size_t;

using time_point_t = clock::time_point;

static_assert(std::is_convertible_v<decltype(Record::time), time_point_t>);

export constexpr std::size_t block_size = PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE;

// ConcurrentPoolArena requires a power-of-two block size; fail at compile
// time rather than in its constructor.
static_assert(std::has_single_bit(block_size),
              "PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE must be a power of two");

static_assert(sizeof(time_point_t) == sizeof(std::uint64_t));

PF_TEST_EXPORT
struct Header {
  time_point_t time{};
  std::uint32_t id{};
  std::uint16_t size{0};
  Level level{Level::DEBUG};
  bool is_last{true};
};

static_assert(sizeof(Header) == 2 * sizeof(time_point_t));
static_assert(alignof(Header) == alignof(time_point_t));

// Fixed per-block overhead charged before the first payload byte: the
// `Block::next` link word (an object pointer, sized here as void*) plus the
// first payload's Header. Payload adds no data members over Header, so
// sizeof(Header) is its size. These asserts sit here, rather than with the
// power-of-two assert above, because Header is defined below block_size.
constexpr size_type block_link_and_first_header_size = sizeof(void*) + sizeof(Header);

// Block must hold at least the link word and one Header, otherwise the
// sizeof(Block) == block_size assert below cannot hold.
static_assert(block_size >= block_link_and_first_header_size,
              "PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE must be large enough to hold "
              "the Block link word plus one Header");

// The largest payload recordable in one block is charged against
// Header::size (uint16_t) in Block::add_record, so it must fit.
// (stated as an implication so a too-small block_size, already rejected
// above, does not underflow into this message)
static_assert(block_size < block_link_and_first_header_size ||
                  block_size - block_link_and_first_header_size <=
                      std::numeric_limits<std::uint16_t>::max(),
              "PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE is too large: the maximum "
              "payload in one block must fit in Header::size (uint16_t)");

PF_TEST_EXPORT
struct Payload : public Header {

  constexpr Payload() = default;
  constexpr explicit Payload(const Header& header) : Header(header) {}

  PF_DELETE_COPY_CONSTRUCTOR(Payload);
  PF_DELETE_MOVE_CONSTRUCTOR(Payload);

  constexpr ~Payload() = default;

  [[nodiscard]] constexpr std::span<const char>
  data() const PF_NOEXCEPT {
    return std::span<const char>(pointer_cast<const char*>(this + 1), Header::size);
  }

  [[nodiscard]] constexpr std::span<char>
  data() PF_NOEXCEPT {
    return std::span<char>(pointer_cast<char*>(this + 1), Header::size);
  }

  // points one beyond the end of the payload
  [[nodiscard]] constexpr char*
  end() const PF_NOEXCEPT {
    return pointer_cast<char*>(pointer_cast<std::uintptr_t>(this + 1) + Header::size);
  }

  [[nodiscard]] constexpr Payload*
  next() const PF_NOEXCEPT {
    PF_REQUIRE(!Header::is_last);
    return next_loc();
  }

  [[nodiscard]] constexpr Payload*
  next_loc() const PF_NOEXCEPT {
    return pointer_cast<Payload*>(mem::align(end(), alignof(Payload)));
  }
};

PF_TEST_EXPORT
struct Block {
public:
  Block() PF_NOEXCEPT : m_impl(Impl{}) {}

  PF_PURE_FUNC
  Block*
  next() const PF_NOEXCEPT {
    return m_impl.impl.next;
  }

  PF_PURE_FUNC
  Block*&
  next() PF_NOEXCEPT {
    return m_impl.impl.next;
  }

  // returns the number of payload bytes recorded
  [[nodiscard]] constexpr size_type
  add_record(const Record& record) {
    PF_REQUIRE(record.msg.size() > 0);
    constexpr size_type iota = 64;
    const size_type remaining = max_remaining_payload_capacity();

    if (remaining < record.msg.size() && remaining < iota) {
      return 0;
    }

    Payload* new_payload{};

    if (is_empty()) {
      new_payload = &m_impl.impl.first;
    } else {
      new_payload = std::construct_at(last_payload()->next_loc());
      last_payload()->is_last = false;
    }

    *static_cast<Header*>(new_payload) = Header{
        .time = record.time,
        .id = record.id,
        .size = static_cast<std::uint16_t>(std::min(record.msg.size(), remaining)),
        .level = record.level,
        .is_last = true,
    };

    memcpy_host(Buffer::from(new_payload->data()),
                BufferView{.data = pointer_cast<const std::byte*>(record.msg.data()),
                           .size = new_payload->size});

    return new_payload->size;
  }

  /**
   * @brief The number of message bytes the next @ref add_record call can
   *        record, or 0 when even the next payload header cannot fit
   *
   * Unlike the raw bytes past the last payload, this charges the alignment
   * padding and the header of the next payload; the first record reuses the
   * in-block `first` header, so it is not charged twice.
   */
  PF_PURE_FUNC [[nodiscard]]
  constexpr size_type
  max_remaining_payload_capacity() const PF_NOEXCEPT {
    const auto start = pointer_cast<std::uintptr_t>(this);

    const std::uintptr_t next_data =
        is_empty()
            ? pointer_cast<std::uintptr_t>(last_payload()->end())
            : pointer_cast<std::uintptr_t>(last_payload()->next_loc()) + sizeof(Header);

    if (next_data > start + block_size) {
      return 0;
    }
    return block_size - static_cast<size_type>(next_data - start);
  }

  PF_PURE_FUNC [[nodiscard]]
  constexpr const Payload*
  first() const PF_NOEXCEPT {
    return &m_impl.impl.first;
  }

private:
  struct Impl {
    alignas(alignof(Payload)) Block* next{nullptr};

    static constexpr Header initial_header = {.size = 0, .is_last = true};

    Payload first{initial_header};
  };

  union FixedSizeImpl {
    Impl impl;
    std::array<std::byte, block_size> size_fix;
  };

  FixedSizeImpl m_impl;

private:
  PF_PURE_FUNC [[nodiscard]]
  constexpr const Payload*
  last_payload() const PF_NOEXCEPT {
    const Payload* next_payload = &m_impl.impl.first;
    while (!next_payload->is_last) {
      next_payload = next_payload->next();
    }
    return next_payload;
  }

  PF_PURE_FUNC [[nodiscard]]
  constexpr Payload*
  last_payload() PF_NOEXCEPT {
    Payload* next_payload = &m_impl.impl.first;
    while (!next_payload->is_last) {
      next_payload = next_payload->next();
    }
    return next_payload;
  }

  PF_PURE_FUNC [[nodiscard]]
  constexpr bool
  is_empty() const PF_NOEXCEPT {
    return m_impl.impl.first.size == 0;
  }
};

static_assert(sizeof(Block) == block_size);

}
