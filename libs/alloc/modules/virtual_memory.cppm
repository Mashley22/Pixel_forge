module;

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <PixelForge/core/macros.hpp>

export module PixelForge.alloc:virtual_memory;

import PixelForge.core;

export namespace pf::alloc {

using size_type = std::size_t;

/**
 *@brief Page access permissions for a reserved or committed range
 */
enum class Protection : std::uint8_t {
  none = 0,
  read = 1u << 0,
  write = 1u << 1,
  execute = 1u << 2,
  read_write = (1u << 0) | (1u << 1),
  read_execute = (1u << 0) | (1u << 2),
  write_execute = (1u << 1) | (1u << 2),
  read_write_execute = (1u << 0) | (1u << 1) | (1u << 2),
};

using ProtectionFlags = Flag<Protection>;

/**
 *@brief Owning handle to a reserved virtual address range
 *
 * A reservation owns contiguous virtual address space with no committed pages.
 * commit() backs ranges immediately with the requested protection, while
 * commit_lazy() marks ranges to be backed on first access. protect() changes
 * permissions on committed ranges. The destructor releases the reservation
 * and all backing.
 */
class Reservation {
public:
  using size_type = std::size_t;
  using value_type = std::byte;

  Reservation() PF_NOEXCEPT = default;

  /**
   *@brief Reserve virtual address space without committing pages
   *
   * The reserved range starts inaccessible; pages become accessible only after
   * commit() or commit_lazy().
   *
   *@param size byte length to reserve
   *@param alignment required base alignment, 0 selects native page alignment
   */
  explicit Reservation(size_type size, size_type alignment = 0);

  Reservation(const Reservation&) = delete;
  Reservation&
  operator=(const Reservation&) = delete;
  Reservation(Reservation&& other) PF_NOEXCEPT;
  Reservation&
  operator=(Reservation&& other) PF_NOEXCEPT;
  ~Reservation() PF_NOEXCEPT;

  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT;

  [[nodiscard]] size_type
  size() const PF_NOEXCEPT;

  [[nodiscard]] size_type
  alignment() const PF_NOEXCEPT;

  /** Base address of the reserved virtual range, null when is_null() */
  [[nodiscard]] std::byte*
  data() PF_NOEXCEPT;

  [[nodiscard]] const std::byte*
  data() const PF_NOEXCEPT;

  /** Raw view over the full reservation; only committed ranges are accessible */
  [[nodiscard]] Buffer
  buffer() PF_NOEXCEPT;

  [[nodiscard]] BufferView
  buffer() const PF_NOEXCEPT;

  /** Commit the whole reservation and return a view over it */
  [[nodiscard]] Buffer
  commit(ProtectionFlags protection = ProtectionFlags(Protection::read_write));

  /**
   *@brief Commit a page-aligned subrange and return a view over it
   *
   * Pages become accessible immediately with the requested protection.
   */
  [[nodiscard]] Buffer
  commit(size_type offset,
         size_type size,
         ProtectionFlags protection = ProtectionFlags(Protection::read_write));

  /** Lazily commit the whole reservation and return a view over it */
  [[nodiscard]] Buffer
  commit_lazy(ProtectionFlags protection = ProtectionFlags(Protection::read_write));

  /**
   *@brief Lazily commit a page-aligned subrange and return a view over it
   *
   * Pages in the range are made accessible with the requested protection, but
   * physical backing is deferred until first access instead of being
   * pre-faulted.
   */
  [[nodiscard]] Buffer
  commit_lazy(size_type offset,
              size_type size,
              ProtectionFlags protection = ProtectionFlags(Protection::read_write));

  /**
   *@brief Change protection of the whole committed reservation
   */
  void
  protect(ProtectionFlags protection);

  /**
   *@brief Change protection of a page-aligned committed subrange
   */
  void
  protect(size_type offset, size_type size, ProtectionFlags protection);

  /**
   *@brief Drop the backing of the whole reservation while keeping it
   *       reserved, making the range inaccessible until committed again
   */
  void
  decommit();

  /**
   *@brief Drop the backing of a page-aligned subrange while keeping the
   *       reservation, making the range inaccessible until committed again
   */
  void
  decommit(size_type offset, size_type size);

  /** Drop the reservation and all committed backing */
  void
  release() PF_NOEXCEPT;

private:
  void
  validate_subrange_(size_type offset, size_type size) const;

  std::byte* m_data{nullptr};
  std::byte* m_mapping_base{nullptr};
  size_type m_mapping_size{0};
  size_type m_size{0};
  size_type m_span_size{0};
  size_type m_alignment{0};
};

/** Native virtual memory page size used for reservation/commit granularity */
[[nodiscard]] size_type
native_page_size() PF_NOEXCEPT;

} // namespace pf::alloc

