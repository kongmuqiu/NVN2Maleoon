// SPDX-License-Identifier: MIT
#pragma once

#include <nvn2maleoon/commands.hpp>
#include <nvn2maleoon/device.hpp>
#include <cstdint>

namespace nvn2maleoon::api {

struct QueueBuilder {
    std::weak_ptr<const DeviceContext> device;
    std::uint32_t flags{};
};

struct QueueContext;
struct SyncContext;
using Queue = std::shared_ptr<QueueContext>;
using Sync = std::shared_ptr<SyncContext>;

Status nvnQueueBuilderSetDefaults(QueueBuilder&);
Status nvnQueueBuilderSetDevice(QueueBuilder&, const Device&);
Status nvnQueueBuilderSetFlags(QueueBuilder&, std::uint32_t flags);
Status nvnQueueBuilderGetDevice(const QueueBuilder&, Device& out);
Status nvnQueueBuilderGetFlags(const QueueBuilder&, std::uint32_t& out);

// One live queue per Backend object. The host must keep the backend alive
// and route all work on its underlying queue through this owner.
Status nvnQueueInitialize(Queue&, const QueueBuilder&);
Status nvnQueueFinalize(Queue&);
Status nvnQueueSetDebugLabel(const Queue&, std::string_view);
// Only successful submission changes the caller's output ticket.
Status nvnQueueSubmitCommands(const Queue&, const CommandBuffer&, std::uint64_t& ticket);
// Zero timeout polls. A nonterminal failure keeps the original ticket pending.
Status nvnQueueFinish(const Queue&, std::uint64_t timeoutNs);
// Submit is eager. Flush performs a nonblocking completion poll.
Status nvnQueueFlush(const Queue&);
// Read the most recent submission or active wait result without consuming it.
Status nvnQueueGetError(const Queue&, Status& out);

Status nvnSyncInitialize(Sync&, const Device&);
Status nvnSyncFinalize(Sync&);
Status nvnSyncSetDebugLabel(const Sync&, std::string_view);
// Fence the current outstanding submission. Several syncs can share it.
Status nvnQueueFenceSync(const Queue&, const Sync&);
Status nvnSyncWait(const Sync&, std::uint64_t timeoutNs);
// Host wait on a fence of this exact queue. No GPU wait command is inserted.
Status nvnQueueWaitSync(const Queue&, const Sync&, std::uint64_t timeoutNs);

struct WindowContext;
namespace queue_detail {
// Internal queue/window bridge. Holds the same non-reentrant access guard
// as submit and finish, including while the host owns a callback.
class WindowAccess {
    Queue owner_;
    Status status_{NX_MLN_BAD_STATE};
public:
    WindowAccess(const Device& expected, const Queue* specified);
    WindowAccess(const WindowAccess&) = delete;
    WindowAccess& operator=(const WindowAccess&) = delete;
    ~WindowAccess();
    Status status() const noexcept { return status_; }
    Status available() const noexcept;
    std::shared_ptr<WindowContext> current() const noexcept;
private:
    friend struct ::nvn2maleoon::api::WindowContext;
    void attach(const std::shared_ptr<WindowContext>&, std::uint64_t color,
                std::uint32_t width, std::uint32_t height);
    Status complete(std::uint64_t timeoutNs, std::uint64_t& ticket, bool& terminal);
    Status beginReturn() noexcept;
    void detach();
};
} // namespace queue_detail

} // namespace nvn2maleoon::api
