module;

#include <atomic>
#include <concepts>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include <PixelForge/containers/macros.hpp>
#include <PixelForge/core/macros.hpp>
export module PixelForge.containers:concurrentLLQueue;
import :utils.traits;

import PixelForge.core;

#define TRAITS                                          \
  struct Traits {                                       \
    using value_type = T;                               \
    using size_type = std::size_t;                      \
    using difference_type = std::ptrdiff_t;             \
    using reference = value_type&;                      \
    using const_reference = const value_type&;          \
    using pointer = T*;                                 \
    using const_pointer = const T*;                     \
    using storage_type = Node;                          \
                                                        \
    static constexpr bool is_nothrow_copy_construct_v = \
        std::is_nothrow_copy_constructible_v<T>;        \
    static constexpr bool is_nothrow_move_construct_v = \
        std::is_nothrow_move_constructible_v<T>;        \
    template <typename... V_args>                       \
    static constexpr bool is_nothrow_construct_v =      \
        std::is_nothrow_constructible_v<T, V_args...>;  \
  }

namespace pf {

namespace detail {

template <typename T>
class PF_GSL_OWNER(T) ConcurrentLLQueue {

public:
  struct Spare {};

  struct NodeImpl {
    PF_CACHE_LINE_ALIGN_VAR
    std::atomic<NodeImpl*> m_next;
    union PF_CACHE_LINE_ALIGN_VAR {
      T val;
    };

    NodeImpl() PF_NOEXCEPT : m_next(nullptr) {}

    template <typename... VArgs>
    explicit NodeImpl(NodeImpl* next_node, VArgs&&... args) : m_next(next_node) {
      std::construct_at(&val, std::forward<VArgs>(args)...);
    }

    [[nodiscard]] std::atomic<NodeImpl*>&
    next() PF_NOEXCEPT {
      return m_next;
    }

    [[nodiscard]] const std::atomic<NodeImpl*>&
    next() const PF_NOEXCEPT {
      return m_next;
    }

    PF_DELETE_COPY_CONSTRUCTOR(NodeImpl);
    PF_DELETE_MOVE_CONSTRUCTOR(NodeImpl);

    // Spare nodes never have `val` constructed; queued nodes destroy `val`
    // explicitly at their consumption/deallocation sites, so the destructor
    // must not touch it.
    ~NodeImpl() PF_NOEXCEPT_COND(std::is_nothrow_destructible_v<T>) {}
  };

  // NOLINTNEXTLINE
  using Node = std::conditional_t<pf::adapters::AtomicForwardIterable_c<T>, T, NodeImpl>;

  TRAITS;

  PF_CONTAINERS_INHERIT_TRAITS(Traits);

private:
  /**
   *@brief the head of the queue, the node it points to holds no value
   *  and is a spare
   */
  class SpFront {
  public:
    SpFront() PF_NOEXCEPT = default;
    explicit SpFront(const ObjectStorage<storage_type>& spare_storage)
      : m_front(pointer_cast<Node*>(spare_storage.data)) {
      PF_REQUIRE(spare_storage.size == 1);
      std::construct_at(m_front);
    }

    SpFront(const SpFront&) = delete;
    SpFront&
    operator=(const SpFront&) = delete;

    SpFront(SpFront&& other) PF_NOEXCEPT : m_front(other.m_front) {
      other.m_front = nullptr;
    }

    SpFront&
    operator=(SpFront&& other) PF_NOEXCEPT {
      if (this != &other) {
        clear_();
        std::swap(m_front, other.m_front);
      }
      return *this;
    }

    ~SpFront() PF_NOEXCEPT { clear_(); }

    [[nodiscard]] bool
    is_null() const PF_NOEXCEPT {
      return m_front == nullptr;
    }

    [[nodiscard]] bool
    empty() const PF_NOEXCEPT {
      return m_front->next().load(std::memory_order::acquire) == nullptr;
    }

    [[nodiscard]] Node*
    front_node() PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      Node* const next = m_front->next().load(std::memory_order::acquire);
      PF_REQUIRE_ASSUME(next != nullptr);
      return next;
    }

