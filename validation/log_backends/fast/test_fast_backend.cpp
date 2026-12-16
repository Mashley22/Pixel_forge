#include <cstdint>
#include <new>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;
import PixelForge.logging;
import PixelForge.logging.backends.fast;

using namespace pf::log::fast_backend;

namespace {

PF_TEST_CASE("Payload", "[log][backends][fast]") {
  Payload payload;
  payload.is_last = false;
  payload.size = 0;

  constexpr decltype(payload.size) some_stupid_number = 1'000;
  for (decltype(payload.size) i = 0; i < some_stupid_number; i++) {
    payload.size = i;
    const auto data = payload.data();
    auto ptr = pf::pointer_cast<void*>(data.data() + data.size());
    std::size_t some_stupid_size = some_stupid_number;
    REQUIRE(data.data() == pf::pointer_cast<char*>(&payload + 1));
    REQUIRE(data.size() == i);
    REQUIRE(payload.end() == data.data() + data.size());
    REQUIRE(payload.next() ==
            pf::pointer_cast<Payload*>(
                std::align(alignof(Payload), sizeof(Payload), ptr, some_stupid_size)));
  }
}

PF_TEST_CASE("Block", "[log][backends][fast]") {
  std::array<char, block_size> buffer;
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));
  block.next() = &block;

  REQUIRE(block.next() == &block);
  REQUIRE(block.max_remaining_payload_capacity() <= block_size - sizeof(Header));
  REQUIRE(block.first()->size == 0);
  REQUIRE(block.first()->is_last);

  constexpr decltype(Payload::Header::size) some_stupid_number = 10;
  std::string str = "a";
  for (decltype(Payload::Header::size) i = 0; i < some_stupid_number; i++) {
    pf::log::Record record;
    record.msg = str;
    REQUIRE(block.add_record(record) == str.size());
    str += 'a';
  }

  const Payload* payload = block.first();
  for (decltype(Payload::Header::size) i = 0; i < some_stupid_number; i++) {
    REQUIRE(payload->size == i + 1);
    REQUIRE(payload->is_last == (i == some_stupid_number - 1));
    payload = payload->next_loc();
  }
}

PF_TEST_CASE("Block record sized to remaining capacity", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  // note: capture add_record results before asserting, REQUIRE with a
  // constexpr-callable left side evaluates its expression twice
  pf::log::Record record;
  record.msg = "x";
  const std::size_t first = block.add_record(record);
  REQUIRE(first == 1);

  // the reported capacity must charge the second payload's header and its
  // alignment padding, a record sized to it fits exactly
  const std::size_t remaining = block.max_remaining_payload_capacity();
  REQUIRE(remaining >= 64);
  const std::string second_msg(remaining, 'y');
  record.msg = second_msg;
  const std::size_t second = block.add_record(record);
  REQUIRE(second == remaining);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  record.msg = "z";
  const std::size_t third = block.add_record(record);
  REQUIRE(third == 0);

  const Payload* payload = block.first();
  REQUIRE(payload->size == 1);
  REQUIRE(!payload->is_last);
  payload = payload->next();
  REQUIRE(payload->size == remaining);
  REQUIRE(payload->is_last);
  REQUIRE(payload->end() == buffer.data() + block_size);
}

PF_TEST_CASE("Block fills without overflowing", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  pf::log::Record record;
  const std::string one_byte{"a"};
  record.msg = one_byte;

  // one-byte records are rejected only when no room is left at all
  std::size_t recorded = 0;
  while (block.add_record(record) == 1) {
    ++recorded;
  }
  REQUIRE(recorded > 0);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  const Payload* payload = block.first();
  for (std::size_t i = 0; i < recorded; ++i) {
    REQUIRE(payload->size == 1);
    REQUIRE(payload->end() <= buffer.data() + block_size);
    REQUIRE(payload->is_last == (i == recorded - 1));
    payload = payload->next_loc();
  }
}

