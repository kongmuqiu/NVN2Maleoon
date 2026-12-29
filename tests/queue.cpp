// SPDX-License-Identifier: MIT
#include <nvn2maleoon/queue.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string_view>

namespace {
using namespace nvn2maleoon::api;
using nvn2maleoon::Backend;
using nvn2maleoon::CommandBuffer;
using nvn2maleoon::NullBackend;
using nvn2maleoon::Status;
using Ticket = std::uint64_t;

std::size_t checks{};
std::array<std::string_view, 32> calls{};
std::size_t callCount{};

void check(bool pass, const char* expression, int line) {
    ++checks;
    if (pass) return;
    std::fprintf(stderr, "queue.cpp:%d check failed: %s\n", line, expression);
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
    if (actual != NX_MLN_OK || (name.substr(0, 8) != "nvnQueue" && name.substr(0, 7) != "nvnSync")) return;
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

CommandBuffer recording() {
    CommandBuffer commands;
    NxMlnTargetPass pass{};
    pass.color = 1;
    pass.width = 32;
    pass.height = 16;
    OK(commands.beginRecording(pass));
    OK(commands.bindProgram(2));
    OK(commands.bindVertexBuffer(3));
    OK(commands.drawArrays(0, 3));
    OK(commands.barrier());
    OK(commands.drawArrays(3, 3));
    OK(commands.endRecording());
    return commands;
}

struct ScriptBackend final : Backend {
    Status beginResult{NX_MLN_OK}, barrierResult{NX_MLN_OK}, drawResult{NX_MLN_OK};
    Status commitResult{NX_MLN_OK}, waitResult{NX_MLN_OK};
    Ticket next{101}, waited{}, timeout{};
    unsigned begins{}, draws{}, barriers{}, commits{}, waits{}, cancels{};
    std::function<void()> onBegin, onCommit, onWait;
    Status begin(const NxMlnTargetPass&) override {
        ++begins;
        if (onBegin) onBegin();
        return beginResult;
    }
    Status barrier() override {
        ++barriers;
        return barrierResult;
    }
    Status draw(const NxMlnDraw&, const NxMlnRasterState&, const NxMlnSeedBatch&) override {
        ++draws;
        return drawResult;
    }
    Status commit(Ticket& out) override {
        ++commits;
        out = next++;
        if (onCommit) onCommit();
        return commitResult;
    }
    void cancel() noexcept override { ++cancels; }
    Status wait(Ticket value, Ticket ns) override {
        ++waits;
        waited = value;
        timeout = ns;
        if (onWait) onWait();
        return waitResult;
    }
};

struct Fixture {
    ScriptBackend backend;
    Device device;
    QueueBuilder builder{};
    Queue queue;
    Sync sync;
    CommandBuffer commands{recording()};
    Fixture() {
        OK(nvnDeviceInitialize(device, {}, backend));
        OK(nvnQueueBuilderSetDevice(builder, device));
        OK(nvnQueueInitialize(queue, builder));
        OK(nvnSyncInitialize(sync, device));
    }
    ~Fixture() {
        if (sync) OK(nvnSyncFinalize(sync));
        if (queue) OK(nvnQueueFinalize(queue));
        OK(nvnDeviceFinalize(device));
    }
};

void testConstruction() {
    NullBackend backend;
    QueueBuilder builder{};
    Queue queue, duplicate;
    Sync sync;
    Device device, other;
    Ticket ticket = 888;
    Status out = NX_MLN_DEVICE_LOST;
    std::uint32_t flags = 42;
    BAD(nvnQueueBuilderSetDevice(builder, {}));
    INVALID_STATE(nvnQueueBuilderGetDevice(builder, other));
    INVALID_STATE(nvnQueueInitialize(queue, builder));
    BAD(nvnSyncInitialize(sync, {}));
    INVALID_STATE(nvnQueueFinish(queue, 0));
    INVALID_STATE(nvnQueueFlush(queue));
    INVALID_STATE(nvnQueueSubmitCommands(queue, {}, ticket));
    INVALID_STATE(nvnQueueGetError(queue, out));
    INVALID_STATE(nvnQueueFinalize(queue));
    INVALID_STATE(nvnQueueSetDebugLabel(queue, "expired"));
    INVALID_STATE(nvnSyncFinalize(sync));
    INVALID_STATE(nvnSyncSetDebugLabel(sync, "expired"));
    INVALID_STATE(nvnSyncWait(sync, 0));
    CHECK(ticket == 888 && out == NX_MLN_DEVICE_LOST);
    OK(nvnDeviceInitialize(device, {}, backend));
    OK(nvnQueueBuilderSetDevice(builder, device));
    OK(nvnQueueBuilderSetFlags(builder, 0));
    EXPECT(nvnQueueBuilderSetFlags(builder, 1), NX_MLN_UNSUPPORTED);
    OK(nvnQueueBuilderGetFlags(builder, flags));
    CHECK(flags == 0);
    OK(nvnQueueBuilderGetDevice(builder, other));
    CHECK(other == device);
    other.reset();
    builder.flags = UINT32_MAX;
    EXPECT(nvnQueueBuilderGetFlags(builder, flags), NX_MLN_UNSUPPORTED);
    EXPECT(nvnQueueInitialize(queue, builder), NX_MLN_UNSUPPORTED);
    CHECK(!queue && flags == 0);
    OK(nvnQueueBuilderSetDefaults(builder));
    CHECK(builder.flags == 0 && builder.device.expired());
    OK(nvnQueueBuilderSetDevice(builder, device));
    OK(nvnDeviceFinalize(device));
    INVALID_STATE(nvnQueueInitialize(queue, builder));
    OK(nvnDeviceInitialize(device, {}, backend));
    INVALID_STATE(nvnQueueBuilderGetDevice(builder, device));
    CHECK(device && !queue);
    OK(nvnQueueBuilderSetDevice(builder, device));
    OK(nvnQueueInitialize(queue, builder));
    INVALID_STATE(nvnQueueInitialize(queue, builder));
    BUSY(nvnQueueInitialize(duplicate, builder));
    BUSY(nvnDeviceFinalize(device));
    OK(nvnQueueSetDebugLabel(queue, "one backend"));
    OK(nvnQueueGetError(queue, out));
    CHECK(out == NX_MLN_OK);
    OK(nvnQueueFinish(queue, 0));
    OK(nvnQueueFlush(queue));
    OK(nvnSyncInitialize(sync, device));
    INVALID_STATE(nvnSyncInitialize(sync, device));
    OK(nvnSyncSetDebugLabel(sync, "first frame"));
    INVALID_STATE(nvnSyncWait(sync, 0));
    INVALID_STATE(nvnQueueWaitSync(queue, sync, 0));
    INVALID_STATE(nvnQueueFenceSync(queue, sync));
    INVALID_STATE(nvnQueueWaitSync(queue, {}, 0));
    INVALID_STATE(nvnQueueFenceSync({}, sync));

    OK(nvnDeviceInitialize(other, {}, backend));
    QueueBuilder alternate{};
    OK(nvnQueueBuilderSetDevice(alternate, other));
    BUSY(nvnQueueInitialize(duplicate, alternate));
    CHECK(!duplicate);
    auto alias = queue;
    BUSY(nvnQueueFinalize(queue));
    CHECK(alias == queue);
    alias.reset();
    auto syncAlias = sync;
    BUSY(nvnSyncFinalize(sync));
    CHECK(sync == syncAlias);
    syncAlias.reset();

    const auto commands = recording();
    OK(nvnQueueSubmitCommands(queue, commands, ticket));
    CHECK(ticket == 1 && backend.lastSubmission().draws == 2 && backend.lastSubmission().barriers == 1);
    OK(nvnQueueFenceSync(queue, sync));
    BUSY(nvnQueueSubmitCommands(queue, commands, ticket));
    BUSY(nvnQueueFinalize(queue));
    BUSY(nvnSyncFinalize(sync));
    OK(nvnQueueWaitSync(queue, sync, 0));
    OK(nvnQueueFinish(queue, 0));
    OK(nvnQueueFinalize(queue));
    CHECK(!queue);
    BUSY(nvnDeviceFinalize(device));
    OK(nvnQueueInitialize(duplicate, alternate));
    OK(nvnQueueFinalize(duplicate));
    OK(nvnDeviceFinalize(other));
    OK(nvnSyncWait(sync, 0));
    OK(nvnSyncFinalize(sync));
    CHECK(!sync);
    OK(nvnDeviceFinalize(device));
}
void testSubmissionFailures() {
    Fixture f;
    Ticket ticket = 999;
    Status error = NX_MLN_OK;
    INVALID_STATE(nvnQueueSubmitCommands(f.queue, {}, ticket));
    CHECK(ticket == 999 && f.backend.begins == 0);
    INVALID_STATE(nvnQueueFinish(f.queue, 0));
    f.backend.beginResult = NX_MLN_BUSY;
    BUSY(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999 && f.backend.cancels == 0 && f.backend.draws == 0);
    f.backend.beginResult = NX_MLN_OK;
    f.backend.drawResult = NX_MLN_BAD_ARGUMENT;
    BAD(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999 && f.backend.cancels == 1 && f.backend.commits == 0);
    f.backend.drawResult = NX_MLN_OK;
    f.backend.barrierResult = NX_MLN_DRIVER_ERROR;
    DRIVER_ERROR(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999 && f.backend.cancels == 2 && f.backend.commits == 0);
    f.backend.barrierResult = NX_MLN_OK;
    f.backend.commitResult = NX_MLN_DRIVER_ERROR;
    DRIVER_ERROR(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999 && f.backend.cancels == 3 && f.backend.commits == 1);
    OK(nvnQueueGetError(f.queue, error));
    CHECK(error == NX_MLN_DRIVER_ERROR);
    DRIVER_ERROR(nvnQueueFinish(f.queue, 99));
    INVALID_STATE(nvnQueueFenceSync(f.queue, f.sync));
    CHECK(f.backend.waits == 0);
    f.backend.commitResult = NX_MLN_OK;
    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 102);
    OK(nvnQueueGetError(f.queue, error));
    CHECK(error == NX_MLN_OK);
    OK(nvnQueueFinish(f.queue, 456));
    CHECK(f.backend.waited == ticket && f.backend.timeout == 456);
    f.backend.beginResult = NX_MLN_DEVICE_LOST;
    EXPECT(nvnQueueSubmitCommands(f.queue, f.commands, ticket), NX_MLN_DEVICE_LOST);
    const auto starts = f.backend.begins;
    f.backend.beginResult = NX_MLN_OK;
    EXPECT(nvnQueueSubmitCommands(f.queue, f.commands, ticket), NX_MLN_DEVICE_LOST);
    EXPECT(nvnQueueFinish(f.queue, 0), NX_MLN_DEVICE_LOST);
    CHECK(f.backend.begins == starts && f.backend.waits == 1 && ticket == 102);
}

void testRetriesAndFences() {
    Fixture f;
    Sync second;
    OK(nvnSyncInitialize(second, f.device));
    Ticket ticket{}, untouched = 998;
    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 101);
    OK(nvnQueueFenceSync(f.queue, f.sync));
    OK(nvnQueueFenceSync(f.queue, second));
    BUSY(nvnQueueFenceSync(f.queue, f.sync));
    f.backend.waitResult = NX_MLN_TIMEOUT;
    TIMEOUT(nvnQueueFlush(f.queue));
    CHECK(f.backend.waited == ticket && f.backend.timeout == 0);
    Status error = NX_MLN_OK;
    OK(nvnQueueGetError(f.queue, error));
    CHECK(error == NX_MLN_TIMEOUT);
    TIMEOUT(nvnQueueFinish(f.queue, 55));
    CHECK(f.backend.waited == ticket && f.backend.timeout == 55);
    f.backend.waitResult = NX_MLN_DRIVER_ERROR;
    DRIVER_ERROR(nvnQueueWaitSync(f.queue, second, 77));
    CHECK(f.backend.waited == ticket && f.backend.timeout == 77);
    OK(nvnQueueGetError(f.queue, error));
    CHECK(error == NX_MLN_DRIVER_ERROR);
    f.backend.waitResult = NX_MLN_BUSY;
    BUSY(nvnSyncWait(f.sync, 88));
    CHECK(f.backend.waited == ticket && f.backend.timeout == 88);
    f.backend.waitResult = NX_MLN_BAD_STATE;
    INVALID_STATE(nvnQueueFinish(f.queue, 99));
    BUSY(nvnQueueSubmitCommands(f.queue, f.commands, untouched));
    CHECK(untouched == 998 && f.backend.begins == 1 && f.backend.commits == 1);
    BUSY(nvnQueueFinalize(f.queue));
    BUSY(nvnSyncFinalize(f.sync));
    BUSY(nvnSyncFinalize(second));
    BUSY(nvnDeviceFinalize(f.device));
    f.backend.waitResult = NX_MLN_OK;
    OK(nvnSyncWait(second, UINT64_MAX));
    CHECK(f.backend.waited == ticket && f.backend.timeout == UINT64_MAX && f.backend.waits == 6);
    OK(nvnQueueFinish(f.queue, 17));
    OK(nvnSyncWait(f.sync, 0));
    OK(nvnQueueWaitSync(f.queue, second, 0));
    CHECK(f.backend.waits == 6);
    INVALID_STATE(nvnQueueFenceSync(f.queue, second));
    OK(nvnQueueGetError(f.queue, error));
    CHECK(error == NX_MLN_OK);

    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 102);
    OK(nvnQueueFenceSync(f.queue, f.sync));
    f.backend.waitResult = NX_MLN_TIMEOUT;
    OK(nvnQueueWaitSync(f.queue, second, 0));
    CHECK(f.backend.waits == 6);
    TIMEOUT(nvnSyncWait(f.sync, 12));
    CHECK(f.backend.waited == 102 && f.backend.waits == 7);
    BUSY(nvnQueueFinalize(f.queue));
    OK(nvnSyncFinalize(second));
    f.backend.waitResult = NX_MLN_OK;
    OK(nvnQueueFinish(f.queue, 13));
    OK(nvnSyncWait(f.sync, 0));
    CHECK(f.backend.waited == 102 && f.backend.waits == 8);
}

