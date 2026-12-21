module;

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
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

import :exception;
import PixelForge.core;
import PixelForge.mem;

export namespace pf::alloc {

using size_type = std::size_t;

/**
 *@brief Page granularity requested for a reservation
 *
 * `large` requests the operating system's large-page granularity as a
 * best-effort hint; it falls back to the native page size where unsupported.
 */
enum class PageSize : std::uint8_t {
  Normal,
  Large,
};

/**
 *@brief Page access permissions for a reserved or committed range
 */
enum class Protection : std::uint8_t {
  None = 0,
  Read = 1u << 0,
  Write = 1u << 1,
  Execute = 1u << 2,
  ReadWrite = (1u << 0) | (1u << 1),
  ReadExecute = (1u << 0) | (1u << 2),
  WriteExecute = (1u << 1) | (1u << 2),
  ReadWriteExecute = (1u << 0) | (1u << 1) | (1u << 2),
};

// NOLINTNEXTLINE(readability-identifier-naming) - public flag alias stays CamelCase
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
   *@param alignment required base alignment, 0 selects page-size alignment
   *@param page_size page granularity to request (large may fall back)
   */
  explicit Reservation(size_type size,
                       size_type alignment = 0,
                       PageSize page_size = PageSize::Normal);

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

  /** Effective page granularity used for alignment and commit ranges */
  [[nodiscard]] size_type
  page_size() const PF_NOEXCEPT;

  /** Base address of the reserved virtual range, null when is_null() */
  [[nodiscard]] std::byte*
  data() PF_NOEXCEPT PF_LIFETIMEBOUND;

  [[nodiscard]] const std::byte*
  data() const PF_NOEXCEPT PF_LIFETIMEBOUND;

  /** Raw view over the full reservation; only committed ranges are accessible */
  [[nodiscard]] Buffer
  buffer() PF_NOEXCEPT PF_LIFETIMEBOUND;

  [[nodiscard]] BufferView
  buffer() const PF_NOEXCEPT PF_LIFETIMEBOUND;

  /** Commit the whole reservation and return a view over it */
  [[nodiscard]] Buffer
  commit(ProtectionFlags protection = ProtectionFlags(Protection::ReadWrite))
      PF_LIFETIMEBOUND;

  /**
   *@brief Commit a page-aligned subrange and return a view over it
   *
   * Pages become accessible immediately with the requested protection.
   */
  [[nodiscard]] Buffer
  commit(size_type offset,
         size_type size,
         ProtectionFlags protection = ProtectionFlags(Protection::ReadWrite))
      PF_LIFETIMEBOUND;

  /** Lazily commit the whole reservation and return a view over it */
  [[nodiscard]] Buffer
  commit_lazy(ProtectionFlags protection = ProtectionFlags(Protection::ReadWrite))
      PF_LIFETIMEBOUND;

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
              ProtectionFlags protection = ProtectionFlags(Protection::ReadWrite))
      PF_LIFETIMEBOUND;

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

  [[nodiscard]] size_type
  span_size_() const;

  Buffer m_mapping{};
  Buffer m_buffer{};
  size_type m_page_size{0};
  size_type m_alignment{0};
};

/** Native virtual memory page size used for reservation/commit granularity */
[[nodiscard]] size_type
native_page_size() PF_NOEXCEPT;

/**
 *@brief Operating system large-page size, or 0 if large pages are unavailable
 */
[[nodiscard]] size_type
large_page_size() PF_NOEXCEPT;

} // namespace pf::alloc

