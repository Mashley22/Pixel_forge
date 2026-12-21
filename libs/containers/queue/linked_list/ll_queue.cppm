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

export module PixelForge.containers:llQueue;
import :utils.traits;

import PixelForge.core;

export namespace pf::adapters {

/**
 *@brief a queue represented by a linked list, the structure only
 *
 *@note this is the shape of the queue, not its memory: every node lives in
 *  storage the caller hands over, see pf::containers::LLQueue for the same
 *  queue taking its memory from a resource it owns
 *
 *@note there is no dummy node, the node at the front holds a value like every
 *  other and an empty queue is simply a queue without one, so there is no
 *  spare to hand back
 *
 *@note a node handed out by pop is a valid choice of storage to emplace into
 *  again
 */
template <typename T>
class PF_GSL_OWNER(T) LLQueue {
public:
  struct NodeImpl {
    NodeImpl* m_next{nullptr};
    T val;

    [[nodiscard]] constexpr NodeImpl*&
    next() {
      return m_next;
    }

    [[nodiscard]] constexpr NodeImpl* const&
    next() const {
      return m_next;
    }
  };

  // NOLINTNEXTLINE
  using Node =
      std::conditional_t<ForwardIterable_c<T> || AtomicForwardIterable_c<T>, T, NodeImpl>;

  struct Traits {
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = value_type&;
    using const_reference = const value_type&;
    using pointer = T*;
    using const_pointer = const T*;
    using storage_type = Node;

    static constexpr bool is_nothrow_copy_construct_v =
        std::is_nothrow_copy_constructible_v<T>;
    static constexpr bool is_nothrow_move_construct_v =
        std::is_nothrow_move_constructible_v<T>;
    template <typename... VArgs>
    static constexpr bool is_nothrow_construct_v =
        std::is_nothrow_constructible_v<T, VArgs...>;
  };

  PF_CONTAINERS_INHERIT_TRAITS(Traits);

  struct Error : public Exception {};
  struct EmptyError : public Exception {
    static constexpr std::string_view what_arg = "LLQueue: Attempted pop while empty";
    EmptyError() : Exception(what_arg) {}
  };

  /** an empty queue is ready to be used, it needs no storage of its own */
  LLQueue() PF_NOEXCEPT = default;

  /**
   *@note the queue does not own its nodes, whoever gave it their storage has
   *  to pop every one of them out before it goes
   */
  ~LLQueue() PF_NOEXCEPT {
    PF_REQUIRE(empty(), "linked list queue adapter must be drained before destruction");
  }

  LLQueue(const LLQueue&) = delete;
  LLQueue&
  operator=(const LLQueue&) = delete;

  LLQueue(LLQueue&& other) PF_NOEXCEPT : m_front(other.m_front), m_back(other.m_back) {
    other.m_front = nullptr;
    other.m_back = nullptr;
  }

  LLQueue&
  operator=(LLQueue&& other) PF_NOEXCEPT {
    if (this != &other) {
      PF_REQUIRE(empty());
      m_front = other.m_front;
      m_back = other.m_back;

      other.m_front = nullptr;
      other.m_back = nullptr;
    }
    return *this;
  }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return m_front == nullptr;
  }

  [[nodiscard]] bool
  empty() PF_NOEXCEPT {
    return m_front == nullptr;
  }

  /**
   *@brief the node at the head of the chain, walk Node::next from there
   *
   *@returns nullptr when the queue is empty
   */
  [[nodiscard]] Node*
  front_node() const PF_NOEXCEPT {
    return m_front;
  }

