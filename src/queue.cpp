// SPDX-License-Identifier: MIT
#include <nvn2maleoon/queue.hpp>
#include <atomic>
#include <map>
#include <mutex>

namespace nvn2maleoon::api {
namespace queue_detail {
struct Submission {
    std::weak_ptr<QueueContext> owner;
    std::uint64_t ticket{};
    // BUSY is a private pending marker. Publish only terminal observations.
    std::atomic<Status> terminal{NX_MLN_BUSY};
};
struct Context {
    const Device device;
    std::atomic_flag active = ATOMIC_FLAG_INIT;
    bool retired{};
    std::string label;
    explicit Context(Device owner) : device(std::move(owner)) {}
};
} // namespace queue_detail

struct QueueContext : queue_detail::Context {
    using Context::Context;
    std::shared_ptr<queue_detail::Submission> pending;
    Status last{NX_MLN_OK};
    struct Frame {
        std::shared_ptr<WindowContext> window;
        std::uint64_t color{}, ticket{};
        std::uint32_t width{}, height{};
        bool submitted{}, accepted{};
    } frame{};
};
struct SyncContext : queue_detail::Context {
    using Context::Context;
    std::shared_ptr<queue_detail::Submission> fence;
};

namespace {
using queue_detail::Submission;

// A backend callback may call the public API or reset the caller's handle.
// Pin the context across the callback. Reject reentry without blocking.
template<class T>
struct Access {
    const std::shared_ptr<T> value;
    const Status status;
    static Status enter(const std::shared_ptr<T>& object) noexcept {
        if (!object) return NX_MLN_BAD_STATE;
        if (object->active.test_and_set(std::memory_order_acquire)) return NX_MLN_BUSY;
        if (!object->retired) return NX_MLN_OK;
        object->active.clear(std::memory_order_release);
        return NX_MLN_BAD_STATE;
    }
    explicit Access(const std::shared_ptr<T>& handle) : value(handle), status(enter(value)) {}
    Access(const Access&) = delete;
    Access& operator=(const Access&) = delete;
    ~Access() {
        if (status == NX_MLN_OK) value->active.clear(std::memory_order_release);
    }
    T* operator->() const noexcept { return value.get(); }
};

struct Slot {
    std::weak_ptr<QueueContext> owner;
    Queue inFlight;
};
struct Registry {
    std::mutex mutex;
    std::map<Backend*, Slot> slots;
};
Registry& registry() {
    static Registry value;
    return value;
}

// Never keep the registry mutex across a backend call. The slot is created
// before any work can be submitted, so retaining a ticket cannot allocate.
void retainPending(const Queue& queue, bool retain) {
    auto& table = registry();
    const std::lock_guard<std::mutex> lock(table.mutex);
    auto& slot = table.slots.at(&queue->device->backend);
    if (retain || queue->frame.window) slot.inFlight = queue;
    else slot.inFlight.reset();
}

Status observe(const Queue& queue, std::shared_ptr<Submission> record,
               std::uint64_t timeoutNs) {
    const Status prior = record->terminal.load(std::memory_order_acquire);
    if (prior != NX_MLN_BUSY) return prior;
    if (record != queue->pending) return NX_MLN_BAD_STATE;

    Status rc;
    try {
        rc = queue->device->backend.wait(record->ticket, timeoutNs);
    } catch (...) {
        rc = NX_MLN_DRIVER_ERROR;
    }
    // An invalid success ticket cannot establish completion. A lost device
    // is the only unambiguous terminal observation for that broken backend.
    if (!record->ticket && rc != NX_MLN_DEVICE_LOST) rc = NX_MLN_DRIVER_ERROR;
    queue->last = rc;
    if (rc == NX_MLN_OK || rc == NX_MLN_WRITEBACK_FAILED || rc == NX_MLN_DEVICE_LOST) {
        record->terminal.store(rc, std::memory_order_release);
        queue->pending.reset();
        retainPending(queue, false);
    }
    return rc;
}
} // namespace

Status nvnQueueBuilderSetDefaults(QueueBuilder& builder) {
    builder = {};
    return NX_MLN_OK;
}
Status nvnQueueBuilderSetDevice(QueueBuilder& builder, const Device& device) {
    if (!device) return NX_MLN_BAD_ARGUMENT;
    builder.device = device;
    return NX_MLN_OK;
}
Status nvnQueueBuilderSetFlags(QueueBuilder& builder, std::uint32_t flags) {
    if (flags) return NX_MLN_UNSUPPORTED;
    builder.flags = flags;
    return NX_MLN_OK;
}
Status nvnQueueBuilderGetDevice(const QueueBuilder& builder, Device& out) {
    auto owner = builder.device.lock();
    if (!owner) return NX_MLN_BAD_STATE;
    out = std::move(owner);
    return NX_MLN_OK;
}
Status nvnQueueBuilderGetFlags(const QueueBuilder& builder, std::uint32_t& out) {
    if (builder.flags) return NX_MLN_UNSUPPORTED;
    out = builder.flags;
    return NX_MLN_OK;
}

Status nvnQueueInitialize(Queue& out, const QueueBuilder& builder) {
    if (out) return NX_MLN_BAD_STATE;
    auto device = builder.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    if (builder.flags) return NX_MLN_UNSUPPORTED;
    auto& table = registry();
    const std::lock_guard<std::mutex> lock(table.mutex);
    // Idle queues that were reset directly leave only a weak registration.
    for (auto it = table.slots.begin(); it != table.slots.end();) {
        if (it->second.owner.expired()) it = table.slots.erase(it);
        else ++it;
    }
    auto* key = &device->backend;
    const auto existing = table.slots.find(key);
    if (existing != table.slots.end()) {
        const auto& retained = existing->second.inFlight;
        // The caller lost its last reference. Recover that very queue and
        // ticket, exclusively through the original device, without resubmitting.
        if (retained && retained.use_count() == 1 && retained->device == device) {
            out = retained;
            return NX_MLN_OK;
        }
        return NX_MLN_BUSY;
    }
    Queue queue;
    const auto rc = detail::create(queue, std::move(device));
    if (rc != NX_MLN_OK) return rc;
    try {
        table.slots.emplace(key, Slot{queue, {}});
    } catch (const std::bad_alloc&) {
        return NX_MLN_NO_MEMORY;
    }
    out = std::move(queue);
    return NX_MLN_OK;
}

Status nvnQueueFinalize(Queue& queue) {
    Access<QueueContext> access(queue);
    if (access.status != NX_MLN_OK) return access.status;
    if (access->pending || access->frame.window || access.value.use_count() != 2) return NX_MLN_BUSY;
    auto& table = registry();
    const std::lock_guard<std::mutex> lock(table.mutex);
    table.slots.erase(&access->device->backend);
    access->retired = true;
    queue.reset();
    return NX_MLN_OK;
}

Status nvnQueueSetDebugLabel(const Queue& queue, std::string_view text) {
    Access<QueueContext> access(queue);
    if (access.status != NX_MLN_OK) return access.status;
    return detail::label(access.value, text);
}
Status nvnQueueGetError(const Queue& queue, Status& out) {
    Access<QueueContext> access(queue);
    if (access.status != NX_MLN_OK) return access.status;
    out = access->last;
    return NX_MLN_OK;
}
Status nvnQueueSubmitCommands(const Queue& queue, const CommandBuffer& commands, std::uint64_t& ticket) {
    Access<QueueContext> access(queue);
    if (access.status != NX_MLN_OK) return access.status;
    if (access->pending) return NX_MLN_BUSY;
    if (access->last == NX_MLN_DEVICE_LOST) return NX_MLN_DEVICE_LOST;
    auto& frame = access->frame;
    if (frame.window) {
        if (frame.submitted || !frame.color) return NX_MLN_BUSY;
        const auto& target = commands.targetPass();
        if (target.color != frame.color || target.width != frame.width || target.height != frame.height)
            return NX_MLN_BAD_ARGUMENT;
    }

    std::shared_ptr<Submission> record;
    const auto created = detail::create(record);
    if (created != NX_MLN_OK) return access->last = created;
    record->owner = access.value;
    if (!commands.accepts(access->device)) return NX_MLN_BAD_ARGUMENT;
    // Backend callbacks may reenter the host and reset a source recording.
    // Allocate the snapshot and all bookkeeping before commit can succeed.
    CommandBuffer snapshot;
    try {
        snapshot = commands;
    } catch (const std::bad_alloc&) {
        return access->last = NX_MLN_NO_MEMORY;
    }

    auto& backend = access->device->backend;
    Status rc;
    try {
        rc = snapshot.submit(backend, record->ticket);
    } catch (...) {
        // A throwing backend must publish a ticket before accepting work.
        // If it did, preserve that work for Finish even though Submit failed.
        if (!record->ticket) backend.cancel();
        rc = NX_MLN_DRIVER_ERROR;
    }
    if (rc == NX_MLN_OK || record->ticket) {
        access->pending = record;
        retainPending(access.value, true);
        if (!record->ticket) rc = NX_MLN_DRIVER_ERROR;
        if (rc == NX_MLN_OK) ticket = record->ticket;
        if (frame.window) {
            frame.submitted = true;
            frame.accepted = rc == NX_MLN_OK;
            frame.ticket = record->ticket;
        }
    }
    access->last = rc;
    return rc;
}
Status nvnQueueFinish(const Queue& queue, std::uint64_t timeoutNs) {
    Access<QueueContext> access(queue);
    if (access.status != NX_MLN_OK) return access.status;
    if (!access->pending) return access->last;
    return observe(access.value, access->pending, timeoutNs);
}

Status nvnQueueFlush(const Queue& queue) {
    return nvnQueueFinish(queue, 0);
}

Status nvnSyncInitialize(Sync& out, const Device& device) {
    if (!device) return NX_MLN_BAD_ARGUMENT;
    return detail::create(out, device);
}
Status nvnSyncFinalize(Sync& sync) {
    Access<SyncContext> access(sync);
    if (access.status != NX_MLN_OK) return access.status;
    if (access.value.use_count() != 2) return NX_MLN_BUSY;
    if (access->fence && access->fence->terminal.load(std::memory_order_acquire) == NX_MLN_BUSY)
        return NX_MLN_BUSY;
    access->retired = true;
    sync.reset();
    return NX_MLN_OK;
}
Status nvnSyncSetDebugLabel(const Sync& sync, std::string_view text) {
    Access<SyncContext> access(sync);
    if (access.status != NX_MLN_OK) return access.status;
    return detail::label(access.value, text);
}
Status nvnQueueFenceSync(const Queue& queue, const Sync& sync) {
    Access<QueueContext> q(queue);
    if (q.status != NX_MLN_OK) return q.status;
    Access<SyncContext> s(sync);
    if (s.status != NX_MLN_OK) return s.status;
    if (q->device != s->device) return NX_MLN_BAD_ARGUMENT;
    if (s->fence) {
        if (s->fence->owner.lock() != q.value) return NX_MLN_BAD_ARGUMENT;
        if (s->fence->terminal.load(std::memory_order_acquire) == NX_MLN_BUSY) return NX_MLN_BUSY;
    }
    if (!q->pending || !q->pending->ticket) return NX_MLN_BAD_STATE;
    s->fence = q->pending;
    return NX_MLN_OK;
}
Status nvnSyncWait(const Sync& sync, std::uint64_t timeoutNs) {
    Access<SyncContext> s(sync);
    if (s.status != NX_MLN_OK) return s.status;
    if (!s->fence) return NX_MLN_BAD_STATE;
    const auto terminal = s->fence->terminal.load(std::memory_order_acquire);
    if (terminal != NX_MLN_BUSY) return terminal;
    Access<QueueContext> q(s->fence->owner.lock());
    if (q.status != NX_MLN_OK) {
        // The queue may have finished and been finalized since the first load.
        const auto now = s->fence->terminal.load(std::memory_order_acquire);
        return now == NX_MLN_BUSY ? q.status : now;
    }
    return observe(q.value, s->fence, timeoutNs);
}
Status nvnQueueWaitSync(const Queue& queue, const Sync& sync, std::uint64_t timeoutNs) {
    Access<QueueContext> q(queue);
    if (q.status != NX_MLN_OK) return q.status;
    Access<SyncContext> s(sync);
    if (s.status != NX_MLN_OK) return s.status;
    if (s->device != q->device) return NX_MLN_BAD_ARGUMENT;
    if (!s->fence) return NX_MLN_BAD_STATE;
    if (s->fence->owner.lock() != q.value) return NX_MLN_BAD_ARGUMENT;
    return observe(q.value, s->fence, timeoutNs);
}
namespace queue_detail {
WindowAccess::WindowAccess(const Device& expected, const Queue* specified) {
    if (specified) owner_ = *specified;
    else if (expected) {
        auto& table = registry();
        const std::lock_guard<std::mutex> lock(table.mutex);
        const auto it = table.slots.find(&expected->backend);
        if (it != table.slots.end()) owner_ = it->second.owner.lock();
    }
    if (!owner_) return;
    if (expected && owner_->device != expected) {
        status_ = NX_MLN_BAD_ARGUMENT;
        return;
    }
    status_ = Access<QueueContext>::enter(owner_);
}
WindowAccess::~WindowAccess() {
    if (status_ == NX_MLN_OK) owner_->active.clear(std::memory_order_release);
}
Status WindowAccess::available() const noexcept {
    if (status_ != NX_MLN_OK) return status_;
    if (owner_->pending || owner_->frame.window) return NX_MLN_BUSY;
    return owner_->last == NX_MLN_DEVICE_LOST ? NX_MLN_DEVICE_LOST : NX_MLN_OK;
}
std::shared_ptr<WindowContext> WindowAccess::current() const noexcept {
    return status_ == NX_MLN_OK ? owner_->frame.window : nullptr;
}
void WindowAccess::attach(const std::shared_ptr<WindowContext>& window, std::uint64_t color,
                          std::uint32_t width, std::uint32_t height) {
    owner_->frame = {window, color, 0, width, height, false, false};
    retainPending(owner_, true);
}
Status WindowAccess::complete(std::uint64_t timeoutNs, std::uint64_t& ticket, bool& terminal) {
    terminal = false;
    const auto& frame = owner_->frame;
    if (!frame.submitted) return NX_MLN_BAD_STATE;
    const auto rc = owner_->pending ? observe(owner_, owner_->pending, timeoutNs) : owner_->last;
    if (owner_->pending) return rc;
    terminal = true;
    if (rc != NX_MLN_OK) return rc;
    if (!frame.accepted || !frame.ticket) return NX_MLN_DRIVER_ERROR;
    ticket = frame.ticket;
    return NX_MLN_OK;
}
Status WindowAccess::beginReturn() noexcept {
    if (owner_->pending) return NX_MLN_BUSY;
    owner_->frame.color = 0;
    return NX_MLN_OK;
}
void WindowAccess::detach() {
    owner_->frame = {};
    retainPending(owner_, false);
}
} // namespace queue_detail

} // namespace nvn2maleoon::api
