module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:buffer;

import :errors;
import :meta;
import :pointers;
import :utils.fmt;

export namespace pf {

/**
 *@brief A non-owning view of a buffer (raw memory) intended as storage space
 *       to size elements of type T. Intended to be constructed from BufferSpan
 *       raw, as this class is an intermediary class simpy for type safety rather than
 *       passing in raw buffers.
 *
 */
template <typename T>
struct PF_GSL_POINTER ObjectStorage {
public:
  using size_type = std::size_t;
  // no derefencing (atleast automatically)
  using pointer = void*;

  pointer data{nullptr};
  size_type size{0};

  [[nodiscard]] constexpr T&
  operator[](size_type idx) PF_NOEXCEPT PF_LIFETIMEBOUND {
    PF_REQUIRE_ASSUME(idx < size);
    return *std::launder(pointer_cast<T*>(data) + idx);
  }

  [[nodiscard]] PF_PURE_FUNC constexpr const T&
  operator[](size_type idx) const PF_NOEXCEPT PF_LIFETIMEBOUND {
    PF_REQUIRE_ASSUME(idx < size);
    return *std::launder(pointer_cast<T*>(data) + idx);
  }
};

template <typename TVal>
  requires std::same_as<TVal, std::byte> || std::same_as<TVal, const std::byte>
struct PF_GSL_POINTER BasicBuffer {
  using value_type = TVal;
  using pointer = TVal*;
  using char_t =
      std::conditional_t<std::same_as<value_type, std::byte>, char, const char>;
  using size_type = std::size_t;
  pointer data{nullptr};
  size_type size{0};

  static constexpr BasicBuffer
  null() {
    return BasicBuffer{.data = nullptr, .size = 0};
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return data == nullptr;
  }

  static constexpr BasicBuffer
  from(pointer ptr PF_LIFETIMEBOUND, size_type sze) PF_NOEXCEPT {
    return BasicBuffer{.data = ptr, .size = sze};
  }

  static constexpr BasicBuffer
  from(std::span<TVal> buf PF_LIFETIMEBOUND) PF_NOEXCEPT {
    return BasicBuffer{.data = buf.data(), .size = buf.size()};
  }

  static constexpr BasicBuffer
  from(std::span<char_t> buf PF_LIFETIMEBOUND) PF_NOEXCEPT {
    return BasicBuffer{.data = pointer_cast<pointer>(buf.data()), .size = buf.size()};
  }

  template <typename T>
    requires std::is_object_v<T> && (std::is_const_v<value_type> || !std::is_const_v<T>)
  static constexpr BasicBuffer
  from_type(T* ptr PF_LIFETIMEBOUND, size_type count = 1) PF_NOEXCEPT {
    return BasicBuffer{.data = pointer_cast<pointer>(ptr), .size = count * sizeof(T)};
  }

  template <typename T, std::size_t Extent>
    requires std::is_object_v<T> && (std::is_const_v<value_type> || !std::is_const_v<T>)
  static constexpr BasicBuffer
  from_type(std::span<T, Extent> values PF_LIFETIMEBOUND) PF_NOEXCEPT {
    return from_type(values.data(), values.size());
  }

  template <typename T, std::size_t Extent>
    requires std::is_object_v<T> && (std::is_const_v<value_type> || !std::is_const_v<T>)
  static constexpr BasicBuffer
  from_type(std::span<T, Extent> values PF_LIFETIMEBOUND, size_type count) PF_NOEXCEPT {
    return from_type(values.data(), count);
  }

  template <typename Other>
    requires std::convertible_to<value_type*, Other*>
  // the implicit conversion to a read-only BasicBuffer view is the point of
  // this operator, mirroring span<T> -> span<const T>
  constexpr
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  operator BasicBuffer<Other>() const noexcept PF_LIFETIMEBOUND {
    return BasicBuffer<Other>{.data = data, .size = size};
  }

  struct Error : public Exception {
  public:
    template <std::size_t BufLen>
    constexpr explicit Error(const FmtResult<BufLen>& str) PF_NOEXCEPT
      : Exception(str.to_str_view()) {}
  };

  struct AlignmentError : Error {
  public:
    static constexpr std::string_view what_fmt =
        "Object store creation alignment error, required: {}, got ptr: {}";

  private:
    static constexpr size_type char_count_for64_bit_int = 32;
    static constexpr size_type fmt_buf_size =
        what_fmt.size() + 2 * char_count_for64_bit_int;

  public:
    size_type required_alignment{0};
    std::uintptr_t ptr_val{0};

    constexpr AlignmentError(size_type alignment, std::uintptr_t ptr) PF_NOEXCEPT
      : Error(fmt<fmt_buf_size>(what_fmt, alignment, ptr)),
        required_alignment(alignment),
        ptr_val(ptr) {}
  };

  struct SizeError : Error {
  public:
    static constexpr std::string_view what_fmt =
        "Object store creation size error {} bytes supplied for {} objects of size {}";

  private:
    static constexpr size_type char_count_for64_bit_int = 32;
    static constexpr size_type fmt_buf_size =
        what_fmt.size() + 3 * char_count_for64_bit_int;

  public:
    size_type buffer_size{0};
    size_type num_objects{0};
    size_type object_size{0};