  [[nodiscard]] reference
  front() PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    if constexpr (std::same_as<Node, NodeImpl>) {
      return m_front->val;
    } else {
      return *m_front;
    }
  }

  [[nodiscard]] const_reference
  front() const PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    if constexpr (std::same_as<Node, NodeImpl>) {
      return m_front->val;
    } else {
      return *m_front;
    }
  }

  [[nodiscard]] reference
  back() PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    if constexpr (std::same_as<Node, NodeImpl>) {
      return m_back->val;
    } else {
      return *m_back;
    }
  }

  [[nodiscard]] const_reference
  back() const PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(!empty());
    if constexpr (std::same_as<Node, NodeImpl>) {
      return m_back->val;
    } else {
      return *m_back;
    }
  }

  /**
   *@brief constructs a value in the given storage and links it at the back,
   *  the storage must not be owned by the queue, a node handed out by pop is
   *  a valid choice
   */
  template <class... VArgs>
  void
  emplace(const ObjectStorage<storage_type>& storage, VArgs&&... args)
      PF_NOEXCEPT_COND(Traits::template is_nothrow_construct_v<VArgs...>) {
    PF_REQUIRE_ASSUME(storage.size == 1);

    Node* const node = [&]() {
      if constexpr (ForwardIterable_c<T> || AtomicForwardIterable_c<T>) {
        Node* const constructed = std::construct_at(pointer_cast<Node*>(storage.data),
                                                    std::forward<VArgs>(args)...);
        if constexpr (AtomicForwardIterable_c<T>) {
          constructed->next().store(nullptr, std::memory_order_relaxed);
        } else {
          constructed->next() = nullptr;
        }
        return constructed;
      } else {
        return std::construct_at(
            pointer_cast<Node*>(storage.data), nullptr, std::forward<VArgs>(args)...);
      }
    }();

    link_(node);
  }

  void
  push(const ObjectStorage<storage_type>& storage, T&& val)
      PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v) {
    emplace(storage, std::forward<T>(val));
  }

  void
  push(const ObjectStorage<storage_type>& storage, const T& val)
      PF_NOEXCEPT_COND(Traits::is_nothrow_copy_construct_v) {
    emplace(storage, val);
  }

  /**
   *@brief links an already constructed node at the back of the queue
   *
   *@note the node must not already be in a queue, its next pointer must be
   *  null
   */
  void
  link(Node* node) PF_NOEXCEPT {
    PF_REQUIRE(node != nullptr, "LLQueue: cannot link a null node");
    link_(node);
  }

  /**
   *@brief unlinks the node at the front of the queue and hands it back, the
   *  value it holds is left in it for the caller to take or destroy
   *
   *@returns the node that was at the front, or nullptr when the queue is empty
   */
  [[nodiscard]] Node*
  unlink() PF_NOEXCEPT {
    if (empty()) {
      return nullptr;
    }
    return pop_unchecked().get();
  }

  /**
   *@brief unlinks the node at the front of the queue, the value it holds is
   *  left in it for the caller to take or destroy
   *
   *@returns the node that was at the front
   */
  template <typename ErrPolicy = ErrPolicyThrows<NonNull<Node*>, EmptyError>>
    requires ErrPolicy_c<ErrPolicy, NonNull<Node*>> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  [[nodiscard]] typename ErrPolicy::return_type
  pop() PF_NOEXCEPT_COND(ErrPolicy::is_noexcept) {
    PF_CHECK_ERR_POLICY(ErrPolicy, empty());

    Node* const node = m_front;
    if constexpr (AtomicForwardIterable_c<T>) {
      m_front = node->next().load(std::memory_order_relaxed);
    } else {
      m_front = node->next();
    }
    if (m_front == nullptr) {
      m_back = nullptr;
    }

    return ErrPolicy::success(NonNull<Node*>::from(node));
  }

  [[nodiscard]] std::optional<NonNull<Node*>>
  try_pop() PF_NOEXCEPT {
    return pop<ErrPolicyOptional<NonNull<Node*>>>();
  }

  [[nodiscard]] NonNull<Node*>
  pop_unchecked() PF_NOEXCEPT {
    return pop<ErrPolicyNothing<NonNull<Node*>, EmptyError::what_arg>>();
  }

private:
  void
  link_(Node* node) PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(node != nullptr);

    if (m_back == nullptr) {
      m_front = node;
    } else {
      if constexpr (AtomicForwardIterable_c<T>) {
        m_back->next().store(node, std::memory_order_relaxed);
      } else {
        m_back->next() = node;
      }
    }
    m_back = node;
  }

  Node* m_front{nullptr};
  Node* m_back{nullptr};
};

} // namespace pf::adapters