    [[nodiscard]] const Node*
    front_node() const PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      const Node* const next = m_front->next().load(std::memory_order::acquire);
      PF_REQUIRE_ASSUME(next != nullptr);
      return next;
    }

    /**
     *@brief moves the value at the front into the head and hands the head
     *  over, the head it vacated is left holding no value
     *
     *@returns nullptr when the queue is empty
     */
    [[nodiscard]] Node*
    pop() PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      Node* const head = m_front;
      Node* const next = head->next().load(std::memory_order_acquire);
      if (next == nullptr) {
        return nullptr;
      }

      if constexpr (std::same_as<Node, T>) {
        // the node is the value: end the stale object the vacated head holds
        // and move the value into it, the source stays live as the new spare
        Node* const next_next = next->next().load(std::memory_order_acquire);
        std::destroy_at(head);
        std::construct_at(head, std::move(*next));
        // moving a self-linked value may clear its link, restore the queue
        // chain the live spare still owns
        next->next().store(next_next, std::memory_order_relaxed);
      } else {
        // the head holds no object, so the value is constructed into it, and
        // the object it is taken from is destroyed, leaving the new head
        // with none
        std::construct_at(&head->val, std::move(next->val));
        std::destroy_at(&next->val);
      }
      m_front = next;

      return head;
    }

