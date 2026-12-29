#pragma once
#include "nx_mln_adapter.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MlnProgramCache_T* NxMlnNativeCache;
// Optional borrowed cache. Select before creating programs.
NxMlnStatus nx_mln_renderer_cache(NxMlnRenderer*,NxMlnDevice,NxMlnNativeCache);
#ifdef __cplusplus
}
#endif
