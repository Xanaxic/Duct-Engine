#include "system.h"
#include "world.h"

namespace duct::ecs {

System::System(World& world) : world_(world) {}

} // namespace duct::ecs
