#pragma once
#include <nvn2maleoon/device.hpp>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string_view>

// Keep the observed set separate from the registry. Only calls that
// returned the expected success and ran all the checks will be listed.
namespace check_api {
inline std::set<std::string_view> passed;
inline size_t checks{};
inline void check(bool ok, const char* expression, int line) {
    ++checks;
    if (!ok) {
        std::fprintf(stderr,"line %d failed: %s\n",line,expression);
        std::exit(EXIT_FAILURE);
    }
}
inline void success(nvn2maleoon::Status code, const char* expression, int line) {
    check(code == NX_MLN_OK,expression,line);
    const std::string_view s{expression};
    if (s.substr(0,3) == "nvn") passed.insert(s.substr(0,s.find('(')));
}
inline int finish(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--list") {
        for (auto name : passed) std::printf("%.*s\n",int(name.size()),name.data());
    } else std::printf("%zu checks passed, %zu distinct calls succeeded\n",checks,passed.size());
    return EXIT_SUCCESS;
}
} // namespace check_api
#define CHECK(expr) check_api::check(bool(expr), #expr, __LINE__)
#define OK(expr) check_api::success((expr), #expr, __LINE__)