namespace pf::alloc::detail {

namespace {

using pf::alloc::Protection;
using pf::alloc::ProtectionFlags;
using pf::alloc::size_type;

[[noreturn]] void
throw_os_error(int error, const char* what) {
  throw pf::alloc::SystemError(error, what);
}

[[nodiscard]] constexpr std::uint8_t
protection_bits(ProtectionFlags flags) PF_NOEXCEPT {
  return static_cast<std::uint8_t>(flags.val());
}

#if defined(_WIN32)
[[nodiscard]] DWORD
to_native_protection(ProtectionFlags flags) PF_NOEXCEPT {
  const auto bits = protection_bits(flags);
  const bool read = (bits & static_cast<std::uint8_t>(Protection::Read)) != 0;
  const bool write = (bits & static_cast<std::uint8_t>(Protection::Write)) != 0;
  const bool execute = (bits & static_cast<std::uint8_t>(Protection::Execute)) != 0;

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
  if ((bits & static_cast<std::uint8_t>(Protection::Read)) != 0) {
    protection |= PROT_READ;
  }
  if ((bits & static_cast<std::uint8_t>(Protection::Write)) != 0) {
    protection |= PROT_WRITE;
  }
  if ((bits & static_cast<std::uint8_t>(Protection::Execute)) != 0) {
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
apply_commit(
    void* addr, size_type size, size_type touch_size, ProtectionFlags flags, bool lazy) {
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
    set_protection(addr, size, ProtectionFlags(Protection::ReadWrite));
    touch_range_writable(addr, touch_size);
    set_protection(addr, size, flags);
  }
#else
  if (lazy || protection_bits(flags) == 0) {
    set_protection(addr, size, flags);
    return;
  }

  set_protection(addr, size, ProtectionFlags(Protection::ReadWrite));
  touch_range_writable(addr, touch_size);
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
  set_protection(addr, size, ProtectionFlags(Protection::None));
#else
  (void) addr;
  (void) size;
#endif
}

#if defined(__linux__)
[[nodiscard]] size_type
read_decimal_file(const char* path) PF_NOEXCEPT {
  try {
    std::ifstream file(path);
    if (!file.is_open()) {
      return 0;
    }
    unsigned long long value = 0;
    file >> value;
    file.close();
    if (file.fail() ||
        value > static_cast<unsigned long long>(std::numeric_limits<size_type>::max())) {
      return 0;
    }
    return static_cast<size_type>(value);
  } catch (...) {
    return 0;
  }
}

[[nodiscard]] bool
transparent_huge_pages_enabled() PF_NOEXCEPT {
  std::ifstream file("/sys/kernel/mm/transparent_hugepage/enabled");
  if (!file.is_open()) {
    return false;
  }
  constexpr std::size_t line_length = 256;
  std::array<char, line_length> line{};
  file.getline(line.data(), static_cast<std::streamsize>(line.size()));
  const bool failed = file.fail() && !file.eof();
  file.close();
  if (failed || file.gcount() == 0) {
    return false;
  }
  return std::strstr(line.data(), "[never]") == nullptr;
}

#endif

} // namespace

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

size_type
large_page_size() PF_NOEXCEPT {
#if defined(__linux__)
  static const size_type value = []() PF_NOEXCEPT -> size_type {
    if (!detail::transparent_huge_pages_enabled()) {
      return 0;
    }
    const size_type candidate =
        detail::read_decimal_file("/sys/kernel/mm/transparent_hugepage/hpage_pmd_size");
    const size_type native = native_page_size();
    if (candidate <= native || !std::has_single_bit(candidate)) {
      return 0;
    }
    return candidate;
  }();
  return value;
#elif defined(_WIN32)
  // Windows large pages require MEM_LARGE_PAGES with reserved+committed
  // allocation and SeLockMemoryPrivilege; not wired to the two-phase API yet.
  return 0;
#else
  return 0;
#endif
}

Reservation::Reservation(size_type size, size_type alignment, PageSize page_size) {
  PF_REQUIRE(size != 0, "Reservation: size must be non-zero");
  const size_type native_size = native_page_size();
  size_type granularity = native_size;
  if (page_size == PageSize::Large) {
    const size_type large_size = large_page_size();
    if (large_size != 0) {
      granularity = large_size;
    }
  }
  if (alignment == 0) {
    alignment = granularity;
  }
  PF_REQUIRE(std::has_single_bit(alignment),
             "Reservation: alignment must be a power of two");

  const size_type effective_alignment = std::max(alignment, granularity);
  const size_type span_size = pf::mem::align_up_checked(size, granularity);
  const size_type alignment_extra =
      effective_alignment > native_size ? effective_alignment : 0;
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
  const auto aligned = pf::mem::align(raw, effective_alignment);
  if (aligned < raw || aligned - raw > mapping_size - span_size) {
#if defined(_WIN32)
    (void) ::VirtualFree(mapping, 0, MEM_RELEASE);
#else
    (void) ::munmap(mapping, mapping_size);
#endif
    detail::throw_os_error(ENOMEM, "Reservation: address alignment overflow");
  }

  m_mapping = Buffer::from(static_cast<std::byte*>(mapping), mapping_size);
  m_buffer = Buffer::from(pointer_cast<std::byte*>(aligned), size);
  m_page_size = granularity;
  m_alignment = effective_alignment;

#if !defined(_WIN32) && defined(MADV_HUGEPAGE)
  if (granularity > native_size) {
    (void) ::madvise(m_buffer.data, span_size, MADV_HUGEPAGE);
  }
#endif
}

Reservation::Reservation(Reservation&& other) PF_NOEXCEPT
  : m_mapping(std::exchange(other.m_mapping, Buffer::null())),
    m_buffer(std::exchange(other.m_buffer, Buffer::null())),
    m_page_size(std::exchange(other.m_page_size, 0)),
    m_alignment(std::exchange(other.m_alignment, 0)) {}

Reservation&
Reservation::operator=(Reservation&& other) PF_NOEXCEPT {
  if (this != &other) {
    release();
    m_mapping = std::exchange(other.m_mapping, Buffer::null());
    m_buffer = std::exchange(other.m_buffer, Buffer::null());
    m_page_size = std::exchange(other.m_page_size, 0);
    m_alignment = std::exchange(other.m_alignment, 0);
  }
  return *this;
}

Reservation::~Reservation() PF_NOEXCEPT { release(); }

bool
Reservation::is_null() const PF_NOEXCEPT {
  return m_buffer.is_null();
}

size_type
Reservation::size() const PF_NOEXCEPT {
  return m_buffer.size;
}

size_type
Reservation::alignment() const PF_NOEXCEPT {
  return m_alignment;
}

size_type
Reservation::page_size() const PF_NOEXCEPT {
  return m_page_size;
}

std::byte*
Reservation::data() PF_NOEXCEPT {
  return m_buffer.data;
}

const std::byte*
Reservation::data() const PF_NOEXCEPT {
  return m_buffer.data;
}

Buffer
Reservation::buffer() PF_NOEXCEPT {
  return m_buffer;
}

BufferView
Reservation::buffer() const PF_NOEXCEPT {
  return BufferView{.data = m_buffer.data, .size = m_buffer.size};
}

size_type
Reservation::span_size_() const {
  return pf::mem::align_up_checked(m_buffer.size, m_page_size);
}

void
Reservation::validate_subrange_(size_type offset, size_type size) const {
  PF_REQUIRE(!is_null(), "Reservation: operation on a null reservation");
  PF_REQUIRE(size != 0, "Reservation: size must be non-zero");
  PF_REQUIRE(offset % m_page_size == 0 && size % m_page_size == 0,
             "Reservation: offset and size must be aligned to page_size()");
  PF_REQUIRE(offset <= m_buffer.size && size <= m_buffer.size - offset,
             "Reservation: subrange exceeds reservation");
}

Buffer
Reservation::commit(ProtectionFlags protection) {
  PF_REQUIRE(!is_null(), "Reservation: commit on a null reservation");
  const size_type span = span_size_();
  const size_type touch_span =
      pf::mem::align_up_checked(m_buffer.size, native_page_size());
  detail::apply_commit(m_buffer.data, span, touch_span, protection, false);
  return m_buffer;
}

Buffer
Reservation::commit(size_type offset, size_type size, ProtectionFlags protection) {
  validate_subrange_(offset, size);
  std::byte* const target = m_buffer.data + offset;
  detail::apply_commit(target, size, size, protection, false);
  return Buffer{.data = target, .size = size};
}

Buffer
Reservation::commit_lazy(ProtectionFlags protection) {
  PF_REQUIRE(!is_null(), "Reservation: commit_lazy on a null reservation");
  detail::apply_commit(m_buffer.data, span_size_(), 0, protection, true);
  return m_buffer;
}

Buffer
Reservation::commit_lazy(size_type offset, size_type size, ProtectionFlags protection) {
  validate_subrange_(offset, size);
  std::byte* const target = m_buffer.data + offset;
  detail::apply_commit(target, size, 0, protection, true);
  return Buffer{.data = target, .size = size};
}

void
Reservation::protect(ProtectionFlags protection) {
  PF_REQUIRE(!is_null(), "Reservation: protect on a null reservation");
  detail::set_protection(m_buffer.data, span_size_(), protection);
}

void
Reservation::protect(size_type offset, size_type size, ProtectionFlags protection) {
  validate_subrange_(offset, size);
  detail::set_protection(m_buffer.data + offset, size, protection);
}

void
Reservation::decommit() {
  PF_REQUIRE(!is_null(), "Reservation: decommit on a null reservation");
  detail::decommit_range(m_buffer.data, span_size_());
}

void
Reservation::decommit(size_type offset, size_type size) {
  validate_subrange_(offset, size);
  detail::decommit_range(m_buffer.data + offset, size);
}

void
Reservation::release() PF_NOEXCEPT {
  if (!m_mapping.is_null()) {
#if defined(_WIN32)
    (void) ::VirtualFree(m_mapping.data, 0, MEM_RELEASE);
#else
    (void) ::munmap(m_mapping.data, m_mapping.size);
#endif
  }
  m_mapping = Buffer::null();
  m_buffer = Buffer::null();
  m_page_size = 0;
  m_alignment = 0;
}

} // namespace pf::alloc