void testTerminalErrors() {
    Fixture f;
    Ticket ticket{};
    Sync late;
    OK(nvnSyncInitialize(late, f.device));
    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    OK(nvnQueueFenceSync(f.queue, f.sync));
    f.backend.waitResult = NX_MLN_WRITEBACK_FAILED;
    EXPECT(nvnSyncWait(f.sync, 0), NX_MLN_WRITEBACK_FAILED);
    f.backend.waitResult = NX_MLN_OK;
    EXPECT(nvnQueueFinish(f.queue, 0), NX_MLN_WRITEBACK_FAILED);
    EXPECT(nvnSyncWait(f.sync, 0), NX_MLN_WRITEBACK_FAILED);
    EXPECT(nvnQueueWaitSync(f.queue, f.sync, 0), NX_MLN_WRITEBACK_FAILED);
    CHECK(f.backend.waits == 1);
    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    OK(nvnQueueFenceSync(f.queue, late));
    EXPECT(nvnSyncWait(f.sync, 0), NX_MLN_WRITEBACK_FAILED);
    OK(nvnQueueFinish(f.queue, 0));
    CHECK(f.backend.waits == 2);
    OK(nvnSyncWait(late, 0));
    EXPECT(nvnSyncWait(f.sync, 0), NX_MLN_WRITEBACK_FAILED);

    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    OK(nvnQueueFenceSync(f.queue, late));
    f.backend.waitResult = NX_MLN_DEVICE_LOST;
    EXPECT(nvnQueueWaitSync(f.queue, late, 0), NX_MLN_DEVICE_LOST);
    f.backend.waitResult = NX_MLN_OK;
    EXPECT(nvnSyncWait(late, 0), NX_MLN_DEVICE_LOST);
    EXPECT(nvnQueueFinish(f.queue, 0), NX_MLN_DEVICE_LOST);
    EXPECT(nvnQueueSubmitCommands(f.queue, f.commands, ticket), NX_MLN_DEVICE_LOST);
    CHECK(f.backend.waits == 3 && f.backend.commits == 3);
    OK(nvnQueueFinalize(f.queue));
    EXPECT(nvnSyncWait(f.sync, 0), NX_MLN_WRITEBACK_FAILED);
    EXPECT(nvnSyncWait(late, 0), NX_MLN_DEVICE_LOST);
    OK(nvnSyncFinalize(late));
}
void testQueueIdentity() {
    Fixture first;
    Fixture other;
    Ticket a{}, b{};
    OK(nvnQueueSubmitCommands(first.queue, first.commands, a));
    OK(nvnQueueSubmitCommands(other.queue, other.commands, b));
    CHECK(a == b);
    BAD(nvnQueueFenceSync(first.queue, other.sync));
    BAD(nvnQueueFenceSync(other.queue, first.sync));
    OK(nvnQueueFenceSync(first.queue, first.sync));
    OK(nvnQueueFenceSync(other.queue, other.sync));
    BAD(nvnQueueWaitSync(first.queue, other.sync, 0));
    BAD(nvnQueueWaitSync(other.queue, first.sync, 0));
    CHECK(first.backend.waits == 0 && other.backend.waits == 0);
    OK(nvnQueueFinish(first.queue, 10));
    CHECK(first.backend.waits == 1 && other.backend.waits == 0);
    BUSY(nvnQueueFinalize(other.queue));
    OK(nvnQueueFinalize(first.queue));
    OK(nvnQueueInitialize(first.queue, first.builder));
    OK(nvnQueueSubmitCommands(first.queue, first.commands, a));
    BAD(nvnQueueWaitSync(first.queue, first.sync, 0));
    BAD(nvnQueueFenceSync(first.queue, first.sync));
    OK(nvnSyncWait(first.sync, 0));
    CHECK(first.backend.waits == 1);
    BUSY(nvnQueueFinalize(first.queue));
    OK(nvnSyncFinalize(first.sync));
    OK(nvnSyncInitialize(first.sync, first.device));
    OK(nvnQueueFenceSync(first.queue, first.sync));
    OK(nvnSyncWait(first.sync, 0));
    OK(nvnSyncWait(other.sync, 0));
    CHECK(first.backend.waits == 2 && other.backend.waits == 1);
}