PF_TEST_CASE("Block rejects a record that cannot fit", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  pf::log::Record record;
  const std::string one_byte{"a"};
  record.msg = one_byte;

  while (block.max_remaining_payload_capacity() >= 64) {
    const std::size_t recorded = block.add_record(record);
    REQUIRE(recorded == 1);
  }
  const std::size_t remaining = block.max_remaining_payload_capacity();
  REQUIRE(remaining < 64);

  // a message that no longer fits is rejected rather than truncated into a
  // tiny fragment, and the block is left unchanged
  const std::string too_big(remaining + 1, 'b');
  record.msg = too_big;
  const std::size_t rejected = block.add_record(record);
  REQUIRE(rejected == 0);
  REQUIRE(block.max_remaining_payload_capacity() == remaining);
}

PF_TEST_CASE("Block truncates an oversized record", "[log][backends][fast]") {
  alignas(Block) std::array<char, block_size> buffer{};
  std::memset(buffer.data(), 0, buffer.size());
  Block& block = *std::construct_at(pf::pointer_cast<Block*>(buffer.data()));

  const std::size_t capacity = block.max_remaining_payload_capacity();
  REQUIRE(capacity >= 64);
  const std::string oversized(2 * block_size, 'c');
  pf::log::Record record;
  record.msg = oversized;
  const std::size_t truncated = block.add_record(record);
  REQUIRE(truncated == capacity);
  REQUIRE(block.max_remaining_payload_capacity() == 0);

  record.msg = "d";
  const std::size_t rejected = block.add_record(record);
  REQUIRE(rejected == 0);
  REQUIRE(block.first()->size == capacity);
  REQUIRE(block.first()->is_last);
}

// these serve a collector instance's caller-provided storage
std::byte*
collector_storage_alloc(std::size_t size, std::size_t /*alignment*/) {
  return pf::pointer_cast<std::byte*>(::operator new(size));
}

void
collector_storage_dealloc(const pf::Buffer& buf) {
  ::operator delete(pf::pointer_cast<void*>(buf.data));
}

std::byte*
collector_null_alloc(std::size_t /*size*/, std::size_t /*alignment*/) {
  return nullptr;
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
bool collector_misaligned_dealloc_called = false;

// deliberately misaligned: one byte past a valid aligned allocation, the
// dealloc counterpart steps back to the base so the allocation is freed
// correctly rather than leaked
std::byte*
collector_misaligned_alloc(std::size_t size, std::size_t /*alignment*/) {
  return pf::pointer_cast<std::byte*>(::operator new(size + 1)) + 1;
}

void
collector_misaligned_dealloc(const pf::Buffer& buf) {
  collector_misaligned_dealloc_called = true;
  ::operator delete(pf::pointer_cast<void*>(buf.data - 1));
}
#endif

using pf::Buffer;
using pf::RequireFail;

PF_TEST_CASE("Logger allocator", "[log][backends][fast]") {
  Collector collector{collector_storage_alloc, collector_storage_dealloc};

  constexpr std::size_t block_count = 4;
  alignas(Payload) std::array<std::byte, block_count * block_size> storage{};
  const Buffer pool_storage{.data = storage.data(), .size = storage.size()};

  Logger::CreateParams params{.storage = pool_storage, .block_count = block_count};
  Logger logger{params, collector};
  Logger::Allocator& alloc = logger.allocator();

  const auto in_pool = [&pool_storage](const Buffer& block) {
    const std::uintptr_t first = pf::pointer_cast<std::uintptr_t>(pool_storage.data);
    const std::uintptr_t last = first + pool_storage.size;
    const std::uintptr_t at = pf::pointer_cast<std::uintptr_t>(block.data);
    return at >= first && at < last;
  };

  std::array<Buffer, block_count> pool_blocks{};
  for (Buffer& block : pool_blocks) {
    block = alloc.allocate();
    REQUIRE(!block.is_null());
    REQUIRE(in_pool(block));
    REQUIRE(block.size == block_size);
  }

  Block& served = *std::construct_at(pf::pointer_cast<Block*>(pool_blocks[0].data));
  pf::log::Record record;
  record.msg = "logger block";
  REQUIRE(served.add_record(record) == record.msg.size());

  const Buffer fallback = alloc.allocate();
  REQUIRE(!fallback.is_null());
  REQUIRE(!in_pool(fallback));

  for (const Buffer& block : pool_blocks) {
    alloc.deallocate(block);
  }
  alloc.deallocate(fallback);

  for (Buffer& recycled : pool_blocks) {
    recycled = alloc.allocate();
    REQUIRE(in_pool(recycled));
  }

  const Buffer served_again = alloc.allocate();
  REQUIRE(!in_pool(served_again));
  REQUIRE(served_again.data == fallback.data);

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(Buffer::null()));

  // an interior pointer into the local pool is rejected rather than
  // pushed onto a free list, and the pool still serves the block
  const Buffer interior{.data = pool_blocks[0].data + alignof(Payload),
                        .size = block_size};
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(interior));
  alloc.deallocate(pool_blocks[0]);
  const Buffer recycled_block = alloc.allocate();
  REQUIRE(recycled_block.data == pool_blocks[0].data);
  REQUIRE(recycled_block.size == block_size);

  // a local block with the wrong size is rejected but the block itself
  // is unaffected and still returns cleanly afterwards
  const Buffer wrong_size{.data = pool_blocks[1].data, .size = block_size - 1};
  REQUIRE_PF_REQUIRE_FAIL(alloc.deallocate(wrong_size));
  alloc.deallocate(pool_blocks[1]);

  Logger::CreateParams null_params{.storage = Buffer::null(), .block_count = 2};
  REQUIRE_PF_REQUIRE_FAIL(([&] { Logger rejected{null_params, collector}; }()));
