module;

#include <concepts>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:storage_buffer;

import PixelForge.core;
import :command;
import :device;
import :instance;
import :memory;
import :sync;

export namespace pf::gpu {

/**
 *@brief Non-owning view of a region of a Buffer
 *
 * The referenced Buffer must outlive this view.
 */
class StorageBuffer {
public:
  constexpr StorageBuffer() PF_NOEXCEPT = default;

  explicit constexpr StorageBuffer(PF_LIFETIMEBOUND const Buffer* buffer,
                                   std::uint64_t size_bytes = VK_WHOLE_SIZE,
                                   std::uint64_t offset_bytes = 0) PF_NOEXCEPT
    : m_buffer(buffer),
      m_size_bytes(size_bytes),
      m_offset_bytes(offset_bytes) {}

  [[nodiscard]] constexpr const Buffer*
  buffer() const PF_NOEXCEPT {
    return m_buffer;
  }

  [[nodiscard]] constexpr std::uint64_t
  size_bytes() const PF_NOEXCEPT {
    return m_size_bytes;
  }

  [[nodiscard]] constexpr std::uint64_t
  offset_bytes() const PF_NOEXCEPT {
    return m_offset_bytes;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_buffer == nullptr;
  }

  /**
   *@brief Concrete byte size of the viewed region, resolving VK_WHOLE_SIZE
   *
   *@pre the view and its buffer are not null, @p offset_bytes is less than
   * the buffer's size, and an explicit size is positive and fits with
   * @p offset_bytes in the buffer
   */
  [[nodiscard]] std::uint64_t
  region_size_bytes() const {
    PF_REQUIRE(!is_null(), "storage buffer handle is null");
    PF_REQUIRE(!m_buffer->is_null(), "buffer handle is null");
    PF_REQUIRE(m_offset_bytes < m_buffer->size_bytes(),
               "storage buffer offset is out of range");
    const std::uint64_t available = m_buffer->size_bytes() - m_offset_bytes;
    if (m_size_bytes == VK_WHOLE_SIZE) {
      return available;
    }
    PF_REQUIRE(m_size_bytes > 0 && m_size_bytes <= available,
               "storage buffer size is out of range");
    return m_size_bytes;
  }

private:
  const Buffer* m_buffer{nullptr};
  std::uint64_t m_size_bytes{0};
  std::uint64_t m_offset_bytes{0};
};

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] constexpr StorageBuffer
as_storage_buffer(const Buffer& buffer) PF_NOEXCEPT {
  return StorageBuffer{&buffer};
}

[[nodiscard]] constexpr StorageBuffer
as_storage_buffer(const StorageBuffer& storage) PF_NOEXCEPT {
  return storage;
}

} // namespace pf::gpu

