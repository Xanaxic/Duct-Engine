#include "rhi_gpu_allocation_internal.h"

namespace duct::rhi {

auto ToString(GpuAllocationDomain domain) noexcept -> const char* {
    switch (domain) {
    case GpuAllocationDomain::DeviceLocal:
        return "DeviceLocal";
    case GpuAllocationDomain::DeviceLocalHostVisible:
        return "DeviceLocalHostVisible";
    case GpuAllocationDomain::Upload:
        return "Upload";
    case GpuAllocationDomain::Readback:
        return "Readback";
    case GpuAllocationDomain::TransientFrame:
        return "TransientFrame";
    case GpuAllocationDomain::BackendPrivate:
        return "BackendPrivate";
    case GpuAllocationDomain::Count:
        break;
    }
    return "Unknown";
}

auto ToString(GpuAllocationResourceKind kind) noexcept -> const char* {
    switch (kind) {
    case GpuAllocationResourceKind::Buffer:
        return "Buffer";
    case GpuAllocationResourceKind::Texture:
        return "Texture";
    case GpuAllocationResourceKind::BackendPrivate:
        return "BackendPrivate";
    }
    return "Unknown";
}

auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> GpuAllocationDomain {
    switch (usage) {
    case MemoryUsage::GpuOnly:
        return GpuAllocationDomain::DeviceLocal;
    case MemoryUsage::CpuToGpu:
        return GpuAllocationDomain::Upload;
    case MemoryUsage::GpuToCpu:
        return GpuAllocationDomain::Readback;
    }
    return GpuAllocationDomain::DeviceLocal;
}

auto DomainForGpuMemoryDomain(GpuMemoryDomain domain) noexcept -> GpuAllocationDomain {
    switch (domain) {
    case GpuMemoryDomain::DeviceLocal:
    case GpuMemoryDomain::AccelerationStructure:
    case GpuMemoryDomain::AccelerationStructureScratch:
        return GpuAllocationDomain::DeviceLocal;
    case GpuMemoryDomain::DeviceLocalHostVisible:
        return GpuAllocationDomain::DeviceLocalHostVisible;
    case GpuMemoryDomain::Upload:
        return GpuAllocationDomain::Upload;
    case GpuMemoryDomain::Readback:
        return GpuAllocationDomain::Readback;
    case GpuMemoryDomain::TransientFrame:
        return GpuAllocationDomain::TransientFrame;
    case GpuMemoryDomain::BackendPrivate:
        return GpuAllocationDomain::BackendPrivate;
    }
    return GpuAllocationDomain::DeviceLocal;
}

} // namespace duct::rhi