    /**
     *@brief releases the head, it is a spare, the queue must be drained
     */
    [[nodiscard]] Node*
    pop_spare() PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null() && empty());
      Node* const head = m_front;
      m_front = nullptr;
      std::destroy_at(head);
      return head;
    }

  private:
    void
    clear_() PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(
          is_null(),
          "linked list queue adapter must be cleaned up before destructor is called"
          "it should be used as part of a class that pops the spare before "
          "destruction");
    }

    Node* m_front{nullptr};
  };

  /**
   *@brief the tail of the queue, for use by a single producer
   */
  class SpBack {
  public:
    SpBack() PF_NOEXCEPT = default;
    explicit SpBack(const ObjectStorage<storage_type>& spare_storage)
      : m_back(pointer_cast<Node*>(spare_storage.data)) {
      PF_REQUIRE(spare_storage.size == 1);
    }

    ~SpBack() PF_NOEXCEPT = default;

    SpBack(const SpBack&) = delete;
    SpBack&
    operator=(const SpBack&) = delete;

    SpBack(SpBack&& other) PF_NOEXCEPT : m_back(other.m_back) { other.m_back = nullptr; }

    SpBack&
    operator=(SpBack&& other) PF_NOEXCEPT {
      if (this != &other) {
        PF_REQUIRE_ASSUME(is_null());
        std::swap(m_back, other.m_back);
      }
      return *this;
    }

    [[nodiscard]] bool
    is_null() const PF_NOEXCEPT {
      return m_back == nullptr;
    }

    [[nodiscard]] Node*
    link(Node* new_node) PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      m_back->next().store(new_node, std::memory_order::release);
      m_back = new_node;
      return new_node;
    }

    [[nodiscard]] Node*
    back_node() PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      return m_back;
    }

    [[nodiscard]] const Node*
    back_node() const PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      return m_back;
    }

    void
    make_null() PF_NOEXCEPT {
      m_back = nullptr;
    }

  private:
    Node* m_back{nullptr};
  };

  /**
   *@brief the tail of the queue, for use by multiple producers
   *
   *@note each producer takes the tail with an exchange and publishes its own
   *  node by linking it, so the value a node carries is only ever written by
   *  the thread that linked it
   */
  class MpBack {
  public:
    MpBack() PF_NOEXCEPT = default;
    explicit MpBack(const ObjectStorage<storage_type>& spare_storage)
      : m_back(pointer_cast<Node*>(spare_storage.data)) {
      PF_REQUIRE(spare_storage.size == 1);
    }

    ~MpBack() PF_NOEXCEPT = default;

    MpBack(const MpBack&) = delete;
    MpBack&
    operator=(const MpBack&) = delete;

    MpBack(MpBack&& other) PF_NOEXCEPT
      : m_back(other.m_back.exchange(nullptr, std::memory_order_acq_rel)) {}

    MpBack&
    operator=(MpBack&& other) PF_NOEXCEPT {
      if (this != &other) {
        PF_REQUIRE_ASSUME(is_null());
        Node* const other_back =
            other.m_back.exchange(nullptr, std::memory_order_acq_rel);
        m_back.store(other_back, std::memory_order_release);
      }
      return *this;
    }

    [[nodiscard]] bool
    is_null(const std::memory_order& order = std::memory_order_acquire) const
        PF_NOEXCEPT {
      return m_back.load(order) == nullptr;
    }

    [[nodiscard]] Node*
    link(Node* new_node) PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!is_null());
      Node* const prev_node = m_back.exchange(new_node, std::memory_order_acq_rel);
      prev_node->next().store(new_node, std::memory_order_release);
      return new_node;
    }

    [[nodiscard]] Node*
    back_node() PF_NOEXCEPT {
      Node* const node = m_back.load(std::memory_order_acquire);
      PF_REQUIRE_ASSUME(node != nullptr);
      return node;
    }

    [[nodiscard]] const Node*
    back_node() const PF_NOEXCEPT {
      const Node* const node = m_back.load(std::memory_order_acquire);
      PF_REQUIRE_ASSUME(node != nullptr);
      return node;
    }

    void
    make_null() PF_NOEXCEPT {
      m_back.store(nullptr, std::memory_order_release);
    }

  private:
    std::atomic<Node*> m_back{nullptr};
  };

  template <class FrontT, class BackT>
  class Skeleton {
  public:
    TRAITS;

    PF_CONTAINERS_INHERIT_TRAITS(Traits);

    Skeleton() PF_NOEXCEPT = default;

    Skeleton(const Skeleton&) = delete;
    Skeleton&
    operator=(const Skeleton&) = delete;

    Skeleton(Skeleton&&) PF_NOEXCEPT = default;
    Skeleton&
    operator=(Skeleton&&) PF_NOEXCEPT = default;

    ~Skeleton() PF_NOEXCEPT = default;

    explicit Skeleton(const ObjectStorage<storage_type>& storage) PF_NOEXCEPT
      : m_front(storage),
        m_back(storage) {}

    [[nodiscard]] bool
    empty() const PF_NOEXCEPT {
      return m_front.empty();
    }

    [[nodiscard]] bool
    is_null() const PF_NOEXCEPT {
      return m_front.is_null();
    }

    [[nodiscard]] bool
    is_back_null() const PF_NOEXCEPT {
      return m_back.is_null();
    }

    [[nodiscard]] reference
    front() PF_NOEXCEPT {
      return value_of_(m_front.front_node());
    }

    [[nodiscard]] const_reference
    front() const PF_NOEXCEPT {
      return value_of_(m_front.front_node());
    }

    [[nodiscard]] reference
    back() PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!empty());
      return value_of_(m_back.back_node());
    }

    [[nodiscard]] const_reference
    back() const PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(!empty());
      return value_of_(m_back.back_node());
    }

    /**
     *@brief links a node holding a value, the storage must not be
     *  owned by the queue, a node handed out by pop is a valid choice
     *
     *@returns the node that was linked
     */
    template <class... VArgs>
    Node*
    emplace(const ObjectStorage<storage_type>& storage, VArgs&&... args)
        PF_NOEXCEPT_COND(Traits::template is_nothrow_construct_v<VArgs...>) {
      // the null validation for the queue is the back side link(), it checks
      // the pointer the producer owns, the consumer owned front must not be
      // read here
      PF_REQUIRE_ASSUME(storage.size == 1);

      Node* const node = [&]() {
        if constexpr (pf::adapters::AtomicForwardIterable_c<T>) {
          return std::construct_at(pointer_cast<Node*>(storage.data),
                                   std::forward<VArgs>(args)...);
        } else {
          return std::construct_at(
              pointer_cast<Node*>(storage.data), nullptr, std::forward<VArgs>(args)...);
        }
      }();

      node->next().store(nullptr, std::memory_order_relaxed);

      return m_back.link(node);
    }

    void
    push(const ObjectStorage<storage_type>& storage, T&& val)
        PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v) {
      static_cast<void>(emplace(storage, std::forward<T>(val)));
    }

    void
    push(const ObjectStorage<storage_type>& storage, const T& val)
        PF_NOEXCEPT_COND(Traits::is_nothrow_copy_construct_v) {
      static_cast<void>(emplace(storage, val));
    }

    /**
     *@brief links a node already constructed in storage the caller owns,
     *  nothing is allocated and no value is constructed
     */
    void
    link(Node* node) PF_NOEXCEPT {
      PF_REQUIRE(node != nullptr, "ConcurrentLLQueue: cannot link a null node");
      node->next().store(nullptr, std::memory_order_relaxed);
      static_cast<void>(m_back.link(node));
    }

    /**
     *@brief removes the node at the front of the queue, the value it holds
     *  is owned by the caller from then on
     *
     *@returns nullptr when the queue is empty
     */
    [[nodiscard]] Node*
    pop() PF_NOEXCEPT {
      return m_front.pop();
    }

    /**
     *@brief releases the head, it is a spare, the queue must be
     *  drained first
     *
     *@note the spare must be popped before the queue is destroyed
     *
     *@returns nullptr once the spare has been popped
     */
    [[nodiscard]] Node*
    pop_spare() PF_NOEXCEPT {
      if (m_front.is_null()) {
        return nullptr;
      }

      m_back.make_null();
      return m_front.pop_spare();
    }

  private:
    [[nodiscard]] static reference
    value_of_(Node* node) PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(node != nullptr);
      if constexpr (pf::adapters::AtomicForwardIterable_c<T>) {
        return *node;
      } else {
        return node->val;
      }
    }

    [[nodiscard]] static const_reference
    value_of_(const Node* node) PF_NOEXCEPT {
      PF_REQUIRE_ASSUME(node != nullptr);
      if constexpr (pf::adapters::AtomicForwardIterable_c<T>) {
        return *node;
      } else {
        return node->val;
      }
    }

    PF_CACHE_LINE_ALIGN_VAR
    FrontT m_front;
    PF_CACHE_LINE_ALIGN_VAR
    BackT m_back;
  };