export namespace pf::gpu {

/**
 *@brief Record and submit a one-shot copy from @p source into @p destination
 *
 * Signals @p signal when the copy completes and returns the issued value
 * without waiting for it. Copies @p size_bytes from each view's offset.
 *
 *@pre @p dispatcher is not null and no command buffer in it is pending
 * execution, @p signal is not null, both views and their buffers are not null
 * and bound, their regions lie within their buffers, @p source's buffer was
 * created with TransferSrc usage, @p destination's buffer was created with
 * TransferDst usage, both view offsets are multiples of 4, and @p size_bytes
 * is a positive multiple of 4 that fits within both views
 *@param dispatcher command dispatcher to record and submit the copy with
 *@param signal timeline semaphore the copy signals on completion
 *@param source buffer region to read from
 *@param destination buffer region to write into
 *@param size_bytes number of bytes to copy from each view's offset
 *@return value @p signal reaches when the copy completes
 */
[[nodiscard]] TimelineSemaphore::ticket_t
copy_buffer(CommandDispatcher<1>& dispatcher,
            const TimelineSemaphore& signal,
            const StorageBuffer& source,
            const StorageBuffer& destination,
            std::uint64_t size_bytes);

/**
 *@brief Copy between Buffer or StorageBuffer arguments, viewing whole buffers
 * where a Buffer is passed
 */
template <typename Source, typename Destination>
  requires(std::same_as<std::remove_cvref_t<Source>, Buffer> ||
           std::same_as<std::remove_cvref_t<Source>, StorageBuffer>) &&
          (std::same_as<std::remove_cvref_t<Destination>, Buffer> ||
           std::same_as<std::remove_cvref_t<Destination>, StorageBuffer>)
[[nodiscard]] TimelineSemaphore::ticket_t
copy_buffer(CommandDispatcher<1>& dispatcher,
            const TimelineSemaphore& signal,
            const Source& source,
            const Destination& destination,
            std::uint64_t size_bytes) {
  return copy_buffer(dispatcher,
                     signal,
                     as_storage_buffer(source),
                     as_storage_buffer(destination),
                     size_bytes);
}

/**
 *@brief Copy @p bytes into a device buffer region through @p staging
 *
 * Writes @p bytes into the staging view's mapping, then submits one
 * one-shot command buffer from @p dispatcher that copies the staging view
 * into @p destination, signaling @p signal at a value issued from it when
 * the copy completes and waiting for that value before returning. Only this
 * submission is waited on, not everything else the queue is running, and
 * the caller may reuse or unmap @p staging's buffer as soon as the call
 * returns. The caller owns @p staging's buffer and its backing memory and
 * may reuse them across calls. Flush covers the whole staging buffer; sibling
 * views on non-coherent staging memory require external synchronization.
 *
 *@pre @p dispatcher is not null and no command buffer in it is pending
 * execution, @p signal is not null, @p staging and @p destination are valid
 * views whose regions and buffers are not null and bound, @p staging's buffer
 * is host mapped and was created with TransferSrc usage, @p destination's
 * buffer was created with TransferDst usage, and @p bytes.size(), both view
 * offsets, and @p staging.offset_bytes() + @p bytes.size() are multiples of 4
 * with @p bytes fitting within both views
 *@param dispatcher command dispatcher to record and submit the staging copy
 * with
 *@param signal timeline semaphore the copy signals on completion
 *@param staging caller-owned, host-mapped staging view to write @p bytes into
 *@param destination device buffer region to write into
 *@param bytes payload to copy into @p destination
 *@return value @p signal reached when the copy completed; it is already
 *         reached when the call returns, and waiting on it again is
 *         immediate
 */
[[nodiscard]] TimelineSemaphore::ticket_t
upload(CommandDispatcher<1>& dispatcher,
       const TimelineSemaphore& signal,
       const StorageBuffer& staging,
       const StorageBuffer& destination,
       pf::BufferView bytes);

/**
 *@brief Upload with Buffer or StorageBuffer arguments, viewing whole buffers
 * where a Buffer is passed
 */
template <typename Staging, typename Destination>
  requires(std::same_as<std::remove_cvref_t<Staging>, Buffer> ||
           std::same_as<std::remove_cvref_t<Staging>, StorageBuffer>) &&
          (std::same_as<std::remove_cvref_t<Destination>, Buffer> ||
           std::same_as<std::remove_cvref_t<Destination>, StorageBuffer>)
[[nodiscard]] TimelineSemaphore::ticket_t
upload(CommandDispatcher<1>& dispatcher,
       const TimelineSemaphore& signal,
       const Staging& staging,
       const Destination& destination,
       pf::BufferView bytes) {
  return upload(dispatcher,
                signal,
                as_storage_buffer(staging),
                as_storage_buffer(destination),
                bytes);
}

/**
 *@brief Copy bytes out of a device buffer region through @p staging
 *
 * Submits one one-shot command buffer from @p dispatcher that copies
 * @p source into the staging view, signaling @p signal at a value issued
 * from it when the copy completes and waiting for that value before copying
 * @p out.size() of the staging view's mapping into @p out. Only this
 * submission is waited on, not everything else the queue is running, and
 * the caller may reuse or unmap @p staging's buffer as soon as the call
 * returns. The caller owns @p staging's buffer and its backing memory and
 * may reuse them across calls. Invalidate covers the whole staging buffer;
 * sibling views on non-coherent staging memory require external
 * synchronization.
 *
 *@pre @p dispatcher is not null and no command buffer in it is pending
 * execution, @p signal is not null, @p staging and @p source are valid views
 * whose regions and buffers are not null and bound, @p staging's buffer is
 * host mapped and was created with TransferDst usage, @p source's buffer was
 * created with TransferSrc usage, and @p out.size(), both view offsets, and
 * @p staging.offset_bytes() + @p out.size() are multiples of 4 with @p out
 * fitting within both views
 *@param dispatcher command dispatcher to record and submit the staging copy
 * with
 *@param signal timeline semaphore the copy signals on completion
 *@param staging caller-owned, host-mapped staging view to read @p out from
 *@param source device buffer region to read from
 *@param out storage filled with the buffer's bytes
 *@return value @p signal reached when the copy completed; it is already
 *         reached when the call returns, and waiting on it again is
 *         immediate
 */
[[nodiscard]] std::uint64_t
download(CommandDispatcher<1>& dispatcher,
         const TimelineSemaphore& signal,
         const StorageBuffer& staging,
         const StorageBuffer& source,
         pf::Buffer out);

/**
 *@brief Download with Buffer or StorageBuffer arguments, viewing whole buffers
 * where a Buffer is passed
 */
template <typename Staging, typename Source>
  requires(std::same_as<std::remove_cvref_t<Staging>, Buffer> ||
           std::same_as<std::remove_cvref_t<Staging>, StorageBuffer>) &&
          (std::same_as<std::remove_cvref_t<Source>, Buffer> ||
           std::same_as<std::remove_cvref_t<Source>, StorageBuffer>)
[[nodiscard]] std::uint64_t
download(CommandDispatcher<1>& dispatcher,
         const TimelineSemaphore& signal,
         const Staging& staging,
         const Source& source,
         pf::Buffer out) {
  return download(
      dispatcher, signal, as_storage_buffer(staging), as_storage_buffer(source), out);
}

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] TimelineSemaphore::ticket_t
copy_buffer(CommandDispatcher<1>& dispatcher,
            const TimelineSemaphore& signal,
            const StorageBuffer& source,
            const StorageBuffer& destination,
            std::uint64_t size_bytes) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");

  const std::uint64_t source_size = source.region_size_bytes();
  const std::uint64_t destination_size = destination.region_size_bytes();
  const Buffer& src = *source.buffer();
  const Buffer& dst = *destination.buffer();
  PF_REQUIRE(src.is_bound(), "source buffer is not bound to memory");
  PF_REQUIRE(dst.is_bound(), "destination buffer is not bound to memory");
  PF_REQUIRE((src.usage() & BufferUsageFlagBits::TransferSrc).val() != 0,
             "source buffer is not created with transfer source usage");
  PF_REQUIRE((dst.usage() & BufferUsageFlagBits::TransferDst).val() != 0,
             "destination buffer is not created with transfer destination usage");
  PF_REQUIRE(size_bytes > 0, "copy size is zero");
  PF_REQUIRE(size_bytes <= source_size && size_bytes <= destination_size,
             "copy size exceeds a storage buffer region");
  PF_REQUIRE(source.offset_bytes() % 4 == 0 && destination.offset_bytes() % 4 == 0 &&
                 size_bytes % 4 == 0,
             "copy offsets and size must be multiples of 4");

  dispatcher.reset();
  dispatcher.record([&](CommandDispatcher<1>& self) {
    VkCommandBuffer command = self.command_buffers()[0];
    const VkBufferCopy region{
        source.offset_bytes(), destination.offset_bytes(), size_bytes};
    vkCmdCopyBuffer(command, src.native_buffer(), dst.native_buffer(), 1, &region);
  });

  const auto tickets =
      dispatcher.submit(std::span<const TimelineSemaphore, 1>{&signal, 1});

  return tickets[0];
}

