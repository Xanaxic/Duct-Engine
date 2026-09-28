#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

namespace duct::rhi::d3d12 {

void SetObjectName(ID3D12Object& object, const char* name, bool enableDebugLabels) noexcept;

} // namespace duct::rhi::d3d12
