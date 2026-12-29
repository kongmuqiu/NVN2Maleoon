// SPDX-License-Identifier: MIT
#include <nvn2maleoon/program.hpp>

namespace nvn2maleoon::api {
namespace {
Status create(void* user, const NxMlnProgramDesc& desc, Handle& out) noexcept {
    return nx_mln_program(static_cast<NxMlnRenderer*>(user), &desc, &out);
}
Status release(void* user, Handle id) noexcept {
    return nx_mln_release(static_cast<NxMlnRenderer*>(user), id);
}
} // namespace

Status nativeProgramOperations(NxMlnRenderer* renderer, ProgramOperations& out) noexcept {
    if (!renderer) return NX_MLN_BAD_ARGUMENT;
    out = {renderer, create, release};
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::api