[[nodiscard]] TimelineSemaphore::ticket_t
upload(CommandDispatcher<1>& dispatcher,
       const TimelineSemaphore& signal,
       const StorageBuffer& staging,
       const StorageBuffer& destination,
       pf::BufferView bytes) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(bytes.size != 0, "upload payload is empty");

  const std::uint64_t staging_size = staging.region_size_bytes();
  const std::uint64_t destination_size = destination.region_size_bytes();
  const Buffer& staging_buffer = *staging.buffer();
  const Buffer& destination_buffer = *destination.buffer();
  PF_REQUIRE(staging_buffer.is_bound(), "staging buffer is not bound to memory");
  PF_REQUIRE(staging_buffer.is_host_mapped(), "staging buffer is not host mapped");
  PF_REQUIRE((staging_buffer.usage() & BufferUsageFlagBits::TransferSrc).val() != 0,
             "staging buffer is not created with transfer source usage");
  PF_REQUIRE(destination_buffer.is_bound(), "destination buffer is not bound to memory");
  PF_REQUIRE((destination_buffer.usage() & BufferUsageFlagBits::TransferDst).val() != 0,
             "destination buffer is not created with transfer destination usage");
  PF_REQUIRE(static_cast<std::uint64_t>(bytes.size) <= staging_size &&
                 static_cast<std::uint64_t>(bytes.size) <= destination_size,
             "upload payload is larger than a storage buffer region");

  std::memcpy(staging_buffer.host_mapping().data + staging.offset_bytes(),
              bytes.data,
              bytes.size);
  staging_buffer.flush();

  const TimelineSemaphore::ticket_t signal_value =
      copy_buffer(dispatcher, signal, staging, destination, bytes.size);

  signal.wait(signal_value);

  return signal_value;
}