public:
  // NOLINTNEXTLINE
  using SPSC = Skeleton<SpFront, SpBack>;
  // NOLINTNEXTLINE
  using MPSC = Skeleton<SpFront, MpBack>;
};

}

export namespace adapters {

/**
 *@brief a queue data class, represented via a linked list
 *  under the hood, intended for multi threaded use with one
 *  producer and one consumer
 *
 *@note A moved from, or default constructed object must be
 *  initialized by one of the move operations before use.
 *
 *@note The spare, the head, must be popped with pop_spare before
 *  destruction.
 *
 */
template <typename T>
// NOLINTNEXTLINE
using SPSCLLQueue = detail::ConcurrentLLQueue<T>::SPSC;

/**
 *@brief a queue data class, represented via a linked list
 *  under the hood, intended for multi threaded use with
 *  multiple producers and a single consumer
 *
 *@note A moved from, or default constructed object must be
 *  initialized by one of the move operations before use.
 *
 *@note The spare, the head, must be popped with pop_spare before
 *  destruction.
 *
 */
template <typename T>
// NOLINTNEXTLINE
using MPSCLLQueue = detail::ConcurrentLLQueue<T>::MPSC;
}

namespace detail {

template <typename T, typename Adapter, mem::Resource_c Resource>
class ConcurrentLLQueueContainer {
public:
  using adapter_type = Adapter;
  // NOLINTNEXTLINE
  using Node = typename Adapter::storage_type;

  struct Error : public Exception {
    explicit Error(const std::string_view& msg) : Exception(msg) {}
  };
  struct EmptyError : public Error {
    static constexpr std::string_view what_arg =
        "ConcurrentLLQueue: Attempted pop while empty";
    EmptyError() : Error(what_arg) {}
  };
  struct AllocError : public Error {
    static constexpr std::string_view what_arg =
        "ConcurrentLLQueue: Memory resource failed to allocate a node";
    AllocError() : Error(what_arg) {}
  };