#endif
}

PF_TEST_CASE("Collector can be constructed again after destruction",
             "[log][backends][fast]") {
  // regression (B1): the collector state used to be process-wide and was
  // never cleared on destruction, so a second Collector could not be
  // constructed in the same process
  for (std::size_t attempt = 0; attempt < 2; ++attempt) {
    Collector collector{collector_storage_alloc, collector_storage_dealloc};

    alignas(Payload) std::array<std::byte, block_size> storage{};
    const Buffer pool_storage{.data = storage.data(), .size = storage.size()};
    Logger::CreateParams params{.storage = pool_storage, .block_count = 1};
    Logger logger{params, collector};
    Logger::Allocator& alloc = logger.allocator();

    const Buffer own = alloc.allocate();
    REQUIRE(!own.is_null());
    REQUIRE(own.data == storage.data());

    // the logger's own pool holds one block, the next allocation falls
    // back to this collector's shared pool
    const Buffer fallback = alloc.allocate();
    REQUIRE(!fallback.is_null());
    REQUIRE(fallback.data != own.data);
    REQUIRE(fallback.size == block_size);

    alloc.deallocate(own);
    alloc.deallocate(fallback);
  }
}

PF_TEST_CASE("Collector rejects a null allocation", "[log][backends][fast]") {
  // regression (M6): a null return used to hit a bare `throw;` outside a
  // catch block (undefined behaviour / terminate), it now surfaces as
  // CollectorError and leaves no poisoned state behind
  REQUIRE_THROWS_AS(
      ([&] { Collector rejected{collector_null_alloc, collector_storage_dealloc}; }()),
      CollectorError);

  // a subsequent construction with a working allocator succeeds and serves
  // blocks
  Collector collector{collector_storage_alloc, collector_storage_dealloc};
  const Buffer block = collector.allocate();
  REQUIRE(!block.is_null());
  REQUIRE(block.size == block_size);
  collector.deallocate(block);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
PF_TEST_CASE("Collector rejects a misaligned allocation", "[log][backends][fast]") {
  // guarded like the other negative tests: on terminate policies the
  // require failure ends the process, so this expectation only holds
  // where require failures throw
  collector_misaligned_dealloc_called = false;
  REQUIRE_PF_REQUIRE_FAIL(([&] {
    Collector rejected{collector_misaligned_alloc, collector_misaligned_dealloc};
  }()));
  REQUIRE(collector_misaligned_dealloc_called);

  // the misaligned buffer was freed via the dealloc counterpart and no
  // state is poisoned: a working collector can still be constructed
  Collector collector{collector_storage_alloc, collector_storage_dealloc};
  const Buffer block = collector.allocate();
  REQUIRE(!block.is_null());
  collector.deallocate(block);
}

PF_TEST_CASE("Collector rejects null alloc or dealloc funcs", "[log][backends][fast]") {
  REQUIRE_PF_REQUIRE_FAIL(
      ([&] { Collector rejected{nullptr, collector_storage_dealloc}; }()));
  REQUIRE_PF_REQUIRE_FAIL(
      ([&] { Collector rejected{collector_storage_alloc, nullptr}; }()));
}
#endif

}
