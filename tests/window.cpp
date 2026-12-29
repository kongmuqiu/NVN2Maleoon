// SPDX-License-Identifier: MIT
#include <nvn2maleoon/window.hpp>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>

namespace {
using namespace nvn2maleoon::api;
using nvn2maleoon::Backend;
using nvn2maleoon::CommandBuffer;
using nvn2maleoon::NullBackend;
using nvn2maleoon::Status;
using Ticket = std::uint64_t;

std::size_t checks{}, callCount{};
std::array<std::string_view, 64> calls{};
void check(bool pass, const char* expression, int line) {
    ++checks;
    if (pass) return;
    std::fprintf(stderr, "window.cpp:%d check failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
}
#define CHECK(expr) check((expr), #expr, __LINE__)
void expect(Status actual, Status expected, const char* expression, int line) {
    if (actual != expected) {
        std::fprintf(stderr, "got %d, expected %d\n", int(actual), int(expected));
        check(false, expression, line);
    }
    ++checks;
    const std::string_view text{expression};
    const auto name = text.substr(0, text.find('('));
    if (actual != NX_MLN_OK || (name.substr(0, 9) != "nvnWindow" &&
        name != "nvnQueueAcquireTexture" && name != "nvnQueuePresentTexture")) return;
    for (std::size_t i = 0; i < callCount; ++i) if (calls[i] == name) return;
    CHECK(callCount < calls.size());
    calls[callCount++] = name;
}
#define EXPECT(call, result) expect((call), (result), #call, __LINE__)
#define OK(call) EXPECT(call, NX_MLN_OK)
#define BAD(call) EXPECT(call, NX_MLN_BAD_ARGUMENT)
#define INVALID_STATE(call) EXPECT(call, NX_MLN_BAD_STATE)
#define BUSY(call) EXPECT(call, NX_MLN_BUSY)
#define TIMEOUT(call) EXPECT(call, NX_MLN_TIMEOUT)
#define DRIVER_ERROR(call) EXPECT(call, NX_MLN_DRIVER_ERROR)
#define UNSUPPORTED(call) EXPECT(call, NX_MLN_UNSUPPORTED)

const WindowTextures images{{101, 640, 360}, {102, 640, 360}, {103, 640, 360}};
const WindowHdrContent light{1000, 400};
const WindowHdrDisplay display{{0.68f, 0.32f, 0.26f, 0.69f, 0.15f, 0.06f, 0.31f, 0.33f},
                               0.005f, 800.0f};

CommandBuffer recording(WindowTexture target) {
    CommandBuffer cmd;
    NxMlnTargetPass pass{};
    pass.color = target.color;
    pass.width = target.width;
    pass.height = target.height;
    OK(cmd.beginRecording(pass));
    OK(cmd.bindProgram(2));
    OK(cmd.bindVertexBuffer(3));
    OK(cmd.drawArrays(0, 3));
    OK(cmd.endRecording());
    return cmd;
}

struct Renderer final : Backend {
    NullBackend backend;
    unsigned begins{}, commits{}, waits{}, cancels{};
    Ticket waited{}, timeout{};
    Status waitResult{NX_MLN_OK}, commitResult{NX_MLN_OK};
    Status begin(const NxMlnTargetPass& pass) override {
        ++begins;
        return backend.begin(pass);
    }
    Status barrier() override { return backend.barrier(); }
    Status draw(const NxMlnDraw& draw, const NxMlnRasterState& raster, const NxMlnSeedBatch& batch) override {
        return backend.draw(draw, raster, batch);
    }
    Status commit(Ticket& ticket) override {
        ++commits;
        if (commitResult != NX_MLN_OK) return commitResult;
        return backend.commit(ticket);
    }
    void cancel() noexcept override {
        ++cancels;
        backend.cancel();
    }
    Status wait(Ticket ticket, Ticket timeoutNs) override {
        ++waits;
        waited = ticket;
        timeout = timeoutNs;
        return waitResult == NX_MLN_OK ? backend.wait(ticket, timeoutNs) : waitResult;
    }
};

struct Host {
    unsigned acquired{}, presented{}, released{}, validations{};
    std::size_t active{};
    Ticket timeout{};
    WindowTexture choice{images[0]}, returned{};
    WindowPresentation frame{};
    bool wasPresented{};
    Status acquireResult{NX_MLN_OK}, presentResult{NX_MLN_OK}, releaseResult{NX_MLN_OK};
    std::function<void()> onAcquire, onPresent, onRelease, onValidate;
    static Status acquire(void* user, const WindowTexture* targets, std::size_t count,
                          Ticket timeoutNs, WindowTexture& out) {
        auto& h = *static_cast<Host*>(user);
        ++h.acquired;
        CHECK(targets && count > 0 && count <= images.size());
        CHECK(targets[0].color == images[0].color);
        h.active = count;
        h.timeout = timeoutNs;
        if (h.onAcquire) h.onAcquire();
        out = h.choice;
        return h.acquireResult;
    }
    static Status present(void* user, const WindowPresentation& frame) {
        auto& h = *static_cast<Host*>(user);
        ++h.presented;
        h.frame = frame;
        if (h.onPresent) h.onPresent();
        return h.presentResult;
    }
    static Status release(void* user, const WindowTexture& target, bool presented) {
        auto& h = *static_cast<Host*>(user);
        ++h.released;
        h.returned = target;
        h.wasPresented = presented;
        if (h.onRelease) h.onRelease();
        return h.releaseResult;
    }
    static Status validate(void* user, const WindowSettings& settings) {
        auto& h = *static_cast<Host*>(user);
        ++h.validations;
        if (h.onValidate) h.onValidate();
        if (settings.presentInterval > 3 || settings.colorSpace == WindowColorSpace::displayP3)
            return NX_MLN_UNSUPPORTED;
        if ((settings.content || settings.display) && settings.colorSpace != WindowColorSpace::hdr10Pq)
            return NX_MLN_UNSUPPORTED;
        return NX_MLN_OK;
    }
    WindowHost callbacks() { return {this, acquire, present, release, validate}; }
};

struct Fixture {
    Renderer renderer;
    Host host;
    Device device;
    QueueBuilder qb{};
    Queue queue;
    WindowBuilder builder{};
    Window window;
    Fixture() {
        OK(nvnDeviceInitialize(device, {}, renderer));
        OK(nvnQueueBuilderSetDevice(qb, device));
        OK(nvnQueueInitialize(queue, qb));
        OK(nvnWindowBuilderSetDevice(builder, device));
        OK(nvnWindowBuilderSetNativeWindow(builder, host.callbacks()));
        OK(nvnWindowBuilderSetTextures(builder, images));
        OK(nvnWindowInitialize(window, builder));
    }
    ~Fixture() {
        if (window) OK(nvnWindowFinalize(window));
        if (queue) OK(nvnQueueFinalize(queue));
        OK(nvnDeviceFinalize(device));
    }
};

void testBuilder() {
    Host host;
    NullBackend backend;
    WindowBuilder b{};
    Window window;
    Device device, output;
    WindowHost native{};
    std::size_t count = 123;
    WindowTexture texture{};
    std::uint32_t interval = 99;
    WindowColorSpace space{};
    WindowHdrContentMetadata content;
    WindowHdrDisplayMetadata metadata;
    OK(nvnWindowBuilderSetDefaults(b));
    OK(nvnWindowBuilderGetNumTextures(b, count));
    CHECK(count == 0);
    OK(nvnWindowBuilderGetNumActiveTextures(b, count));
    CHECK(count == 0);
    OK(nvnWindowBuilderGetPresentInterval(b, interval));
    CHECK(interval == 1);
    INVALID_STATE(nvnWindowBuilderGetDevice(b, output));
    INVALID_STATE(nvnWindowBuilderGetNativeWindow(b, native));
    BAD(nvnWindowBuilderSetDevice(b, {}));
    BAD(nvnWindowBuilderSetNativeWindow(b, {}));
    BAD(nvnWindowBuilderSetNumActiveTextures(b, 1));
    BAD(nvnWindowBuilderSetTextures(b, {}));
    BAD(nvnWindowBuilderSetTextures(b, {{0, 32, 32}}));
    BAD(nvnWindowBuilderSetTextures(b, {{1, 0, 32}}));
    BAD(nvnWindowBuilderSetTextures(b, {{1, 32, 32}, {1, 32, 32}}));
    BAD(nvnWindowBuilderSetTextures(b, {{1, 32, 32}, {2, 32, 31}}));
    INVALID_STATE(nvnWindowInitialize(window, b));
    OK(nvnDeviceInitialize(device, {}, backend));
    OK(nvnWindowBuilderSetDevice(b, device));
    OK(nvnWindowBuilderGetDevice(b, output));
    CHECK(output == device);
    output.reset();
    BAD(nvnWindowInitialize(window, b));
    OK(nvnWindowBuilderSetNativeWindow(b, host.callbacks()));
    OK(nvnWindowBuilderGetNativeWindow(b, native));
    CHECK(native.user == &host && native.acquire == Host::acquire && native.present == Host::present);
    native.release = nullptr;
    BAD(nvnWindowBuilderSetNativeWindow(b, native));
    WindowTextures configured = images;
    OK(nvnWindowBuilderSetTextures(b, configured));
    configured[1].color = 0;
    OK(nvnWindowBuilderGetNumTextures(b, count));
    CHECK(count == 3);
    OK(nvnWindowBuilderGetTexture(b, 1, texture));
    BAD(nvnWindowBuilderGetTexture(b, SIZE_MAX, texture));
    CHECK(texture.color == 102 && texture.width == 640 && texture.height == 360);
    OK(nvnWindowBuilderSetNumActiveTextures(b, 2));
    BAD(nvnWindowBuilderSetNumActiveTextures(b, 0));
    BAD(nvnWindowBuilderSetNumActiveTextures(b, 4));
    BAD(nvnWindowBuilderSetTextures(b, {images[0]}));
    OK(nvnWindowBuilderGetNumActiveTextures(b, count));
    CHECK(count == 2);
    OK(nvnWindowBuilderSetPresentInterval(b, 2));
    OK(nvnWindowBuilderGetPresentInterval(b, interval));
    CHECK(interval == 2);
    OK(nvnWindowBuilderSetColorSpace(b, WindowColorSpace::displayP3));
    UNSUPPORTED(nvnWindowInitialize(window, b));
    CHECK(!window);
    OK(nvnWindowBuilderSetColorSpace(b, WindowColorSpace::hdr10Pq));
    BAD(nvnWindowBuilderSetColorSpace(b, static_cast<WindowColorSpace>(UINT32_MAX)));
    OK(nvnWindowBuilderGetColorSpace(b, space));
    CHECK(space == WindowColorSpace::hdr10Pq);
    OK(nvnWindowBuilderSetHdrContentMetadata(b, light));
    BAD(nvnWindowBuilderSetHdrContentMetadata(b, WindowHdrContent{200, 300}));
    OK(nvnWindowBuilderGetHdrContentMetadata(b, content));
    CHECK(content && content->maxContentLightLevel == 1000 && content->maxFrameAverageLightLevel == 400);
    OK(nvnWindowBuilderSetHdrDisplayMetadata(b, display));
    auto invalid = display;
    invalid.primaries[0] = std::numeric_limits<float>::quiet_NaN();
    BAD(nvnWindowBuilderSetHdrDisplayMetadata(b, invalid));
    invalid = display;
    invalid.maxLuminance = 0;
    BAD(nvnWindowBuilderSetHdrDisplayMetadata(b, invalid));
    OK(nvnWindowBuilderGetHdrDisplayMetadata(b, metadata));
    CHECK(metadata && metadata->primaries == display.primaries && metadata->maxLuminance == 800);

    OK(nvnWindowInitialize(window, b));
    INVALID_STATE(nvnWindowInitialize(window, b));
    OK(nvnWindowBuilderSetDefaults(b));
    CHECK(b.device.expired() && b.textures.empty() && !b.host.user);
    OK(nvnWindowSetDebugLabel(window, "test window"));
    OK(nvnWindowGetNativeWindow(window, native));
    CHECK(native.user == &host && native.release == Host::release);
    OK(nvnWindowGetNumTextures(window, count));
    CHECK(count == 3);
    OK(nvnWindowGetNumActiveTextures(window, count));
    CHECK(count == 2);
    OK(nvnWindowGetPresentInterval(window, interval));
    CHECK(interval == 2);
    OK(nvnWindowGetHdrContentMetadata(window, content));
    CHECK(content && content->maxContentLightLevel == 1000);
    OK(nvnWindowGetHdrDisplayMetadata(window, metadata));
    CHECK(metadata && metadata->maxLuminance == 800);
    INVALID_STATE(nvnWindowAcquireTexture(window, 0, count));
    CHECK(host.acquired == 0 && count == 2);
    BUSY(nvnDeviceFinalize(device));
    auto alias = window;
    BUSY(nvnWindowFinalize(window));
    alias.reset();
    OK(nvnWindowFinalize(window));
    INVALID_STATE(nvnWindowFinalize(window));
    OK(nvnWindowBuilderSetDevice(b, device));
    OK(nvnDeviceFinalize(device));
    INVALID_STATE(nvnWindowBuilderGetDevice(b, output));
    INVALID_STATE(nvnWindowInitialize(window, b));
}
void testPresentationSettings() {
    Fixture f;
    OK(nvnWindowFinalize(f.window));
    OK(nvnWindowBuilderSetColorSpace(f.builder, WindowColorSpace::hdr10Pq));
    OK(nvnWindowInitialize(f.window, f.builder));
    WindowCrop crop{};
    std::size_t count{};
    std::uint32_t interval{};
    OK(nvnWindowGetCrop(f.window, crop));
    CHECK(!crop.x && !crop.y && crop.width == 640 && crop.height == 360);
    OK(nvnWindowSetCrop(f.window, {20, 15, 620, 345}));
    BAD(nvnWindowSetCrop(f.window, {20, 15, 621, 345}));
    BAD(nvnWindowSetCrop(f.window, {20, 15, 620, 346}));
    BAD(nvnWindowSetCrop(f.window, {UINT32_MAX, 0, 2, 2}));
    BAD(nvnWindowSetCrop(f.window, {0, 0, UINT32_MAX, 2}));
    BAD(nvnWindowSetCrop(f.window, {}));
    OK(nvnWindowGetCrop(f.window, crop));
    CHECK(crop.x == 20 && crop.y == 15 && crop.width == 620 && crop.height == 345);
    OK(nvnWindowSetPresentInterval(f.window, 3));
    UNSUPPORTED(nvnWindowSetPresentInterval(f.window, 4));
    OK(nvnWindowGetPresentInterval(f.window, interval));
    CHECK(interval == 3);
    OK(nvnWindowSetNumActiveTextures(f.window, 2));
    BAD(nvnWindowSetNumActiveTextures(f.window, 0));
    BAD(nvnWindowSetNumActiveTextures(f.window, SIZE_MAX));
    OK(nvnWindowGetNumActiveTextures(f.window, count));
    CHECK(count == 2);
    OK(nvnWindowSetHdrContentMetadata(f.window, light));
    BAD(nvnWindowSetHdrContentMetadata(f.window, WindowHdrContent{10, 11}));
    OK(nvnWindowSetHdrDisplayMetadata(f.window, display));
    auto bad = display;
    bad.primaries[1] = 0.99f;
    BAD(nvnWindowSetHdrDisplayMetadata(f.window, bad));
    f.host.choice = images[1];
    std::size_t index = 888;
    OK(nvnWindowAcquireTexture(f.window, 55, index));
    CHECK(index == 1 && f.host.active == 2 && f.host.timeout == 55);
    BUSY(nvnWindowSetCrop(f.window, {0, 0, 640, 360}));
    BUSY(nvnWindowSetNumActiveTextures(f.window, 3));
    BUSY(nvnWindowSetHdrContentMetadata(f.window, {}));
    BUSY(nvnWindowSetPresentInterval(f.window, 0));
    BUSY(nvnQueueFinalize(f.queue));
    Ticket ticket{};
    OK(nvnQueueSubmitCommands(f.queue, recording(images[1]), ticket));
    OK(nvnQueuePresentTexture(f.queue, f.window, index, 345));
    const auto& frame = f.host.frame;
    CHECK(frame.index == 1 && frame.ticket == ticket && frame.texture.color == images[1].color);
    CHECK(frame.texture.width == 640 && frame.texture.height == 360);
    CHECK(frame.settings.presentInterval == 3 && frame.settings.colorSpace == WindowColorSpace::hdr10Pq);
    CHECK(frame.settings.crop.x == 20 && frame.settings.crop.y == 15);
    CHECK(frame.settings.crop.width == 620 && frame.settings.crop.height == 345);
    CHECK(frame.settings.content && frame.settings.content->maxContentLightLevel == 1000);
    CHECK(frame.settings.display && frame.settings.display->primaries == display.primaries);
    CHECK(f.host.wasPresented && f.host.returned.color == 102 && f.host.released == 1);
    CHECK(f.renderer.waited == ticket && f.renderer.timeout == 345 && f.renderer.waits == 1);
    OK(nvnWindowSetHdrContentMetadata(f.window, {}));
    OK(nvnWindowSetHdrDisplayMetadata(f.window, {}));
    WindowHdrContentMetadata content;
    WindowHdrDisplayMetadata metadata;
    OK(nvnWindowGetHdrContentMetadata(f.window, content));
    OK(nvnWindowGetHdrDisplayMetadata(f.window, metadata));
    CHECK(!content && !metadata);
}

void testUnsupportedOptions() {
    Fixture f;
    OK(nvnWindowFinalize(f.window));
    auto basic = f.host.callbacks();
    basic.validate = nullptr;
    OK(nvnWindowBuilderSetNativeWindow(f.builder, basic));
    UNSUPPORTED(nvnWindowBuilderSetPresentInterval(f.builder, 0));
    UNSUPPORTED(nvnWindowBuilderSetColorSpace(f.builder, WindowColorSpace::srgb));
    UNSUPPORTED(nvnWindowBuilderSetHdrContentMetadata(f.builder, light));
    UNSUPPORTED(nvnWindowBuilderSetHdrDisplayMetadata(f.builder, display));
    auto edited = f.builder;
    edited.settings.colorSpace = WindowColorSpace::hdr10Pq;
    UNSUPPORTED(nvnWindowInitialize(f.window, edited));
    CHECK(!f.window);
    edited = f.builder;
    edited.textures[0].color = edited.textures[1].color;
    BAD(nvnWindowInitialize(f.window, edited));
    OK(nvnWindowInitialize(f.window, f.builder));
    UNSUPPORTED(nvnWindowSetCrop(f.window, {0, 0, 32, 32}));
    UNSUPPORTED(nvnWindowSetPresentInterval(f.window, 2));
    UNSUPPORTED(nvnWindowSetHdrContentMetadata(f.window, light));
    UNSUPPORTED(nvnWindowSetHdrDisplayMetadata(f.window, display));
    OK(nvnWindowSetCrop(f.window, {0, 0, 640, 360}));
    OK(nvnWindowSetPresentInterval(f.window, 1));
    OK(nvnWindowSetNumActiveTextures(f.window, 1));
}

void testSubmissionAndRetries() {
    Fixture f;
    Ticket ticket = 500;
    std::size_t i = 99;
    const auto first = recording(images[0]);
    OK(nvnQueueSubmitCommands(f.queue, first, ticket));
    BUSY(nvnQueueAcquireTexture(f.queue, f.window, 3, i));
    CHECK(f.host.acquired == 0 && i == 99);
    OK(nvnQueueFinish(f.queue, 0));
    OK(nvnQueueAcquireTexture(f.queue, f.window, 3, i));
    CHECK(i == 0);
    // An earlier matching ticket cannot be reused for a new acquisition.
    INVALID_STATE(nvnQueuePresentTexture(f.queue, f.window, i, 0));
    BUSY(nvnWindowAcquireTexture(f.window, 0, i));
    BAD(nvnQueueSubmitCommands(f.queue, recording(images[1]), ticket));
    BAD(nvnQueueSubmitCommands(f.queue, recording({101, 641, 360}), ticket));
    BAD(nvnQueueSubmitCommands(f.queue, recording({101, 640, 359}), ticket));
    CHECK(ticket == 1 && f.renderer.begins == 1);
    f.renderer.commitResult = NX_MLN_DRIVER_ERROR;
    DRIVER_ERROR(nvnQueueSubmitCommands(f.queue, first, ticket));
    CHECK(ticket == 1 && f.renderer.cancels == 1);
    INVALID_STATE(nvnQueuePresentTexture(f.queue, f.window, i, 0));
    f.renderer.commitResult = NX_MLN_OK;
    OK(nvnQueueSubmitCommands(f.queue, first, ticket));
    CHECK(ticket == 2 && f.renderer.commits == 3);
    BAD(nvnQueuePresentTexture(f.queue, f.window, 1, 0));
    CHECK(f.renderer.waits == 1);
    f.renderer.waitResult = NX_MLN_TIMEOUT;
    TIMEOUT(nvnQueuePresentTexture(f.queue, f.window, i, 111));
    CHECK(f.renderer.waited == 2 && f.renderer.timeout == 111);
    TIMEOUT(nvnQueueFlush(f.queue));
    CHECK(f.renderer.waited == 2 && f.renderer.timeout == 0);
    BUSY(nvnQueueSubmitCommands(f.queue, first, ticket));
    BUSY(nvnQueueFinalize(f.queue));
    BUSY(nvnWindowFinalize(f.window));
    BUSY(releaseWindowTexture(f.window));
    CHECK(f.host.presented == 0 && f.host.released == 0 && f.renderer.commits == 3);
    f.renderer.waitResult = NX_MLN_DRIVER_ERROR;
    DRIVER_ERROR(nvnQueuePresentTexture(f.queue, f.window, i, 222));
    CHECK(f.renderer.waited == 2 && f.renderer.timeout == 222);
    CHECK(f.host.presented == 0 && f.host.released == 0);
    f.renderer.waitResult = NX_MLN_OK;
    OK(nvnQueueFlush(f.queue));
    const auto waits = f.renderer.waits;
    BUSY(nvnQueueSubmitCommands(f.queue, first, ticket));
    BUSY(nvnQueueFinalize(f.queue));
    OK(nvnQueuePresentTexture(f.queue, f.window, i, 0));
    CHECK(f.renderer.waits == waits && f.host.presented == 1 && f.host.released == 1);
    CHECK(f.host.frame.ticket == 2 && f.renderer.commits == 3);
    INVALID_STATE(nvnQueuePresentTexture(f.queue, f.window, i, 0));
    INVALID_STATE(releaseWindowTexture(f.window));
    CHECK(f.host.presented == 1 && f.host.released == 1);
}
void testFailedPresentationAndRelease() {
    Fixture f;
    std::size_t index = 444;
    Ticket ticket{};
    f.host.acquireResult = NX_MLN_TIMEOUT;
    TIMEOUT(nvnQueueAcquireTexture(f.queue, f.window, 18, index));
    CHECK(index == 444 && f.host.released == 0);
    f.host.acquireResult = NX_MLN_OK;
    OK(nvnWindowSetNumActiveTextures(f.window, 2));
    f.host.choice = images[2];
    BAD(nvnWindowAcquireTexture(f.window, 0, index));
    CHECK(index == 444 && f.host.returned.color == 103 && f.host.released == 1);
    CHECK(!f.host.wasPresented && f.host.presented == 0);
    f.host.choice = {101, 99, 360};
    f.host.releaseResult = NX_MLN_BUSY;
    BUSY(nvnWindowAcquireTexture(f.window, 0, index));
    CHECK(index == 444 && f.host.released == 2 && f.host.returned.width == 99);
    BUSY(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    BUSY(nvnWindowAcquireTexture(f.window, 0, index));
    f.host.releaseResult = NX_MLN_OK;
    OK(releaseWindowTexture(f.window));
    CHECK(f.host.released == 3 && f.host.presented == 0);

    f.host.choice = images[0];
    OK(nvnWindowAcquireTexture(f.window, 0, index));
    f.host.releaseResult = NX_MLN_TIMEOUT;
    TIMEOUT(releaseWindowTexture(f.window));
    INVALID_STATE(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    f.host.releaseResult = NX_MLN_OK;
    OK(releaseWindowTexture(f.window));
    CHECK(f.host.released == 5 && !f.host.wasPresented);
    OK(nvnQueueAcquireTexture(f.queue, f.window, 0, index));
    OK(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    f.host.releaseResult = NX_MLN_TIMEOUT;
    TIMEOUT(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 1 && f.host.wasPresented && f.host.released == 6);
    TIMEOUT(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 1 && f.host.released == 7 && f.renderer.waits == 1);
    BUSY(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    BUSY(nvnQueueFinalize(f.queue));
    f.host.releaseResult = NX_MLN_OK;
    OK(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 1 && f.host.released == 8 && f.renderer.commits == 1);

    OK(nvnWindowAcquireTexture(f.window, 0, index));
    OK(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    f.host.presentResult = NX_MLN_DRIVER_ERROR;
    f.host.releaseResult = NX_MLN_BUSY;
    BUSY(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(!f.host.wasPresented && f.host.presented == 2);
    f.host.releaseResult = NX_MLN_OK;
    DRIVER_ERROR(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 2 && f.host.released == 10 && !f.host.wasPresented);

    f.host.presentResult = NX_MLN_OK;
    f.renderer.waitResult = NX_MLN_WRITEBACK_FAILED;
    OK(nvnWindowAcquireTexture(f.window, 0, index));
    OK(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    EXPECT(nvnQueuePresentTexture(f.queue, f.window, index, 0), NX_MLN_WRITEBACK_FAILED);
    CHECK(f.host.presented == 2 && f.host.released == 11 && !f.host.wasPresented);
    OK(nvnWindowAcquireTexture(f.window, 0, index));
    OK(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    f.renderer.waitResult = NX_MLN_DEVICE_LOST;
    EXPECT(nvnQueuePresentTexture(f.queue, f.window, index, 0), NX_MLN_DEVICE_LOST);
    EXPECT(nvnWindowAcquireTexture(f.window, 0, index), NX_MLN_DEVICE_LOST);
    CHECK(f.host.presented == 2 && f.host.released == 12 && !f.host.wasPresented);
}

void testAffinityAndRecovery() {
    Fixture a;
    Fixture b;
    Window another;
    OK(nvnWindowInitialize(another, a.builder));
    std::size_t i{};
    Ticket ticket{};
    BAD(nvnQueueAcquireTexture(b.queue, a.window, 0, i));
    CHECK(a.host.acquired == 0);
    INVALID_STATE(nvnQueueAcquireTexture({}, a.window, 0, i));
    INVALID_STATE(nvnWindowAcquireTexture({}, 0, i));
    OK(nvnQueueAcquireTexture(a.queue, a.window, 0, i));
    BUSY(nvnWindowAcquireTexture(another, 0, i));
    CHECK(a.host.acquired == 1);
    OK(nvnQueueSubmitCommands(b.queue, recording(images[0]), ticket));
    OK(nvnQueueFinish(b.queue, 0));
    BAD(nvnQueuePresentTexture(b.queue, a.window, i, 0));
    INVALID_STATE(nvnQueuePresentTexture(a.queue, a.window, i, 0));
    CHECK(a.host.presented == 0 && b.host.presented == 0);
    OK(nvnQueueSubmitCommands(a.queue, recording(images[0]), ticket));
    Sync fence;
    OK(nvnSyncInitialize(fence, a.device));
    OK(nvnQueueFenceSync(a.queue, fence));
    OK(nvnSyncWait(fence, 5));
    OK(nvnSyncFinalize(fence));
    a.window.reset();
    a.queue.reset();
    OK(nvnQueueInitialize(a.queue, a.qb));
    INVALID_STATE(recoverAcquiredWindow(b.queue, a.window));
    OK(recoverAcquiredWindow(a.queue, a.window));
    CHECK(a.window != nullptr);
    OK(nvnQueuePresentTexture(a.queue, a.window, i, 0));
    CHECK(a.host.frame.ticket == ticket && a.renderer.waits == 1 && a.renderer.commits == 1);
    OK(nvnWindowAcquireTexture(another, 0, i));
    OK(nvnWindowFinalize(another));
    CHECK(!another && !a.host.wasPresented && a.host.released == 2);
    OK(nvnWindowAcquireTexture(a.window, 0, i));
    OK(nvnQueueSubmitCommands(a.queue, recording(images[0]), ticket));
    OK(nvnQueueFinish(a.queue, 0));
    OK(releaseWindowTexture(a.window));
    CHECK(a.host.presented == 1 && a.host.released == 3 && !a.host.wasPresented);
}

void testCallbacks() {
    Fixture f;
    std::size_t index{};
    Ticket ticket{};
    auto reenter = [&] {
        std::size_t nested{};
        Ticket other = 88;
        BUSY(nvnWindowAcquireTexture(f.window, 0, nested));
        BUSY(nvnWindowSetNumActiveTextures(f.window, 2));
        BUSY(nvnWindowSetDebugLabel(f.window, "nested"));
        BUSY(nvnWindowFinalize(f.window));
        BUSY(nvnQueueSubmitCommands(f.queue, recording(images[0]), other));
        BUSY(nvnQueueFinish(f.queue, 0));
        BUSY(nvnQueueFinalize(f.queue));
        BUSY(nvnQueuePresentTexture(f.queue, f.window, 0, 0));
        CHECK(other == 88);
    };
    f.host.onAcquire = reenter;
    f.host.onPresent = reenter;
    f.host.onRelease = reenter;
    OK(nvnWindowAcquireTexture(f.window, 0, index));
    OK(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    OK(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 1 && f.host.released == 1 && f.renderer.commits == 1);
    f.host.onAcquire = [] { throw 1; };
    DRIVER_ERROR(nvnWindowAcquireTexture(f.window, 0, index));
    f.host.onAcquire = {};
    f.host.onPresent = [] { throw 2; };
    f.host.onRelease = [] { throw 3; };
    OK(nvnWindowAcquireTexture(f.window, 0, index));
    OK(nvnQueueSubmitCommands(f.queue, recording(images[0]), ticket));
    DRIVER_ERROR(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 2 && f.host.released == 2 && !f.host.wasPresented);
    f.host.onRelease = {};
    DRIVER_ERROR(nvnQueuePresentTexture(f.queue, f.window, index, 0));
    CHECK(f.host.presented == 2 && f.host.released == 3);
    f.host.onValidate = [] { throw 4; };
    DRIVER_ERROR(nvnWindowSetPresentInterval(f.window, 2));
    std::uint32_t interval{};
    OK(nvnWindowGetPresentInterval(f.window, interval));
    CHECK(interval == 1);
}
} // namespace

int main(int argc, char** argv) {
    testBuilder();
    testPresentationSettings();
    testUnsupportedOptions();
    testSubmissionAndRetries();
    testFailedPresentationAndRelease();
    testAffinityAndRecovery();
    testCallbacks();
    CHECK(callCount == 36);
    if (argc > 1 && std::string_view(argv[1]) == "--list") {
        for (std::size_t i = 0; i < callCount; ++i)
            std::printf("%.*s\n", static_cast<int>(calls[i].size()), calls[i].data());
    } else {
        std::printf("window: %zu checks passed, %zu distinct nvn functions succeeded\n", checks, callCount);
    }
    return EXIT_SUCCESS;
}