  struct Traits {
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = value_type&;
    using const_reference = const value_type&;
    using pointer = T*;
    using const_pointer = const T*;
    using storage_type = Node;
    using resource_type = Resource;

    static constexpr bool is_nothrow_copy_construct_v =
        std::is_nothrow_copy_constructible_v<T>;
    static constexpr bool is_nothrow_move_construct_v =
        std::is_nothrow_move_constructible_v<T>;
    static constexpr bool is_nothrow_allocate_v =
        mem::is_noexcept_resource<Resource>::value;
    static constexpr bool is_nothrow_resource_default_v =
        std::is_nothrow_default_constructible_v<Resource>;
    static constexpr bool is_nothrow_resource_move_v =
        std::is_nothrow_move_constructible_v<Resource>;
    static constexpr bool is_nothrow_resource_move_assign_v =
        std::is_nothrow_move_assignable_v<Resource>;
    template <typename... VArgs>
    static constexpr bool is_nothrow_construct_v =
        std::is_nothrow_constructible_v<T, VArgs...>;
  };

  PF_CONTAINERS_INHERIT_TRAITS(Traits);
  using resource_type = Resource;

  ConcurrentLLQueueContainer()
    requires std::is_default_constructible_v<Resource>
    : m_resource() {
    initialize_(false);
  }

  explicit ConcurrentLLQueueContainer(Resource&& resource)
    : m_resource(std::move(resource)) {
    initialize_(true);
  }

  explicit ConcurrentLLQueueContainer(const Resource& resource) : m_resource(resource) {
    initialize_(true);
  }

  ConcurrentLLQueueContainer(const ConcurrentLLQueueContainer&) = delete;
  ConcurrentLLQueueContainer&
  operator=(const ConcurrentLLQueueContainer&) = delete;

  ConcurrentLLQueueContainer(ConcurrentLLQueueContainer&& other)
      PF_NOEXCEPT_COND(Traits::is_nothrow_resource_move_v)
    : m_queue(std::move(other.m_queue)), m_resource(std::move(other.m_resource)) {}

  ConcurrentLLQueueContainer&
  operator=(ConcurrentLLQueueContainer&& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_allocate_v&& Traits::is_nothrow_resource_move_assign_v) {
    if (this != &other) {
      clear();
      m_resource = std::move(other.m_resource);
      m_queue = std::move(other.m_queue);
    }
    return *this;
  }

  ~ConcurrentLLQueueContainer() PF_NOEXCEPT_COND(Traits::is_nothrow_allocate_v) {
    clear();
  }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return m_queue.is_null() || m_queue.empty();
  }