export namespace pf::containers {

/**
 *@brief a queue represented by a linked list that owns its nodes, every node
 *  is allocated from, and returned to, a memory resource that the queue holds
 *  by value
 *
 *@note the list itself is a pf::adapters::LLQueue, this only takes care of
 *  giving it memory and handing that memory back, no node is ever recycled
 *
 *@note memory management is completely automatic: nodes go back to the
 *  resource on pop, on clear and on destruction, nothing has to be handed back
 *  by hand
 *
 *@note the resource is held by value, what it allocates from (e.g. a pmr
 *  pool) must outlive the queue
 *
 *@note the queue is copyable and movable but not swappable
 *
 *@note copying is deep, values are copied into nodes taken from the copy's
 *  own resource, which is default constructed unless another one is handed
 *  over, i.e. LLQueue{some_other_queue} uses a default constructed resource
 *  while LLQueue{some_other_queue, resource} uses the given one
 *
 *@note a move between queues backed by *different* resources takes over the
 *  node chain as is when the two resources are interoperable, i.e. memory
 *  from one can be freed by the other, and rebuilds it value by value
 *  otherwise, see move_other_into_
 *
 *@note the queue does not track how many values it holds, use empty or the
 *  resource to work that out
 *
 *@note a default constructed queue holds a default constructed resource,
 *  which is usually null, it must be given a resource before use, by move
 *  assignment from a queue that has one, otherwise the require system rejects
 *  it
 *
 *@tparam T the queued value type
 *@tparam Resource a pf::mem::Resource_c, e.g.
 *         pf::mem::std_memory_resource_adapter<std::pmr::memory_resource>
 */
template <typename T, mem::Resource_c Resource>
class LLQueue {
public:
  using adapter_type = adapters::LLQueue<T>;
  // NOLINTNEXTLINE
  using Node = typename adapter_type::storage_type;

  struct Error : public Exception {
    explicit Error(const std::string_view& msg) : Exception(msg) {}
  };
  struct EmptyError : public Error {
    static constexpr std::string_view what_arg = "LLQueue: Attempted pop while empty";
    EmptyError() : Error(what_arg) {}
  };
  struct AllocError : public Error {
    static constexpr std::string_view what_arg =
        "LLQueue: Memory resource failed to allocate a node";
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
    /** whether allocate and deallocate of the resource are themselves noexcept */
    static constexpr bool is_nothrow_allocate_v =
        mem::is_noexcept_resource<Resource>::value;
    /** whether the resource can be default constructed without throwing */
    static constexpr bool is_nothrow_resource_default_v =
        std::is_nothrow_default_constructible_v<Resource>;
    /** whether the resource can be moved into the queue without throwing */
    static constexpr bool is_nothrow_resource_move_v =
        std::is_nothrow_move_constructible_v<Resource>;
    /** whether the resource can be moved assigned without throwing */
    static constexpr bool is_nothrow_resource_move_assign_v =
        std::is_nothrow_move_assignable_v<Resource>;
    template <typename... VArgs>
    static constexpr bool is_nothrow_construct_v =
        std::is_nothrow_constructible_v<T, VArgs...>;
  };

  PF_CONTAINERS_INHERIT_TRAITS(Traits);

  using resource_type = Traits::resource_type;

  /**
   *@brief default constructs the resource, giving an empty queue
   *
   *@note only available when the resource is nothrow default constructible,
   *  it usually leaves the queue with a null resource, see the class note
   */
  LLQueue() PF_NOEXCEPT_COND(Traits::is_nothrow_resource_default_v) = default;

  /**
   *@brief constructs a queue holding a copy of @p resource
   *
   *@note the ctor is only noexcept when there is no null check to make, see
   *      pf::mem::NullableResource_c
   */
  explicit LLQueue(Resource&& resource)
      PF_NOEXCEPT_COND(Traits::is_nothrow_resource_move_v &&
                       !mem::NullableResource_c<Resource>)
    : m_resource(std::move(resource)) {
    check_resource_();
  }

