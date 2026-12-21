module;

#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:types;

import PixelForge.core;
import PixelForge.containers;
import PixelForge.mem;

namespace pf::log::fast_backend {

using clock = std::chrono::system_clock;
using size_type = std::size_t;

using time_point_t = clock::time_point;

static_assert(std::is_convertible_v<decltype(Record::time), time_point_t>);

export constexpr std::size_t block_size = PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE;

// ConcurrentPoolArena needs a power-of-two block size; fail here, not in its ctor.
static_assert(std::has_single_bit(block_size),
              "PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE must be a power of two");

inline std::atomic<std::uint64_t> g_sequence_counter{0};

export [[nodiscard]] std::uint64_t
next_sequence() PF_NOEXCEPT;

export [[nodiscard]] std::uint64_t
next_sequence() PF_NOEXCEPT {
  return g_sequence_counter.fetch_add(1, std::memory_order_relaxed) + 1;
}

static_assert(sizeof(time_point_t) == sizeof(std::uint64_t));

PF_TEST_EXPORT
struct Header {
  enum class Status : std::uint8_t {
    LastInBlock = std::uint8_t{0b001},
    FirstFragment = std::uint8_t{0b010},
    LastFragment = std::uint8_t{0b100},
  };
  static constexpr Status single = static_cast<Status>(0b111);

  [[nodiscard]] constexpr bool
  is_last() const {
    return (static_cast<std::uint8_t>(status) &
            static_cast<std::uint8_t>(Status::LastInBlock)) != 0;
  }

  time_point_t time{};
  std::uint64_t seq{};
  std::uint32_t id{};
  std::uint16_t size{0};
  Level level{Level::Debug};
  Status status{single};
};

constexpr size_type expected_header_size = 24;
constexpr size_type expected_header_alignment = 8;

static_assert(sizeof(Header) == expected_header_size);
static_assert(alignof(Header) == expected_header_alignment);

// Per-block overhead: `Block::next` link word + first payload Header
// (Payload adds no members). Lives here because Header follows block_size.
constexpr size_type block_link_and_first_header_size = 2 * sizeof(void*) + sizeof(Header);

static_assert(block_size >= block_link_and_first_header_size,
              "PIXELFORGE_FAST_LOG_BACKEND_BLOCK_SIZE must be large enough to hold "
              "the Block link word plus one Header");

// Max payload per block must fit in Header::size (uint16_t); implication avoids
// underflow.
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
  data() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return std::span<const char>(pointer_cast<const char*>(this + 1), Header::size);
  }

  [[nodiscard]] constexpr std::span<char>
  data() PF_NOEXCEPT PF_LIFETIMEBOUND {
    return std::span<char>(pointer_cast<char*>(this + 1), Header::size);
  }

  // points one beyond the end of the payload
  [[nodiscard]] constexpr char*
  end() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return pointer_cast<char*>(pointer_cast<std::uintptr_t>(this + 1) + Header::size);
  }

  [[nodiscard]] constexpr Payload*
  next() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    PF_REQUIRE(!is_last());
    return next_loc();
  }

  [[nodiscard]] constexpr Payload*
  next_loc() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return pointer_cast<Payload*>(mem::align(end(), alignof(Payload)));
  }
};

PF_TEST_EXPORT
struct Block {
public:
  Block() PF_NOEXCEPT : m_impl{} { std::construct_at(&m_impl.impl); }

  ~Block() PF_NOEXCEPT = default;