  [[nodiscard]] reference
  front() PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    return m_queue.front();
  }

  [[nodiscard]] const_reference
  front() const PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    return m_queue.front();
  }

  [[nodiscard]] reference
  back() PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    return m_queue.back();
  }

  [[nodiscard]] const_reference
  back() const PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    return m_queue.back();
  }

  [[nodiscard]] Resource&
  resource() PF_NOEXCEPT {
    return m_resource;
  }

  [[nodiscard]] const Resource&
  resource() const PF_NOEXCEPT {
    return m_resource;
  }

  template <typename ErrPolicy = ErrPolicyThrows<void, AllocError>, typename... VArgs>
    requires VoidErrPolicy_c<ErrPolicy> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  ErrPolicy::return_type
  emplace(VArgs&&... args) PF_NOEXCEPT_COND(
      Traits::is_nothrow_allocate_v&& Traits::template is_nothrow_construct_v<VArgs...>&&
          ErrPolicy::is_noexcept) {
    PF_CHECK_ERR_POLICY(ErrPolicy, !producer_valid_());
    PF_REQUIRE_ASSUME(producer_valid_(),
                      "ConcurrentLLQueue: the queue has no memory resource");

    Buffer buffer = m_resource.allocate(sizeof(Node), alignof(Node));
    PF_CHECK_ERR_POLICY(ErrPolicy, buffer.is_null());
    PF_REQUIRE_ASSUME(!buffer.is_null());

    try {
      m_queue.emplace(buffer.as_objects<Node>(1), std::forward<VArgs>(args)...);
    } catch (...) {
      deallocate_(pointer_cast<Node*>(buffer.data));
      throw;
    }
    return ErrPolicy::success();
  }

  template <typename... VArgs>
  ErrPolicyOptional<void>::return_type
  try_emplace(VArgs&&... args) PF_NOEXCEPT_COND(
      Traits::is_nothrow_allocate_v&& Traits::template is_nothrow_construct_v<VArgs...>) {
    return emplace<ErrPolicyOptional<void>>(std::forward<VArgs>(args)...);
  }

  template <typename... VArgs>
  void
  emplace_unchecked(VArgs&&... args) PF_NOEXCEPT_COND(
      Traits::is_nothrow_allocate_v&& Traits::template is_nothrow_construct_v<VArgs...>) {
    emplace<ErrPolicyNothing<void, AllocError::what_arg>>(std::forward<VArgs>(args)...);
  }

  /**
   *@brief links a node the caller already constructed in storage the queue's
   *  resource handed out, nothing is allocated and no value is constructed
   */
  void
  link(Node* node) PF_NOEXCEPT {
    PF_REQUIRE(producer_valid_(), "ConcurrentLLQueue: the queue has no memory resource");
    PF_REQUIRE(node != nullptr, "ConcurrentLLQueue: cannot link a null node");
    if constexpr (mem::IsKnownTo_c<Resource>) {
      PF_REQUIRE(
          m_resource.is_known_to(node_buffer_(node)),
          "ConcurrentLLQueue: the node was not allocated by this queue's resource");
    }
    m_queue.link(node);
  }

  /**
   *@brief unlinks the node at the front of the queue and hands it back, its
   *  value is left in it and it is not destroyed or returned to the resource
   *
   *@returns the node that was at the front, or nullptr when the queue is empty
   */
  [[nodiscard]] Node*
  unlink() PF_NOEXCEPT {
    if (empty()) {
      return nullptr;
    }
    PF_REQUIRE(valid_(), "ConcurrentLLQueue: the queue has no memory resource");
    return m_queue.pop();
  }

  template <typename ErrPolicy = ErrPolicyThrows<void, AllocError>>
    requires VoidErrPolicy_c<ErrPolicy> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  ErrPolicy::return_type
  push(T&& value)
      PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v&&
                           Traits::is_nothrow_allocate_v&& ErrPolicy::is_noexcept) {
    return emplace<ErrPolicy>(std::move(value));
  }

  template <typename ErrPolicy = ErrPolicyThrows<void, AllocError>>
    requires VoidErrPolicy_c<ErrPolicy> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  ErrPolicy::return_type
  push(const T& value)
      PF_NOEXCEPT_COND(Traits::is_nothrow_copy_construct_v&&
                           Traits::is_nothrow_allocate_v&& ErrPolicy::is_noexcept) {
    return emplace<ErrPolicy>(value);
  }

  ErrPolicyOptional<void>::return_type
  try_push(T&& value) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    return push<ErrPolicyOptional<void>>(std::move(value));
  }

  ErrPolicyOptional<void>::return_type
  try_push(const T& value) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v) {
    return push<ErrPolicyOptional<void>>(value);
  }

  void
  push_unchecked(T&& value) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    push<ErrPolicyNothing<void, AllocError::what_arg>>(std::move(value));
  }

  void
  push_unchecked(const T& value) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v) {
    push<ErrPolicyNothing<void, AllocError::what_arg>>(value);
  }

  template <typename ErrPolicy = ErrPolicyThrows<T, EmptyError>>
    requires ErrPolicy_c<ErrPolicy, T> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  [[nodiscard]] ErrPolicy::return_type
  pop() PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v&&
                             Traits::is_nothrow_allocate_v&& ErrPolicy::is_noexcept) {
    PF_CHECK_ERR_POLICY(ErrPolicy, empty());
    return ErrPolicy::success(pop_());
  }

  [[nodiscard]] ErrPolicyOptional<T>::return_type
  try_pop() PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    return pop<ErrPolicyOptional<T>>();
  }

  [[nodiscard]] T
  pop_unchecked() PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    return pop<ErrPolicyNothing<T, EmptyError::what_arg>>();
  }

  /** Call only after all producers and consumers have stopped. */
  void
  clear() PF_NOEXCEPT_COND(Traits::is_nothrow_allocate_v) {
    if (m_queue.is_null()) {
      return;
    }
    while (Node* const node = m_queue.pop()) {
      if constexpr (!adapters::AtomicForwardIterable_c<T>) {
        std::destroy_at(&node->val);
      }
      std::destroy_at(node);
      deallocate_(node);
    }
    deallocate_(m_queue.pop_spare());
  }