  /**
   *@brief constructs a queue holding a copy of @p resource
   *
   *@note the ctor is only noexcept when there is no null check to make, see
   *      pf::mem::NullableResource_c
   */
  explicit LLQueue(const Resource& resource)
      PF_NOEXCEPT_COND(Traits::is_nothrow_resource_move_v &&
                       !mem::NullableResource_c<Resource>)
    : m_resource(resource) {
    check_resource_();
  }

  /**
   *@brief copies a queue, every value copied into nodes taken from a default
   *  constructed resource
   *
   *@note the copy is deep and independent of @p other, whose own nodes stay
   *  with it
   */
  LLQueue(const LLQueue& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v&&
          Traits::is_nothrow_resource_default_v)
    requires Traits::is_nothrow_resource_default_v
    : LLQueue(other, Resource{}) {}

  /**
   *@brief copies a queue backed by any resource type, every value copied into
   *  nodes taken from a default constructed resource
   */
  template <mem::Resource_c OtherResource>
    requires std::is_copy_constructible_v<T> && Traits::is_nothrow_resource_default_v
  // implicit, mirrors the same-resource copy constructor
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  LLQueue(const LLQueue<T, OtherResource>& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v&&
          Traits::is_nothrow_resource_default_v)
    : LLQueue(other, Resource{}) {}

  /**
   *@brief moves everything a queue backed by any resource type holds into one
   *  using a default constructed resource
   *
   *@note see the two argument overload for what an interoperable resource pair
   *  buys you, this one has a default constructed, usually null, resource
   */
  template <mem::Resource_c OtherResource>
    requires std::is_move_constructible_v<T> && Traits::is_nothrow_resource_default_v
  // implicit, mirrors the same-resource move constructor, and taking over the
  // source's node chain need not move the queue parameter itself
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor,cppcoreguidelines-rvalue-reference-param-not-moved)
  LLQueue(LLQueue<T, OtherResource>&& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v&&
          Traits::is_nothrow_resource_default_v)
    : LLQueue(std::move(other), Resource{}) {}

