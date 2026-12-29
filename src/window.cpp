// SPDX-License-Identifier: MIT
#include <nvn2maleoon/window.hpp>
#include <atomic>
#include <cmath>
#include <unordered_set>

namespace nvn2maleoon::api {
namespace {
using queue_detail::WindowAccess;

template<class Callback, class... Args>
Status invokeHost(Callback callback, Args&&... args) noexcept {
    try {
        return callback(std::forward<Args>(args)...);
    } catch (...) {
        return NX_MLN_DRIVER_ERROR;
    }
}

bool validHost(const WindowHost& host) {
    return host.acquire && host.present && host.release;
}
bool sameTarget(const WindowTexture& a, const WindowTexture& b) {
    return a.color == b.color && a.width == b.width && a.height == b.height;
}
Status checkTextures(const WindowTextures& textures, std::size_t active) {
    if (textures.empty() || active > textures.size()) return NX_MLN_BAD_ARGUMENT;
    const auto& first = textures.front();
    if (!first.width || !first.height) return NX_MLN_BAD_ARGUMENT;
    try {
        std::unordered_set<std::uint64_t> serials;
        for (const auto& texture : textures) {
            if (!texture.color || texture.width != first.width || texture.height != first.height ||
                !serials.insert(texture.color).second) return NX_MLN_BAD_ARGUMENT;
        }
    } catch (const std::bad_alloc&) {
        return NX_MLN_NO_MEMORY;
    }
    return NX_MLN_OK;
}
bool validCrop(const WindowCrop& crop, const WindowTexture& target) {
    return crop.width && crop.height && crop.x < target.width && crop.y < target.height &&
           crop.width <= target.width - crop.x && crop.height <= target.height - crop.y;
}
bool validContent(const WindowHdrContentMetadata& m) {
    return !m || (m->maxFrameAverageLightLevel &&
                  m->maxContentLightLevel >= m->maxFrameAverageLightLevel);
}
bool validDisplay(const WindowHdrDisplayMetadata& m) {
    if (!m) return true;
    if (!std::isfinite(m->minLuminance) || !std::isfinite(m->maxLuminance) ||
        m->minLuminance < 0 || m->maxLuminance <= m->minLuminance) return false;
    for (std::size_t i = 0; i < m->primaries.size(); i += 2) {
        const float x = m->primaries[i], y = m->primaries[i + 1];
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || y <= 0 || x + y > 1)
            return false;
    }
    return true;
}
bool needsValidation(const WindowSettings& settings) {
    return settings.presentInterval != 1 || settings.colorSpace != WindowColorSpace::hostDefault ||
           settings.content || settings.display;
}
Status stage(WindowBuilder& builder, const WindowSettings& next) {
    if (next.colorSpace > WindowColorSpace::hdr10Pq || !validContent(next.content) ||
        !validDisplay(next.display)) return NX_MLN_BAD_ARGUMENT;
    if (validHost(builder.host) && !builder.host.validate && needsValidation(next))
        return NX_MLN_UNSUPPORTED;
    builder.settings = next;
    return NX_MLN_OK;
}
} // namespace

struct WindowContext {
    enum class Phase { idle, acquired, returning };
    const Device device;
    const WindowHost host;
    const WindowTextures textures;
    std::size_t active;
    WindowSettings settings;
    std::atomic_flag inUse = ATOMIC_FLAG_INIT;
    bool retired{};
    std::string label;

    Phase phase{Phase::idle};
    WindowTexture selected{};
    std::size_t index{};
    bool presentationRequested{}, presented{};
    Status outcome{NX_MLN_OK};

    WindowContext(Device owner, const WindowBuilder& b)
        : device(std::move(owner)), host(b.host), textures(b.textures),
          active(b.active ? b.active : textures.size()), settings(b.settings) {
        const auto& target = textures.front();
        auto& crop = settings.crop;
        if (!crop.x && !crop.y && !crop.width && !crop.height)
            crop = {0, 0, target.width, target.height};
    }

    Status configure(const WindowSettings& next) {
        if (phase != Phase::idle) return NX_MLN_BUSY;
        const auto& target = textures.front();
        if (!validCrop(next.crop, target) || next.colorSpace > WindowColorSpace::hdr10Pq ||
            !validContent(next.content) || !validDisplay(next.display)) return NX_MLN_BAD_ARGUMENT;
        if (host.validate) {
            const auto rc = invokeHost(host.validate, host.user, next);
            if (rc != NX_MLN_OK) return rc;
        } else if (needsValidation(next) || next.crop.width != target.width ||
                   next.crop.height != target.height) {
            return NX_MLN_UNSUPPORTED;
        }
        settings = next;
        return NX_MLN_OK;
    }