private:
  void
  initialize_(bool require_resource) {
    if constexpr (mem::NullableResource_c<Resource>) {
      if (m_resource.is_null()) {
        if (require_resource) {
          PF_REQUIRE(false, "ConcurrentLLQueue: null memory resource");
        }
        return;
      }
    }

    Buffer buffer = m_resource.allocate(sizeof(Node), alignof(Node));
    PF_REQUIRE(!buffer.is_null(), AllocError::what_arg);
    if (buffer.is_null()) {
      return;
    }
    m_queue = Adapter{buffer.as_objects<Node>(1)};
  }

  [[nodiscard]] T
  pop_() PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    PF_REQUIRE_ASSUME(valid_());
    Node* const node = m_queue.pop();
    PF_REQUIRE_ASSUME(node != nullptr);
    if constexpr (std::same_as<Node, T>) {
      // the node is the value, it goes back to the resource whole
      T value = std::move(*node);
      std::destroy_at(node);
      deallocate_(node);
      return value;
    } else {
      T value = std::move(node->val);
      std::destroy_at(&node->val);
      std::destroy_at(node);
      deallocate_(node);
      return value;
    }
  }

  void
  deallocate_(Node* node) PF_NOEXCEPT_COND(Traits::is_nothrow_allocate_v) {
    if (node == nullptr) {
      return;
    }
    if constexpr (requires(Resource& resource, Buffer& buffer) {
                    {
                      resource.deallocate(buffer, alignof(Node))
                    } -> std::convertible_to<void>;
                  }) {
      m_resource.deallocate(node_buffer_(node), alignof(Node));
    } else {
      m_resource.deallocate(node_buffer_(node));
    }
  }

  [[nodiscard]] static Buffer
  node_buffer_(Node* node) PF_NOEXCEPT {
    return Buffer::from(pointer_cast<std::byte*>(node), sizeof(Node));
  }

  [[nodiscard]] bool
  resource_valid_() const PF_NOEXCEPT {
    if constexpr (mem::NullableResource_c<Resource>) {
      return !m_resource.is_null();
    }
    return true;
  }

  [[nodiscard]] bool
  valid_() const PF_NOEXCEPT {
    return !m_queue.is_null() && resource_valid_();
  }

  [[nodiscard]] bool
  producer_valid_() const PF_NOEXCEPT {
    return !m_queue.is_back_null() && resource_valid_();
  }

  Adapter m_queue;
  [[no_unique_address]] Resource m_resource;
};

} // namespace detail

export namespace containers {

/**
 *@brief A resource-owning single-producer/single-consumer linked-list queue.
 *
 *@note The resource must support concurrent allocation and deallocation.
 *  clear and destruction require all queue operations to have stopped.
 */
template <typename T, mem::Resource_c Resource>
// NOLINTNEXTLINE
using SPSCLLQueue =
    detail::ConcurrentLLQueueContainer<T, adapters::SPSCLLQueue<T>, Resource>;

/**
 *@brief A resource-owning multi-producer/single-consumer linked-list queue.
 *
 *@note The resource must support concurrent allocation and deallocation.
 *  clear and destruction require all queue operations to have stopped.
 */
template <typename T, mem::Resource_c Resource>
// NOLINTNEXTLINE
using MPSCLLQueue =
    detail::ConcurrentLLQueueContainer<T, adapters::MPSCLLQueue<T>, Resource>;

} // namespace containers

}