void testReentry() {
    Fixture f;
    Ticket ticket{};
    Queue duplicate;
    Status error = NX_MLN_TIMEOUT;
    auto nested = [&] {
        Ticket other = 353;
        BUSY(nvnQueueGetError(f.queue, error));
        CHECK(error == NX_MLN_TIMEOUT);
        BUSY(nvnQueueFinish(f.queue, 1));
        BUSY(nvnQueueSubmitCommands(f.queue, f.commands, other));
        CHECK(other == 353);
        BUSY(nvnQueueSetDebugLabel(f.queue, "nested"));
        BUSY(nvnQueueInitialize(duplicate, f.builder));
        BUSY(nvnQueueFinalize(f.queue));
        BUSY(nvnQueueWaitSync(f.queue, f.sync, 1));
        BUSY(nvnQueueFenceSync(f.queue, f.sync));
    };
    f.backend.onBegin = [&] {
        nested();
        f.commands.reset();
    };
    f.backend.onCommit = nested;
    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 101 && f.commands.drawCount() == 0 && f.backend.draws == 2);
    OK(nvnQueueFenceSync(f.queue, f.sync));
    f.backend.onWait = [&] {
        nested();
        BUSY(nvnSyncWait(f.sync, 0));
        BUSY(nvnSyncSetDebugLabel(f.sync, "nested"));
        BUSY(nvnSyncFinalize(f.sync));
    };
    f.backend.waitResult = NX_MLN_TIMEOUT;
    TIMEOUT(nvnSyncWait(f.sync, 5));
    CHECK(f.backend.waits == 1);
    f.backend.onWait = [&] {
        nested();
        BUSY(nvnSyncWait(f.sync, 0));
        BUSY(nvnSyncFinalize(f.sync));
    };
    f.backend.waitResult = NX_MLN_OK;
    OK(nvnQueueFinish(f.queue, 6));
    CHECK(f.backend.waits == 2 && f.backend.commits == 1);
    OK(nvnSyncWait(f.sync, 0));
}