    // A failed release retains the lease and blocks submission. Retrying this
    // step never calls present again, even if the first handoff failed.
    Status giveBack(WindowAccess& queue) {
        const auto ready = queue.beginReturn();
        if (ready != NX_MLN_OK) return ready;
        phase = Phase::returning;
        const auto rc = invokeHost(host.release, host.user, selected, presented);
        if (rc != NX_MLN_OK) return rc;
        queue.detach();
        phase = Phase::idle;
        selected = {};
        presentationRequested = presented = false;
        outcome = NX_MLN_OK;
        return NX_MLN_OK;
    }

    Status acquire(const Window& self, const Queue* specified, std::uint64_t timeoutNs,
                   std::size_t& out) {
        if (phase != Phase::idle) return NX_MLN_BUSY;
        WindowAccess queue(device, specified);
        const auto available = queue.available();
        if (available != NX_MLN_OK) return available;
        WindowTexture chosen{};
        const auto rc = invokeHost(host.acquire, host.user, textures.data(), active, timeoutNs, chosen);
        if (rc != NX_MLN_OK) return rc;
        selected = chosen;
        index = 0;
        while (index < active && !sameTarget(selected, textures[index])) ++index;
        if (index == active) {
            // The host reported an acquisition outside the active set. Return
            // exactly what it supplied, without indexing that invalid target.
            queue.attach(self, 0, 0, 0);
            outcome = NX_MLN_BAD_ARGUMENT;
            const auto returned = giveBack(queue);
            return returned == NX_MLN_OK ? NX_MLN_BAD_ARGUMENT : returned;
        }
        queue.attach(self, selected.color, selected.width, selected.height);
        phase = Phase::acquired;
        out = index;
        return NX_MLN_OK;
    }

    Status present(const Queue& owner, std::size_t requested, std::uint64_t timeoutNs) {
        if (phase == Phase::idle) return NX_MLN_BAD_STATE;
        if (phase == Phase::returning && !presentationRequested) return NX_MLN_BAD_STATE;
        if (requested != index || requested >= active) return NX_MLN_BAD_ARGUMENT;
        WindowAccess queue(device, &owner);
        if (queue.status() != NX_MLN_OK) return queue.status();
        if (queue.current().get() != this) return NX_MLN_BAD_ARGUMENT;
        if (phase == Phase::acquired) {
            std::uint64_t ticket{};
            bool terminal{};
            const auto rc = queue.complete(timeoutNs, ticket, terminal);
            if (!terminal) return rc;
            presentationRequested = true;
            outcome = rc;
            if (rc == NX_MLN_OK) {
                const WindowPresentation frame{selected, index, ticket, settings};
                outcome = invokeHost(host.present, host.user, frame);
                presented = outcome == NX_MLN_OK;
            }
        }
        const auto result = outcome;
        const auto returned = giveBack(queue);
        return returned == NX_MLN_OK ? result : returned;
    }

    Status discard() {
        if (phase == Phase::idle) return NX_MLN_BAD_STATE;
        WindowAccess queue(device, nullptr);
        if (queue.status() != NX_MLN_OK) return queue.status();
        if (queue.current().get() != this) return NX_MLN_BAD_STATE;
        return giveBack(queue);
    }
};