namespace pf::alloc::detail {

using pf::alloc::Protection;
using pf::alloc::ProtectionFlags;
using pf::alloc::size_type;

[[noreturn]] void
throw_os_error(int error, const char* what) {
#if defined(_WIN32)
  throw std::system_error(error, std::system_category(), what);
#else
  throw std::system_error(error, std::generic_category(), what);
#endif
}

[[nodiscard]] constexpr std::uint8_t
protection_bits(ProtectionFlags flags) PF_NOEXCEPT {
  return static_cast<std::uint8_t>(flags.val());
}

[[nodiscard]] constexpr size_type
round_up_checked(size_type value, size_type alignment) {
  PF_REQUIRE(std::has_single_bit(alignment),
             "Reservation: alignment must be a power of two");
  PF_REQUIRE(value <= std::numeric_limits<size_type>::max() - (alignment - 1),
             "Reservation: size overflow");
  return (value + alignment - 1) & ~(alignment - 1);
}

[[nodiscard]] constexpr std::uintptr_t
align_up_uintptr(std::uintptr_t value, size_type alignment) PF_NOEXCEPT {
  return (value + static_cast<std::uintptr_t>(alignment - 1)) &
         ~static_cast<std::uintptr_t>(alignment - 1);
}

#if defined(_WIN32)
[[nodiscard]] DWORD
to_native_protection(ProtectionFlags flags) PF_NOEXCEPT {
  const auto bits = protection_bits(flags);
  const bool read = (bits & static_cast<std::uint8_t>(Protection::read)) != 0;
  const bool write = (bits & static_cast<std::uint8_t>(Protection::write)) != 0;
  const bool execute = (bits & static_cast<std::uint8_t>(Protection::execute)) != 0;

  if (execute) {
    if (write) {
      return PAGE_EXECUTE_READWRITE;
    }
    if (read) {
      return PAGE_EXECUTE_READ;
    }
    return PAGE_EXECUTE;
  }
  if (write) {
    // Win32 has no write-only protection; write implies read here.
    return PAGE_READWRITE;
  }
  if (read) {
    return PAGE_READONLY;
  }
  return PAGE_NOACCESS;
}
#else
[[nodiscard]] int
to_native_protection(ProtectionFlags flags) PF_NOEXCEPT {
  const auto bits = protection_bits(flags);
  int protection = PROT_NONE;
  if ((bits & static_cast<std::uint8_t>(Protection::read)) != 0) {
    protection |= PROT_READ;
  }
  if ((bits & static_cast<std::uint8_t>(Protection::write)) != 0) {
    protection |= PROT_WRITE;
  }
  if ((bits & static_cast<std::uint8_t>(Protection::execute)) != 0) {
    protection |= PROT_EXEC;
  }
  return protection;
}
#endif

void
set_protection(void* addr, size_type size, ProtectionFlags flags) {
#if defined(_WIN32)
  DWORD old_protection{};
  if (::VirtualProtect(addr, size, to_native_protection(flags), &old_protection) == 0) {
    throw_os_error(static_cast<int>(::GetLastError()),
                   "Reservation: VirtualProtect failed");
  }
#else
  if (::mprotect(addr, size, to_native_protection(flags)) != 0) {
    throw_os_error(errno, "Reservation: mprotect failed");
  }
#endif
}

void
touch_range_writable(void* addr, size_type size) {
  const size_type page_size = pf::alloc::native_page_size();
  volatile std::byte* bytes = static_cast<volatile std::byte*>(addr);
  for (size_type offset = 0; offset < size; offset += page_size) {
    const std::byte value = bytes[offset];
    bytes[offset] = value;
  }
}

void
apply_commit(void* addr, size_type size, ProtectionFlags flags, bool lazy) {
#if defined(_WIN32)
  const size_type page_size = pf::alloc::native_page_size();
  const DWORD target_protection = to_native_protection(flags);
  const bool needs_touch = !lazy && protection_bits(flags) != 0;

  for (size_type offset = 0; offset < size; offset += page_size) {
    auto* page = static_cast<std::byte*>(addr) + offset;
    MEMORY_BASIC_INFORMATION info{};
    if (::VirtualQuery(page, &info, sizeof(info)) == 0) {
      const int error = static_cast<int>(::GetLastError());
      throw_os_error(error, "Reservation: VirtualQuery failed");
    }

    if (info.State != MEM_COMMIT) {
      const DWORD initial_protection = needs_touch ? PAGE_READWRITE : target_protection;
      if (::VirtualAlloc(page, page_size, MEM_COMMIT, initial_protection) == nullptr) {
        const int error = static_cast<int>(::GetLastError());
        throw_os_error(error, "Reservation: VirtualAlloc commit failed");
      }
    } else if (!needs_touch) {
      DWORD old_protection{};
      if (::VirtualProtect(page, page_size, target_protection, &old_protection) == 0) {
        const int error = static_cast<int>(::GetLastError());
        throw_os_error(error, "Reservation: VirtualProtect failed");
      }
    }
  }

  if (needs_touch) {
    set_protection(addr, size, ProtectionFlags(Protection::read_write));
    touch_range_writable(addr, size);
    set_protection(addr, size, flags);
  }
#else
  if (lazy || protection_bits(flags) == 0) {
    set_protection(addr, size, flags);
    return;
  }

  set_protection(addr, size, ProtectionFlags(Protection::read_write));
  touch_range_writable(addr, size);
  set_protection(addr, size, flags);
#endif
}

void
discard_range(void* addr, size_type size) {
#if defined(_WIN32)
  if (::VirtualFree(addr, size, MEM_DECOMMIT) == 0) {
    throw_os_error(static_cast<int>(::GetLastError()),
                   "Reservation: VirtualFree decommit failed");
  }
#elif defined(MADV_DONTNEED)
  if (::madvise(addr, size, MADV_DONTNEED) != 0) {
    throw_os_error(errno, "Reservation: madvise failed");
  }
#elif defined(MADV_FREE)
  if (::madvise(addr, size, MADV_FREE) != 0) {
    throw_os_error(errno, "Reservation: madvise failed");
  }
#else
  (void) addr;
  (void) size;
#endif
}

void
decommit_range(void* addr, size_type size) {
  discard_range(addr, size);
#if !defined(_WIN32)
  set_protection(addr, size, ProtectionFlags(Protection::none));
#else
  (void) addr;
  (void) size;
#endif
}

} // namespace pf::alloc::detail

