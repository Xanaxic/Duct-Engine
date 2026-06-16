#include "system.h"
#include "world.h"

namespace duct::ecs {

System::System(World& world) : world_(world) {}

auto System::LastError() const -> Result<void> {
    return Result<void>::Ok();
}

} // namespace duct::ecs
