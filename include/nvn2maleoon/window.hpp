// SPDX-License-Identifier: MIT
#pragma once

#include <nvn2maleoon/queue.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace nvn2maleoon::api {

struct WindowTexture {
    std::uint64_t color{};
    std::uint32_t width{}, height{};
};
using WindowTextures = std::vector<WindowTexture>;
struct WindowCrop {
    std::uint32_t x{}, y{}, width{}, height{};
};
enum class WindowColorSpace : std::uint32_t { hostDefault, srgb, displayP3, hdr10Pq };
struct WindowHdrContent {
    std::uint32_t maxContentLightLevel{}, maxFrameAverageLightLevel{};
};
struct WindowHdrDisplay {
    // Normalized CIE xy pairs in red, green, blue, white order.
    std::array<float, 8> primaries{};
    float minLuminance{}, maxLuminance{};
};
using WindowHdrContentMetadata = std::optional<WindowHdrContent>;
using WindowHdrDisplayMetadata = std::optional<WindowHdrDisplay>;
struct WindowSettings {
    std::uint32_t presentInterval{1};
    WindowCrop crop{};
    WindowColorSpace colorSpace{WindowColorSpace::hostDefault};
    WindowHdrContentMetadata content;
    WindowHdrDisplayMetadata display;
};
struct WindowPresentation {
    WindowTexture texture;
    std::size_t index{};
    std::uint64_t ticket{};
    WindowSettings settings;
};

// The host owns the surface and all target storage. One successful acquire
// must be paired with one successful release. A failed release is retryable.
// present is a single handoff attempt. Only OK transfers presentation to
// the host. Use release to poll asynchronous host-side retirement.
struct WindowHost {
    void* user{};
    Status (*acquire)(void*, const WindowTexture* active, std::size_t count,
                      std::uint64_t timeoutNs, WindowTexture& selected){};
    Status (*present)(void*, const WindowPresentation&){};
    Status (*release)(void*, const WindowTexture&, bool presented){};
    // Required for every non-default crop, interval, color space or HDR option.
    // Accept only options the host will honor when receiving the presentation.
    Status (*validate)(void*, const WindowSettings&){};
};
struct WindowBuilder {
    std::weak_ptr<const DeviceContext> device;
    WindowHost host{};
    WindowTextures textures;
    std::size_t active{}; // zero selects all configured targets
    WindowSettings settings{};
};
using Window = std::shared_ptr<WindowContext>;

Status nvnWindowBuilderSetDefaults(WindowBuilder&);
Status nvnWindowBuilderSetDevice(WindowBuilder&, const Device&);
Status nvnWindowBuilderSetNativeWindow(WindowBuilder&, const WindowHost&);
Status nvnWindowBuilderSetTextures(WindowBuilder&, const WindowTextures&);
Status nvnWindowBuilderSetPresentInterval(WindowBuilder&, std::uint32_t interval);
Status nvnWindowBuilderSetNumActiveTextures(WindowBuilder&, std::size_t count);
Status nvnWindowBuilderSetColorSpace(WindowBuilder&, WindowColorSpace);
Status nvnWindowBuilderSetHdrContentMetadata(WindowBuilder&, const WindowHdrContentMetadata&);
Status nvnWindowBuilderSetHdrDisplayMetadata(WindowBuilder&, const WindowHdrDisplayMetadata&);
Status nvnWindowBuilderGetDevice(const WindowBuilder&, Device& out);
Status nvnWindowBuilderGetNativeWindow(const WindowBuilder&, WindowHost& out);
Status nvnWindowBuilderGetNumTextures(const WindowBuilder&, std::size_t& out);
Status nvnWindowBuilderGetTexture(const WindowBuilder&, std::size_t index, WindowTexture& out);
Status nvnWindowBuilderGetPresentInterval(const WindowBuilder&, std::uint32_t& out);
Status nvnWindowBuilderGetNumActiveTextures(const WindowBuilder&, std::size_t& out);
Status nvnWindowBuilderGetColorSpace(const WindowBuilder&, WindowColorSpace& out);
Status nvnWindowBuilderGetHdrContentMetadata(const WindowBuilder&, WindowHdrContentMetadata& out);
Status nvnWindowBuilderGetHdrDisplayMetadata(const WindowBuilder&, WindowHdrDisplayMetadata& out);

Status nvnWindowInitialize(Window&, const WindowBuilder&);
Status nvnWindowFinalize(Window&);
Status nvnWindowSetDebugLabel(const Window&, std::string_view);
Status nvnWindowGetNativeWindow(const Window&, WindowHost& out);
Status nvnWindowGetNumTextures(const Window&, std::size_t& out);
Status nvnWindowSetNumActiveTextures(const Window&, std::size_t count);
Status nvnWindowGetNumActiveTextures(const Window&, std::size_t& out);
Status nvnWindowSetPresentInterval(const Window&, std::uint32_t interval);
Status nvnWindowGetPresentInterval(const Window&, std::uint32_t& out);
Status nvnWindowSetCrop(const Window&, WindowCrop);
Status nvnWindowGetCrop(const Window&, WindowCrop& out);
Status nvnWindowSetHdrContentMetadata(const Window&, const WindowHdrContentMetadata&);
Status nvnWindowGetHdrContentMetadata(const Window&, WindowHdrContentMetadata& out);
Status nvnWindowSetHdrDisplayMetadata(const Window&, const WindowHdrDisplayMetadata&);
Status nvnWindowGetHdrDisplayMetadata(const Window&, WindowHdrDisplayMetadata& out);

// Acquire chooses a configured target on the device's sole live queue.
// The explicit form verifies the queue before calling the host.
Status nvnWindowAcquireTexture(const Window&, std::uint64_t timeoutNs, std::size_t& index);
Status nvnQueueAcquireTexture(const Queue&, const Window&, std::uint64_t timeoutNs, std::size_t& index);
Status nvnQueuePresentTexture(const Queue&, const Window&, std::size_t index, std::uint64_t timeoutNs);

// Host helpers for discarding a lease or recovering an accidentally reset handle.
Status releaseWindowTexture(const Window&);
Status recoverAcquiredWindow(const Queue&, Window& out);

} // namespace nvn2maleoon::api