void testLostHandles() {
    Fixture f;
    Ticket ticket{};
    f.backend.onCommit = [&] { f.queue.reset(); };
    OK(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(!f.queue && ticket == 101);
    Device alias;
    QueueBuilder wrong{};
    OK(nvnDeviceInitialize(alias, {}, f.backend));
    OK(nvnQueueBuilderSetDevice(wrong, alias));
    BUSY(nvnQueueInitialize(f.queue, wrong));
    CHECK(!f.queue);
    OK(nvnDeviceFinalize(alias));
    OK(nvnSyncFinalize(f.sync));
    BUSY(nvnDeviceFinalize(f.device));
    OK(nvnQueueInitialize(f.queue, f.builder));
    BUSY(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    f.backend.waitResult = NX_MLN_TIMEOUT;
    TIMEOUT(nvnQueueFinish(f.queue, 1));
    CHECK(f.backend.waited == 101 && f.backend.commits == 1);
    OK(nvnSyncInitialize(f.sync, f.device));
    OK(nvnQueueFenceSync(f.queue, f.sync));
    f.queue.reset();
    f.backend.waitResult = NX_MLN_OK;
    OK(nvnSyncWait(f.sync, 2));
    CHECK(f.backend.waited == 101 && f.backend.waits == 2);
    OK(nvnQueueInitialize(f.queue, f.builder));
    OK(nvnQueueFinish(f.queue, 0));
    CHECK(f.backend.waits == 2);
}

void testBackendFailures() {
    Fixture f;
    Ticket ticket = 999;
    f.backend.onBegin = [] { throw 1; };
    DRIVER_ERROR(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999 && f.backend.cancels == 1);
    f.backend.onBegin = {};
    f.backend.onCommit = [] { throw 2; };
    DRIVER_ERROR(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999 && f.backend.cancels == 1);
    BUSY(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    BUSY(nvnQueueFinalize(f.queue));
    f.backend.onCommit = {};
    f.backend.onWait = [] { throw 3; };
    DRIVER_ERROR(nvnQueueFinish(f.queue, 0));
    CHECK(f.backend.waited == 101);
    BUSY(nvnQueueFinalize(f.queue));
    f.backend.onWait = {};
    OK(nvnQueueFinish(f.queue, 1));
    CHECK(f.backend.waited == 101 && f.backend.waits == 2);

    f.backend.next = 0;
    DRIVER_ERROR(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    CHECK(ticket == 999);
    INVALID_STATE(nvnQueueFenceSync(f.queue, f.sync));
    DRIVER_ERROR(nvnQueueFinish(f.queue, 0));
    BUSY(nvnQueueSubmitCommands(f.queue, f.commands, ticket));
    BUSY(nvnQueueFinalize(f.queue));
    f.backend.waitResult = NX_MLN_DEVICE_LOST;
    EXPECT(nvnQueueFinish(f.queue, 0), NX_MLN_DEVICE_LOST);
}
} // namespace

int main(int argc, char** argv) {
    testConstruction();
    testSubmissionFailures();
    testRetriesAndFences();
    testTerminalErrors();
    testQueueIdentity();
    testReentry();
    testLostHandles();
    testBackendFailures();
    CHECK(callCount == 18);
    if (argc > 1 && std::string_view(argv[1]) == "--list") {
        for (std::size_t i = 0; i < callCount; ++i)
            std::printf("%.*s\n", static_cast<int>(calls[i].size()), calls[i].data());
    } else {
        std::printf("queue: %zu checks passed, %zu distinct nvn functions succeeded\n", checks, callCount);
    }
    return EXIT_SUCCESS;
}