    constexpr SizeError(size_type buf_size,
                        size_type num_objs,
                        size_type obj_size) PF_NOEXCEPT
      : Error(fmt<fmt_buf_size>(what_fmt, buf_size, num_objs, obj_size)),
        buffer_size(buf_size),
        num_objects(num_objs),
        object_size(obj_size) {}
  };

  template <PointerLike_c PtrT>
  [[nodiscard]] constexpr pointer
  to_ptr_t(PtrT ptr) PF_NOEXCEPT {
    return pointer_cast<pointer>(ptr);
  }

  template <
      typename T,
      typename AlignmentErrPolicy = ErrPolicyThrows<ObjectStorage<T>, AlignmentError>,
      typename SizeErrPolicy = ErrPolicyThrows<ObjectStorage<T>, SizeError>>
    requires ErrPolicy_c<AlignmentErrPolicy, ObjectStorage<T>> &&
             ErrPolicy_c<SizeErrPolicy, ObjectStorage<T>> &&
             std::is_same_v<typename AlignmentErrPolicy::return_type,
                            typename SizeErrPolicy::return_type> &&
             requires(size_type required_alignment,
                      std::uintptr_t ptr_val,
                      size_type buf_size,
                      size_type obj_num,
                      size_type obj_size) {
               {
                 AlignmentErrPolicy::fail(required_alignment, ptr_val)
               } -> std::same_as<typename AlignmentErrPolicy::return_type>;
               {
                 SizeErrPolicy::fail(buf_size, obj_num, obj_size)
               } -> std::same_as<typename SizeErrPolicy::return_type>;
             }
  [[nodiscard]] constexpr AlignmentErrPolicy::return_type
  as_objects(size_type num_objs)
      PF_NOEXCEPT_COND((AlignmentErrPolicy::is_noexcept &&
                        !AlignmentErrPolicy::enabled) &&
                       (SizeErrPolicy::is_noexcept && !SizeErrPolicy::enabled)) {

    PF_CHECK_ERR_POLICY(AlignmentErrPolicy,
                        !is_aligned<T>(data),
                        alignof(T),
                        pointer_cast<std::uintptr_t>(data));

    // checked in object units so that an object count whose byte size would
    // overflow size_type is rejected instead of wrapping around
    PF_CHECK_ERR_POLICY(
        SizeErrPolicy, num_objs > size / sizeof(T), size, num_objs, sizeof(T));

    return AlignmentErrPolicy::success(
        {.data = pointer_cast<void*>(data), .size = num_objs});
  }

  template <typename T>
  [[nodiscard]] constexpr ObjectStorage<T>
  as_objects_unchecked(size_type num_objs) PF_NOEXCEPT PF_LIFETIMEBOUND {
    static constexpr std::string_view alignment_issue = "Alignemnt issue";
    static constexpr std::string_view size_issue = "Incorrect size";
    return as_objects<T,
                      ErrPolicyNothing<ObjectStorage<T>, alignment_issue>,
                      ErrPolicyNothing<ObjectStorage<T>, size_issue>>(num_objs);
  }

  template <typename T>
  [[nodiscard]] constexpr std::optional<ObjectStorage<T>>
  try_as_objects(size_type num_objs) PF_NOEXCEPT {
    return as_objects<T,
                      ErrPolicyOptional<ObjectStorage<T>>,
                      ErrPolicyOptional<ObjectStorage<T>>>(num_objs);
  }
};

using Buffer = BasicBuffer<std::byte>;           // NOLINT
using BufferView = BasicBuffer<const std::byte>; // NOLINT

/**
 *@brief Size and alignment requirements for a caller-provided byte buffer
 *
 * alignment must be a power of two.
 */
struct BufferSpec {
  std::size_t size{0};
  std::size_t alignment{1};

  [[nodiscard]] constexpr bool
  is_satisfied_by(const Buffer& buffer) const {
    PF_REQUIRE(alignment != 0 && std::has_single_bit(alignment));
    return !buffer.is_null() &&
           pointer_cast<std::uintptr_t>(buffer.data) % alignment == 0 &&
           buffer.size >= size;
  }
};

/**
 *@brief Copies memory from a source buffer to a destination buffer
 *        (host-to-host, non-overlapping).
 *
 *        Behaves like std::memcpy: the source and destination regions
 *        must not overlap. The destination buffer must be at least as
 *        large as the source buffer.
 *
 *@param dst Destination buffer
 *@param src Source buffer
 *@return The destination buffer, for convenient chaining
 */
constexpr Buffer
memcpy_host(const Buffer& dst PF_LIFETIMEBOUND, const BufferView& src) PF_NOEXCEPT {
  PF_REQUIRE(dst.data != nullptr, "memcpy_host: destination buffer is null");
  PF_REQUIRE(src.data != nullptr, "memcpy_host: source buffer is null");
  PF_REQUIRE(dst.size >= src.size,
             "memcpy_host: destination buffer is smaller than source buffer");

  if (std::is_constant_evaluated()) {
    for (std::size_t i = 0; i < src.size; i++) {
      dst.data[i] = src.data[i];
    }
  } else {
    PF_REQUIRE(dst.data == std::memcpy(dst.data, src.data, src.size));
  }
  return dst;
}

}
