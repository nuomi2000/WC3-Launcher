#pragma once

namespace WfeSourceRender {
// The callback runs after the native renderer on its owner thread. It must not
// retain native UI pointers across the corresponding leaving callback.
// An optional preparation callback runs before native drawing (e.g. cursor
// model transforms). Reentrant rendering forwards the renderer without either
// source callback; the guard spans preparation, native draw and the post pulse.
const char* Initialize(void (*pulse)(),void (*before)()=nullptr);
}