[[nodiscard]] std::uint64_t
download(CommandDispatcher<1>& dispatcher,
         const TimelineSemaphore& signal,
         const StorageBuffer& staging,
         const StorageBuffer& source,
         pf::Buffer out) {
  PF_REQUIRE(!dispatcher.is_null(), "command dispatcher is null");
  PF_REQUIRE(!signal.is_null(), "timeline semaphore handle is null");
  PF_REQUIRE(out.size != 0, "download storage is empty");

  const std::uint64_t staging_size = staging.region_size_bytes();
  const std::uint64_t source_size = source.region_size_bytes();
  const Buffer& staging_buffer = *staging.buffer();
  const Buffer& source_buffer = *source.buffer();
  PF_REQUIRE(staging_buffer.is_bound(), "staging buffer is not bound to memory");
  PF_REQUIRE(staging_buffer.is_host_mapped(), "staging buffer is not host mapped");
  PF_REQUIRE((staging_buffer.usage() & BufferUsageFlagBits::TransferDst).val() != 0,
             "staging buffer is not created with transfer destination usage");
  PF_REQUIRE(source_buffer.is_bound(), "source buffer is not bound to memory");
  PF_REQUIRE((source_buffer.usage() & BufferUsageFlagBits::TransferSrc).val() != 0,
             "source buffer is not created with transfer source usage");
  PF_REQUIRE(out.size <= staging_size && out.size <= source_size,
             "download storage is larger than a storage buffer region");

  const TimelineSemaphore::ticket_t signal_value =
      copy_buffer(dispatcher, signal, source, staging, out.size);

  signal.wait(signal_value);

  staging_buffer.invalidate();
  std::memcpy(
      out.data, staging_buffer.host_mapping().data + staging.offset_bytes(), out.size);
  return signal_value;
}

} // namespace pf::gpu