  /**
   *@brief copies a queue backed by any resource type, every value is copied
   *  and every node allocated from @p resource
   *
   *@note nodes and resource stay paired on both sides, @p other is untouched
   */
  template <mem::Resource_c OtherResource>
    requires std::is_copy_constructible_v<T>
  LLQueue(const LLQueue<T, OtherResource>& other, Resource resource) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v&&
          Traits::is_nothrow_resource_move_v &&
      !mem::NullableResource_c<Resource>)
    : m_resource(std::move(resource)) {
    check_resource_();
    copy_from_(other);
  }

  /**
   *@brief moves everything a queue backed by any resource type holds, the
   *  nodes coming from @p resource
   *
   *@note when the two resources are interoperable the node chain is taken over
   *  as is and nothing is allocated, otherwise the values are moved into nodes
   *  of @p resource and @p other keeps its own nodes, see move_other_into_
   */
  template <mem::Resource_c OtherResource>
    requires std::is_move_constructible_v<T>
  // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved)
  LLQueue(LLQueue<T, OtherResource>&& other, Resource resource) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v&&
          Traits::is_nothrow_resource_move_v &&
      !mem::NullableResource_c<Resource>)
    : m_resource(std::move(resource)) {
    check_resource_();
    move_other_into_(other);
  }

  /**
   *@brief takes over the source's nodes and its resource, the source is left
   *  empty, its resource moved from
   */
  LLQueue(LLQueue&& other) PF_NOEXCEPT_COND(Traits::is_nothrow_resource_move_v)
    : m_queue(std::move(other.m_queue)), m_resource(std::move(other.m_resource)) {}

  LLQueue&
  operator=(const LLQueue& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v) {
    if (this == &other) {
      return *this;
    }
    copy_assign_(other);
    return *this;
  }

  /**
   *@brief returns every node this queue holds to its *own* resource, then
   *  takes over the source's nodes and its resource
   *
   *@note nodes and resource always travel together, so nodes always go back
   *  to the resource that allocated them
   */
  LLQueue&
  operator=(LLQueue&& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_allocate_v&& Traits::is_nothrow_resource_move_assign_v) {
    if (this != &other) {
      clear();
      m_resource = std::move(other.m_resource);
      m_queue = std::move(other.m_queue);
    }
    return *this;
  }

  /**
   *@brief replaces the contents with a copy of a queue backed by any resource
   *  type
   *
   *@note this queue's own nodes go back to its own resource, the values are
   *  then copied into nodes taken from that same resource, @p other is
   *  untouched
   */
  template <mem::Resource_c OtherResource>
    requires std::is_copy_constructible_v<T>
  LLQueue&
  operator=(const LLQueue<T, OtherResource>& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v) {
    copy_assign_(other);
    return *this;
  }

  /**
   *@brief replaces the contents with everything a queue backed by any resource
   *  type holds
   *
   *@note this queue's own nodes go back to its own resource first, then the
   *      other's node chain is taken over when the two resources are
   *      interoperable, and rebuilt value by value out of this queue's resource
   *      otherwise, see move_other_into_
   */
  template <mem::Resource_c OtherResource>
    requires std::is_move_constructible_v<T>
  LLQueue&
  // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved)
  operator=(LLQueue<T, OtherResource>&& other) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    move_assign_(other);
    return *this;
  }

  ~LLQueue() PF_NOEXCEPT_COND(Traits::is_nothrow_allocate_v) { clear(); }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return m_queue.empty();
  }

  /**
   *@brief the resource nodes are allocated from and returned to
   */
  [[nodiscard]] Resource&
  resource() PF_NOEXCEPT PF_LIFETIMEBOUND {
    return m_resource;
  }

  [[nodiscard]] const Resource&
  resource() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return m_resource;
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

  /**
   *@brief constructs a value in place at the back of the queue, the node it
   *  lives in is taken from the resource
   *
   *@tparam ErrPolicy failure policy for a failed allocation, defaults to
   *         throwing @ref AllocError
   */
  template <typename ErrPolicy = ErrPolicyThrows<void, AllocError>, typename... VArgs>
    requires VoidErrPolicy_c<ErrPolicy> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  ErrPolicy::return_type
  emplace(VArgs&&... args) PF_NOEXCEPT_COND(
      Traits::is_nothrow_allocate_v&& Traits::template is_nothrow_construct_v<VArgs...>&&
          ErrPolicy::is_noexcept) {
    PF_REQUIRE_ASSUME(valid_(), "LLQueue: the queue has no memory resource");

    Buffer buffer = m_resource.allocate(sizeof(Node), alignof(Node));
    PF_CHECK_ERR_POLICY(ErrPolicy, buffer.is_null());
    PF_REQUIRE_ASSUME(!buffer.is_null());

    const auto node_storage = buffer.try_as_objects<Node>(1);
    PF_CHECK_ERR_POLICY(ErrPolicy, !node_storage.has_value());
    PF_REQUIRE_ASSUME(node_storage.has_value());

    m_queue.emplace(*node_storage, std::forward<VArgs>(args)...);

    return ErrPolicy::success();
  }

  /**
   *@brief constructs a value in place at the back of the queue, a failed
   *  allocation is reported by returning false
   */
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

  template <typename ErrPolicy = ErrPolicyThrows<void, AllocError>>
    requires VoidErrPolicy_c<ErrPolicy> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  ErrPolicy::return_type
  push(T&& val)
      PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v&&
                           Traits::is_nothrow_allocate_v&& ErrPolicy::is_noexcept) {
    return emplace<ErrPolicy>(std::forward<T>(val));
  }

  template <typename ErrPolicy = ErrPolicyThrows<void, AllocError>>
    requires VoidErrPolicy_c<ErrPolicy> && requires {
      { ErrPolicy::fail() } -> std::same_as<typename ErrPolicy::return_type>;
    }
  ErrPolicy::return_type
  push(const T& val)
      PF_NOEXCEPT_COND(Traits::is_nothrow_copy_construct_v&&
                           Traits::is_nothrow_allocate_v&& ErrPolicy::is_noexcept) {
    return emplace<ErrPolicy>(val);
  }

  ErrPolicyOptional<void>::return_type
  try_push(T&& val) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    return push<ErrPolicyOptional<void>>(std::forward<T>(val));
  }

  ErrPolicyOptional<void>::return_type
  try_push(const T& val) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v) {
    return push<ErrPolicyOptional<void>>(val);
  }

  void
  push_unchecked(T&& val) PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    push<ErrPolicyNothing<void, AllocError::what_arg>>(std::forward<T>(val));
  }

  void
  push_unchecked(const T& val) PF_NOEXCEPT_COND(
      Traits::is_nothrow_copy_construct_v&& Traits::is_nothrow_allocate_v) {
    push<ErrPolicyNothing<void, AllocError::what_arg>>(val);
  }

  /**
   *@brief links an already constructed node at the back of the queue, its
   *  storage must have been allocated by this queue's resource
   *
   *@note nothing is allocated and no value is constructed, the node keeps
   *  the value it already holds
   */
  void
  link(Node* node) PF_NOEXCEPT_COND(Traits::is_nothrow_allocate_v) {
    PF_REQUIRE(valid_(), "LLQueue: the queue has no memory resource");
    PF_REQUIRE(node != nullptr, "LLQueue: cannot link a null node");
    if constexpr (mem::IsKnownTo_c<Resource>) {
      PF_REQUIRE(m_resource.is_known_to(node_buffer_(node)),
                 "LLQueue: the node was not allocated by this queue's resource");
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
    PF_REQUIRE(valid_(), "LLQueue: the queue has no memory resource");
    return m_queue.unlink();
  }

  /**
   *@brief removes the value at the front of the queue, its node is destroyed
   *  and returned to the resource
   *
   *@tparam ErrPolicy failure policy for an empty queue, defaults to throwing
   *         @ref EmptyError
   */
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

  /**
   *@brief destroys every value in the queue and returns all nodes to the
   *  resource
   */
  void
  clear() PF_NOEXCEPT_COND(Traits::is_nothrow_allocate_v) {
    while (!empty()) {
      static_cast<void>(pop_());
    }
  }

private:
  /** so that a queue can take over the chain of a queue backed by a different
   *  resource type, see move_other_into_ */
  template <typename, mem::Resource_c>
  friend class LLQueue;

  /**
   *@brief takes the front value, the list hands back the node it was at, that
   *  node goes back to the resource
   */
  [[nodiscard]] T
  pop_() PF_NOEXCEPT_COND(
      Traits::is_nothrow_move_construct_v&& Traits::is_nothrow_allocate_v) {
    PF_REQUIRE_ASSUME(!empty() && valid_());

    Node* const node = m_queue.pop().get();
    T val = [&]() {
      if constexpr (pf::adapters::ForwardIterable_c<T> ||
                    pf::adapters::AtomicForwardIterable_c<T>) {
        return std::move(*node);
      } else {
        return std::move(node->val);
      }
    }();

    if constexpr (pf::adapters::ForwardIterable_c<T> ||
                  pf::adapters::AtomicForwardIterable_c<T>) {
      std::destroy_at(node);
    } else {
      std::destroy_at(&node->val);
    }

    // nodes are taken from the resource with alignof(Node), they must go back
    // with it too when the resource keeps track of the alignment, e.g. the
    // std pmr adapter forwarding to aligned operator delete
    if constexpr (requires(Resource& resource, Buffer& buffer) {
                    {
                      resource.deallocate(buffer, alignof(Node))
                    } -> std::convertible_to<void>;
                  }) {
      m_resource.deallocate(node_buffer_(node), alignof(Node));
    } else {
      m_resource.deallocate(node_buffer_(node));
    }

    return val;
  }

  /**
   *@brief copies every value of @p other, in order, into nodes taken from this
   *  queue's resource
   *
   *@note releases whatever it managed to build before letting an exception
   *  through, so that it is safe to call from a constructor body, where the
   *  destructor will not run
   */
  template <typename OtherQueue>
  void
  copy_from_(const OtherQueue& other) {
    try {
      if constexpr (pf::adapters::AtomicForwardIterable_c<T>) {
        for (auto* node = other.m_queue.front_node(); node != nullptr;
             node = node->next().load(std::memory_order_relaxed)) {
          emplace_unchecked(*node);
        }
      } else if constexpr (pf::adapters::ForwardIterable_c<T>) {
        for (auto* node = other.m_queue.front_node(); node != nullptr;
             node = node->next()) {
          emplace_unchecked(*node);
        }
      } else {
        for (auto* node = other.m_queue.front_node(); node != nullptr;
             node = node->next()) {
          emplace_unchecked(node->val);
        }
      }
    } catch (...) {
      clear();
      throw;
    }
  }

  /**
   *@brief as copy_from_, but the values are moved out of @p other, its nodes
   *  and its resource are left alone
   */
  template <typename OtherQueue>
  void
  move_from_(OtherQueue& other) {
    try {
      if constexpr (pf::adapters::AtomicForwardIterable_c<T>) {
        for (auto* node = other.m_queue.front_node(); node != nullptr;
             node = node->next().load(std::memory_order_relaxed)) {
          emplace_unchecked(std::move(*node));
        }
      } else if constexpr (pf::adapters::ForwardIterable_c<T>) {
        for (auto* node = other.m_queue.front_node(); node != nullptr;
             node = node->next()) {
          emplace_unchecked(std::move(*node));
        }
      } else {
        for (auto* node = other.m_queue.front_node(); node != nullptr;
             node = node->next()) {
          emplace_unchecked(std::move(node->val));
        }
      }
    } catch (...) {
      clear();
      throw;
    }
  }

  /**
   *@brief releases what this queue holds and replaces it with a copy of
   *  @p other, taken from this queue's own resource
   *
   *@note @p other must not be this queue, self assignment is handled by the
   *  callers that can be handed one
   */
  template <typename OtherQueue>
  void
  copy_assign_(const OtherQueue& other) {
    PF_REQUIRE_ASSUME(valid_(), "LLQueue: the queue has no memory resource");

    clear();
    copy_from_(other);
  }

  /**
   *@brief releases what this queue holds and replaces it with everything
   *  @p other holds, see move_other_into_
   */
  template <typename OtherQueue>
  void
  move_assign_(OtherQueue& other) {
    PF_REQUIRE_ASSUME(valid_(), "LLQueue: the queue has no memory resource");

    clear();
    move_other_into_(other);
  }

  /**
   *@brief moves everything @p other holds into this queue
   *
   * When this queue's resource can free what @p other's resource allocated,
   * i.e. the two are interoperable, the whole node chain is taken over as is
   * and nothing is allocated, @p other is left empty. Otherwise the values are
   * moved one by one into nodes taken from this queue's own resource, which
   * leaves @p other holding its nodes and its resource.
   *
   *@note safe to call from a constructor body, whatever was built is released
   *  before any exception is let through
   */
  template <typename OtherQueue>
  void
  move_other_into_(OtherQueue& other) {
    if (!other.empty() && mem::is_interoperable_resource(m_resource, other.resource())) {
      PF_REQUIRE_ASSUME(valid_(), "LLQueue: the queue has no memory resource");

      // hand what we hold back to our own resource first, the chain and the
      // resource then travel together as they were
      clear();
      m_queue = std::move(other.m_queue);
      return;
    }

    move_from_(other);
  }

  void
  check_resource_() PF_NOEXCEPT {
    if constexpr (mem::NullableResource_c<Resource>) {
      PF_REQUIRE(!m_resource.is_null(), "LLQueue: null memory resource");
    }
  }

  [[nodiscard]] static Buffer
  node_buffer_(Node* node) PF_NOEXCEPT {
    return Buffer::from_type(node);
  }

  /** a resource that reports itself null cannot be used, nor can the queue be */
  [[nodiscard]] bool
  valid_() const PF_NOEXCEPT {
    if constexpr (mem::NullableResource_c<Resource>) {
      return !m_resource.is_null();
    }
    return true;
  }

  /** the structure, it owns no memory, every node in it came from m_resource */
  adapter_type m_queue;
  /**
   * owned by value, what it allocates from must outlive the queue
   *
   * @note no_unique_address lets an empty resource, a mem::ResourceRef for
   *  instance, share its address with another member rather than costing a
   *  byte of its own
   */
  [[no_unique_address]] Resource m_resource;
};

} // namespace pf::containers
