#include <nvn2maleoon/api.hpp>
#include "api_check.hpp"

using namespace nvn2maleoon;
using namespace nvn2maleoon::api;
int main(int argc, char** argv) {
    NullBackend backend;
    Device d;
    EntryPoint p;
    CHECK(nvnDeviceGetProcAddress(d,"nvnDeviceInitialize",p) == NX_MLN_BAD_STATE);
    OK(nvnDeviceInitialize(d,{},backend));
    size_t index = 0;
    std::string_view previous;
#define NVN2M_ENTRY(fn) do {                                         \
    const auto name = entryName(index++);                            \
    CHECK(name == #fn && previous < name);                           \
    OK(nvnDeviceGetProcAddress(d,name,p));                           \
    CHECK(p.get<decltype(fn)>() == &fn);                             \
    previous = name;                                                 \
} while (false);
#include "../src/entries.inl"
#undef NVN2M_ENTRY
    CHECK(index && index == entryCount() && entryName(index).empty());
    OK(nvnDeviceGetProcAddress(d,"nvnDeviceGetInteger",p));
    const auto query = p.get<decltype(nvnDeviceGetInteger)>();
    CHECK(query && !p.get<decltype(nvnDeviceInitialize)>());
    uint32_t value{};
    CHECK(query(d,DeviceLimit::ColorAttachments,value) == NX_MLN_OK && value == 1);
    CHECK(nvnDeviceGetProcAddress(d,"nvnCommandBufferUnknown",p) == NX_MLN_UNSUPPORTED && !p);
    CHECK(nvnDeviceGetProcAddress(d,"",p) == NX_MLN_BAD_ARGUMENT && !p);
    CHECK(nvnDeviceGetProcAddress(d,std::string_view("nvnDeviceGetInteger\0",20),p)
          == NX_MLN_BAD_ARGUMENT && !p);
    CHECK(nvnDeviceGetProcAddress(d,"nvnDevicegetInteger",p) == NX_MLN_UNSUPPORTED && !p);
    OK(nvnDeviceFinalize(d));
    return check_api::finish(argc,argv);
}