namespace pf::alloc {

size_type
native_page_size() PF_NOEXCEPT {
#if defined(_WIN32)
  SYSTEM_INFO system_info{};
  ::GetSystemInfo(&system_info);
  return static_cast<size_type>(system_info.dwPageSize);
#else
  const long page_size = ::sysconf(_SC_PAGESIZE);
  PF_REQUIRE(page_size > 0, "Reservation: failed to query native page size");
  return static_cast<size_type>(page_size);
#endif
}

Reservation::Reservation(size_type size, size_type alignment) {
  PF_REQUIRE(size != 0, "Reservation: size must be non-zero");
  const size_type page_size = native_page_size();
  if (alignment == 0) {
    alignment = page_size;
  }
  PF_REQUIRE(std::has_single_bit(alignment),
             "Reservation: alignment must be a power of two");

  const size_type effective_alignment = std::max(alignment, page_size);
  const size_type span_size = detail::round_up_checked(size, page_size);
  const size_type alignment_extra =
      effective_alignment > page_size ? effective_alignment : 0;
  PF_REQUIRE(span_size <= std::numeric_limits<size_type>::max() - alignment_extra,
             "Reservation: size overflow");
  const size_type mapping_size = span_size + alignment_extra;

#if defined(_WIN32)
  void* mapping = ::VirtualAlloc(nullptr, mapping_size, MEM_RESERVE, PAGE_NOACCESS);
  if (mapping == nullptr) {
    detail::throw_os_error(static_cast<int>(::GetLastError()),
                           "Reservation: VirtualAlloc reserve failed");
  }
#else
  void* mapping =
      ::mmap(nullptr, mapping_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mapping == MAP_FAILED) {
    detail::throw_os_error(errno, "Reservation: mmap reserve failed");
  }
#endif

  const auto raw = reinterpret_cast<std::uintptr_t>(mapping);
  const auto aligned = detail::align_up_uintptr(raw, effective_alignment);
  if (aligned < raw || aligned - raw > mapping_size - span_size) {
#if defined(_WIN32)
    (void) ::VirtualFree(mapping, 0, MEM_RELEASE);
#else
    (void) ::munmap(mapping, mapping_size);
#endif
    detail::throw_os_error(ENOMEM, "Reservation: address alignment overflow");
  }

  m_data = reinterpret_cast<std::byte*>(aligned);
  m_mapping_base = static_cast<std::byte*>(mapping);
  m_mapping_size = mapping_size;
  m_size = size;
  m_span_size = span_size;
  m_alignment = effective_alignment;
}

Reservation::Reservation(Reservation&& other) PF_NOEXCEPT
  : m_data(std::exchange(other.m_data, nullptr)),
    m_mapping_base(std::exchange(other.m_mapping_base, nullptr)),
    m_mapping_size(std::exchange(other.m_mapping_size, 0)),
    m_size(std::exchange(other.m_size, 0)),
    m_span_size(std::exchange(other.m_span_size, 0)),
    m_alignment(std::exchange(other.m_alignment, 0)) {}

Reservation&
Reservation::operator=(Reservation&& other) PF_NOEXCEPT {
  if (this != &other) {
    release();
    m_data = std::exchange(other.m_data, nullptr);
    m_mapping_base = std::exchange(other.m_mapping_base, nullptr);
    m_mapping_size = std::exchange(other.m_mapping_size, 0);
    m_size = std::exchange(other.m_size, 0);
    m_span_size = std::exchange(other.m_span_size, 0);
    m_alignment = std::exchange(other.m_alignment, 0);
  }
  return *this;
}

Reservation::~Reservation() PF_NOEXCEPT { release(); }

bool
Reservation::is_null() const PF_NOEXCEPT {
  return m_data == nullptr;
}

size_type
Reservation::size() const PF_NOEXCEPT {
  return m_size;
}

size_type
Reservation::alignment() const PF_NOEXCEPT {
  return m_alignment;
}

std::byte*
Reservation::data() PF_NOEXCEPT {
  return m_data;
}

const std::byte*
Reservation::data() const PF_NOEXCEPT {
  return m_data;
}

Buffer
Reservation::buffer() PF_NOEXCEPT {
  return Buffer{.data = m_data, .size = m_size};
}

BufferView
Reservation::buffer() const PF_NOEXCEPT {
  return BufferView{.data = m_data, .size = m_size};
}

void
Reservation::validate_subrange_(size_type offset, size_type size) const {
  PF_REQUIRE(!is_null(), "Reservation: operation on a null reservation");
  PF_REQUIRE(size != 0, "Reservation: size must be non-zero");
  const size_type page_size = native_page_size();
  PF_REQUIRE(offset % page_size == 0 && size % page_size == 0,
             "Reservation: offset and size must be page aligned");
  PF_REQUIRE(offset <= m_size && size <= m_size - offset,
             "Reservation: subrange exceeds reservation");
}

Buffer
Reservation::commit(ProtectionFlags protection) {
  PF_REQUIRE(!is_null(), "Reservation: commit on a null reservation");
  detail::apply_commit(m_data, m_span_size, protection, false);
  return Buffer{.data = m_data, .size = m_size};
}

Buffer
Reservation::commit(size_type offset, size_type size, ProtectionFlags protection) {
  validate_subrange_(offset, size);
  std::byte* const target = m_data + offset;
  detail::apply_commit(target, size, protection, false);
  return Buffer{.data = target, .size = size};
}

Buffer
Reservation::commit_lazy(ProtectionFlags protection) {
  PF_REQUIRE(!is_null(), "Reservation: commit_lazy on a null reservation");
  detail::apply_commit(m_data, m_span_size, protection, true);
  return Buffer{.data = m_data, .size = m_size};
}

Buffer
Reservation::commit_lazy(size_type offset, size_type size, ProtectionFlags protection) {
  validate_subrange_(offset, size);
  std::byte* const target = m_data + offset;
  detail::apply_commit(target, size, protection, true);
  return Buffer{.data = target, .size = size};
}

void
Reservation::protect(ProtectionFlags protection) {
  PF_REQUIRE(!is_null(), "Reservation: protect on a null reservation");
  detail::set_protection(m_data, m_span_size, protection);
}

void
Reservation::protect(size_type offset, size_type size, ProtectionFlags protection) {
  validate_subrange_(offset, size);
  detail::set_protection(m_data + offset, size, protection);
}

void
Reservation::decommit() {
  PF_REQUIRE(!is_null(), "Reservation: decommit on a null reservation");
  detail::decommit_range(m_data, m_span_size);
}

void
Reservation::decommit(size_type offset, size_type size) {
  validate_subrange_(offset, size);
  detail::decommit_range(m_data + offset, size);
}

void
Reservation::release() PF_NOEXCEPT {
  if (m_mapping_base != nullptr) {
#if defined(_WIN32)
    (void) ::VirtualFree(m_mapping_base, 0, MEM_RELEASE);
#else
    (void) ::munmap(m_mapping_base, m_mapping_size);
#endif
  }
  m_data = nullptr;
  m_mapping_base = nullptr;
  m_mapping_size = 0;
  m_size = 0;
  m_span_size = 0;
  m_alignment = 0;
}

} // namespace pf::alloc