namespace {
struct WindowGuard {
    const Window value;
    Status status{NX_MLN_BAD_STATE};
    explicit WindowGuard(const Window& window) : value(window) {
        if (!value) return;
        if (value->inUse.test_and_set(std::memory_order_acquire)) {
            status = NX_MLN_BUSY;
            return;
        }
        if (value->retired) value->inUse.clear(std::memory_order_release);
        else status = NX_MLN_OK;
    }
    WindowGuard(const WindowGuard&) = delete;
    WindowGuard& operator=(const WindowGuard&) = delete;
    ~WindowGuard() {
        if (status == NX_MLN_OK) value->inUse.clear(std::memory_order_release);
    }
    WindowContext* operator->() const noexcept { return value.get(); }
};

template<class T>
Status setOption(const Window& window, T WindowSettings::* field, const T& value) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    WindowSettings next = access->settings;
    next.*field = value;
    return access->configure(next);
}
template<class T>
Status getOption(const Window& window, T WindowSettings::* field, T& out) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    out = access->settings.*field;
    return NX_MLN_OK;
}
} // namespace
Status nvnWindowBuilderSetDefaults(WindowBuilder& builder) {
    builder = {};
    return NX_MLN_OK;
}
Status nvnWindowBuilderSetDevice(WindowBuilder& builder, const Device& device) {
    if (!device) return NX_MLN_BAD_ARGUMENT;
    builder.device = device;
    return NX_MLN_OK;
}
Status nvnWindowBuilderSetNativeWindow(WindowBuilder& builder, const WindowHost& host) {
    if (!validHost(host)) return NX_MLN_BAD_ARGUMENT;
    if (!host.validate && needsValidation(builder.settings)) return NX_MLN_UNSUPPORTED;
    builder.host = host;
    return NX_MLN_OK;
}
Status nvnWindowBuilderSetTextures(WindowBuilder& builder, const WindowTextures& textures) {
    const auto rc = checkTextures(textures, builder.active);
    if (rc != NX_MLN_OK) return rc;
    try {
        WindowTextures copy = textures;
        builder.textures.swap(copy);
    } catch (const std::bad_alloc&) {
        return NX_MLN_NO_MEMORY;
    }
    return NX_MLN_OK;
}
Status nvnWindowBuilderSetPresentInterval(WindowBuilder& builder, std::uint32_t interval) {
    auto next = builder.settings;
    next.presentInterval = interval;
    return stage(builder, next);
}
Status nvnWindowBuilderSetNumActiveTextures(WindowBuilder& builder, std::size_t count) {
    if (!count || count > builder.textures.size()) return NX_MLN_BAD_ARGUMENT;
    builder.active = count;
    return NX_MLN_OK;
}
Status nvnWindowBuilderSetColorSpace(WindowBuilder& builder, WindowColorSpace colorSpace) {
    auto next = builder.settings;
    next.colorSpace = colorSpace;
    return stage(builder, next);
}
Status nvnWindowBuilderSetHdrContentMetadata(WindowBuilder& builder, const WindowHdrContentMetadata& value) {
    auto next = builder.settings;
    next.content = value;
    return stage(builder, next);
}
Status nvnWindowBuilderSetHdrDisplayMetadata(WindowBuilder& builder, const WindowHdrDisplayMetadata& value) {
    auto next = builder.settings;
    next.display = value;
    return stage(builder, next);
}
Status nvnWindowBuilderGetDevice(const WindowBuilder& builder, Device& out) {
    auto device = builder.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    out = std::move(device);
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetNativeWindow(const WindowBuilder& builder, WindowHost& out) {
    if (!validHost(builder.host)) return NX_MLN_BAD_STATE;
    out = builder.host;
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetNumTextures(const WindowBuilder& builder, std::size_t& out) {
    out = builder.textures.size();
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetTexture(const WindowBuilder& builder, std::size_t index, WindowTexture& out) {
    if (index >= builder.textures.size()) return NX_MLN_BAD_ARGUMENT;
    out = builder.textures[index];
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetPresentInterval(const WindowBuilder& builder, std::uint32_t& out) {
    out = builder.settings.presentInterval;
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetNumActiveTextures(const WindowBuilder& builder, std::size_t& out) {
    if (builder.active > builder.textures.size()) return NX_MLN_BAD_ARGUMENT;
    out = builder.active ? builder.active : builder.textures.size();
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetColorSpace(const WindowBuilder& builder, WindowColorSpace& out) {
    if (builder.settings.colorSpace > WindowColorSpace::hdr10Pq) return NX_MLN_BAD_ARGUMENT;
    out = builder.settings.colorSpace;
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetHdrContentMetadata(const WindowBuilder& builder, WindowHdrContentMetadata& out) {
    if (!validContent(builder.settings.content)) return NX_MLN_BAD_ARGUMENT;
    out = builder.settings.content;
    return NX_MLN_OK;
}
Status nvnWindowBuilderGetHdrDisplayMetadata(const WindowBuilder& builder, WindowHdrDisplayMetadata& out) {
    if (!validDisplay(builder.settings.display)) return NX_MLN_BAD_ARGUMENT;
    out = builder.settings.display;
    return NX_MLN_OK;
}

Status nvnWindowInitialize(Window& out, const WindowBuilder& builder) {
    if (out) return NX_MLN_BAD_STATE;
    auto device = builder.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    if (!validHost(builder.host)) return NX_MLN_BAD_ARGUMENT;
    const auto checked = checkTextures(builder.textures, builder.active);
    if (checked != NX_MLN_OK) return checked;
    Window window;
    auto rc = detail::create(window, std::move(device), builder);
    if (rc != NX_MLN_OK) return rc;
    rc = window->configure(window->settings);
    if (rc != NX_MLN_OK) return rc;
    if (out) return NX_MLN_BAD_STATE;
    out = std::move(window);
    return NX_MLN_OK;
}
Status nvnWindowFinalize(Window& window) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    const bool holding = access->phase != WindowContext::Phase::idle;
    // The caller, this guard and (while acquired) the exact owning queue.
    if (access.value.use_count() != (holding ? 3 : 2)) return NX_MLN_BUSY;
    if (holding) {
        const auto rc = access->discard();
        if (rc != NX_MLN_OK) return rc;
    }
    access->retired = true;
    if (window == access.value) window.reset();
    return NX_MLN_OK;
}
Status nvnWindowSetDebugLabel(const Window& window, std::string_view text) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    return detail::label(access.value, text);
}
Status nvnWindowGetNativeWindow(const Window& window, WindowHost& out) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    out = access->host;
    return NX_MLN_OK;
}
Status nvnWindowGetNumTextures(const Window& window, std::size_t& out) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    out = access->textures.size();
    return NX_MLN_OK;
}
Status nvnWindowSetNumActiveTextures(const Window& window, std::size_t count) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    if (access->phase != WindowContext::Phase::idle) return NX_MLN_BUSY;
    if (!count || count > access->textures.size()) return NX_MLN_BAD_ARGUMENT;
    access->active = count;
    return NX_MLN_OK;
}
Status nvnWindowGetNumActiveTextures(const Window& window, std::size_t& out) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    out = access->active;
    return NX_MLN_OK;
}
Status nvnWindowSetPresentInterval(const Window& window, std::uint32_t interval) {
    return setOption(window, &WindowSettings::presentInterval, interval);
}
Status nvnWindowGetPresentInterval(const Window& window, std::uint32_t& out) {
    return getOption(window, &WindowSettings::presentInterval, out);
}
Status nvnWindowSetCrop(const Window& window, WindowCrop crop) {
    return setOption(window, &WindowSettings::crop, crop);
}
Status nvnWindowGetCrop(const Window& window, WindowCrop& out) {
    return getOption(window, &WindowSettings::crop, out);
}
Status nvnWindowSetHdrContentMetadata(const Window& window, const WindowHdrContentMetadata& value) {
    return setOption(window, &WindowSettings::content, value);
}
Status nvnWindowGetHdrContentMetadata(const Window& window, WindowHdrContentMetadata& out) {
    return getOption(window, &WindowSettings::content, out);
}
Status nvnWindowSetHdrDisplayMetadata(const Window& window, const WindowHdrDisplayMetadata& value) {
    return setOption(window, &WindowSettings::display, value);
}
Status nvnWindowGetHdrDisplayMetadata(const Window& window, WindowHdrDisplayMetadata& out) {
    return getOption(window, &WindowSettings::display, out);
}
Status nvnWindowAcquireTexture(const Window& window, std::uint64_t timeoutNs, std::size_t& index) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    return access->acquire(access.value, nullptr, timeoutNs, index);
}
Status nvnQueueAcquireTexture(const Queue& queue, const Window& window, std::uint64_t timeoutNs,
                              std::size_t& index) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    return access->acquire(access.value, &queue, timeoutNs, index);
}
Status nvnQueuePresentTexture(const Queue& queue, const Window& window, std::size_t index,
                              std::uint64_t timeoutNs) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    return access->present(queue, index, timeoutNs);
}
Status releaseWindowTexture(const Window& window) {
    WindowGuard access(window);
    if (access.status != NX_MLN_OK) return access.status;
    return access->discard();
}
Status recoverAcquiredWindow(const Queue& queue, Window& out) {
    if (out) return NX_MLN_BAD_STATE;
    WindowAccess access({}, &queue);
    if (access.status() != NX_MLN_OK) return access.status();
    auto acquired = access.current();
    if (!acquired) return NX_MLN_BAD_STATE;
    out = std::move(acquired);
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::api