  // Copies deep-copy inline payloads and keep the non-owning next link;
  // moves transfer next and leave the source empty and reusable. The link
  // is atomic, so a Block itself can be the queue node.
  Block(const Block& other) PF_NOEXCEPT : Block{} {
    m_impl.impl.next.store(other.m_impl.impl.next.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
    copy_payloads_from_(other);
  }

  // NOLINTNEXTLINE(bugprone-exception-escape)
  Block(Block&& other) PF_NOEXCEPT : Block{} {
    m_impl.impl.next.store(other.m_impl.impl.next.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
    other.m_impl.impl.next.store(nullptr, std::memory_order_relaxed);
    copy_payloads_from_(other);
    other.clear_payloads_();
  }

  Block&
  operator=(const Block& other) PF_NOEXCEPT {
    if (this == &other) return *this;
    m_impl.impl.next.store(other.m_impl.impl.next.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
    copy_payloads_from_(other);
    return *this;
  }

  Block&
  // NOLINTNEXTLINE(bugprone-exception-escape)
  operator=(Block&& other) PF_NOEXCEPT {
    if (this == &other) return *this;
    m_impl.impl.next.store(other.m_impl.impl.next.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
    other.m_impl.impl.next.store(nullptr, std::memory_order_relaxed);
    copy_payloads_from_(other);
    other.clear_payloads_();
    return *this;
  }

  PF_PURE_FUNC
  std::atomic<Block*>&
  next() PF_NOEXCEPT PF_LIFETIMEBOUND {
    return m_impl.impl.next;
  }

  PF_PURE_FUNC
  const std::atomic<Block*>&
  next() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return m_impl.impl.next;
  }

  // returns the number of payload bytes recorded
  // NOTE: the status is stored as given, no fragment bookkeeping; record
  // splitting with real fragment flags is the logger's job
  [[nodiscard]] constexpr size_type
  add_record(const Record& record) {
    return add_record(record, next_sequence(), Header::single);
  }

  [[nodiscard]] constexpr size_type
  add_record(const Record& record,
             std::uint64_t seq,
             Header::Status status = Header::single) {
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
      new_payload = std::construct_at(m_impl.impl.tail->next_loc());
      m_impl.impl.tail->status = static_cast<Header::Status>(
          static_cast<unsigned>(
              pf::Flag<Header::Status>(m_impl.impl.tail->status).val()) &
          ~static_cast<unsigned>(Header::Status::LastInBlock));
    }

    m_impl.impl.tail = new_payload;

    *static_cast<Header*>(new_payload) = Header{
        .time = record.time,
        .seq = seq,
        .id = record.id,
        .size = static_cast<std::uint16_t>(std::min(record.msg.size(), remaining)),
        .level = record.level,
        .status = status,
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
            ? pointer_cast<std::uintptr_t>(m_impl.impl.tail->end())
            : pointer_cast<std::uintptr_t>(m_impl.impl.tail->next_loc()) + sizeof(Header);

    if (next_data > start + block_size) {
      return 0;
    }
    return block_size - static_cast<size_type>(next_data - start);
  }

  PF_PURE_FUNC [[nodiscard]]
  constexpr const Payload*
  first() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return &m_impl.impl.first;
  }

  /**
   * @brief View of the block's payload region, excluding queue link and
   *        runtime payload-chain bookkeeping
   */
  PF_PURE_FUNC [[nodiscard]]
  constexpr std::span<const std::byte>
  payload_bytes() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    const auto* begin = pointer_cast<const std::byte*>(first());
    const auto* block_begin = pointer_cast<const std::byte*>(this);
    return {begin, block_size - static_cast<size_type>(begin - block_begin)};
  }

private:
  struct Impl {
    Impl() = default;

    // the link word a queue node needs; atomic so a Block is the node itself
    alignas(alignof(Payload)) std::atomic<Block*> next{};

    // Runtime-only cache of the last payload in the chain; updated on every
    // append.
    Payload* tail{&first};

    static constexpr Header initial_header = {.size = 0, .status = Header::single};

    Payload first{initial_header};
  };

  // Impl = link word + first payload Header; Payload adds no members.
  static_assert(sizeof(Impl) == block_link_and_first_header_size &&
                    sizeof(Payload) == sizeof(Header),
                "Block Impl/Payload layout must match the charged per-block overhead");

  union FixedSizeImpl {
    Impl impl;
    std::array<std::byte, block_size> size_fix;
  };

  FixedSizeImpl m_impl;

private:
  PF_PURE_FUNC [[nodiscard]]
  constexpr const Payload*
  last_payload() const PF_NOEXCEPT {
    return m_impl.impl.tail;
  }

  PF_PURE_FUNC [[nodiscard]]
  constexpr Payload*
  last_payload() PF_NOEXCEPT {
    return m_impl.impl.tail;
  }

  PF_PURE_FUNC [[nodiscard]]
  constexpr bool
  is_empty() const PF_NOEXCEPT {
    return m_impl.impl.first.size == 0;
  }

  void
  clear_payloads_() PF_NOEXCEPT {
    m_impl.impl.tail = &m_impl.impl.first;
    static_cast<Header&>(m_impl.impl.first) = Header{};
  }

  void
  copy_payloads_from_(const Block& other) PF_NOEXCEPT {
    const Payload* source = other.first();
    Payload* destination = &m_impl.impl.first;

    while (true) {
      static_cast<Header&>(*destination) = static_cast<const Header&>(*source);
      const std::span<const char> data = source->data();
      if (!data.empty()) {
        memcpy_host(Buffer::from(destination->data()),
                    BufferView{.data = pointer_cast<const std::byte*>(data.data()),
                               .size = data.size()});
      }
      m_impl.impl.tail = destination;
      if (source == other.last_payload()) break;

      source = source->next_loc();
      destination = std::construct_at(destination->next_loc());
    }
  }
};

static_assert(sizeof(Block) == block_size);

// a Block links itself, so in a queue holding Blocks the node is the Block
static_assert(adapters::AtomicForwardIterable_c<Block>,
              "Block must satisfy the atomic forward iterable node contract");

}
