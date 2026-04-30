#include "ecb.h"
#include "world.h"

#include <utility>

namespace duct::ecs {

class ECB::Impl {
public:
    World& world;
    std::vector<Command> commands;

    explicit Impl(World& w) : world(w) {}
};

ECB::ECB(World& world) : impl_(std::make_unique<Impl>(world)) {}

ECB::~ECB() = default;

void ECB::CreateEntity() {
    Enqueue([](World& world) {
        (void)world.CreateEntity();
    });
}

void ECB::DestroyEntity(EntityHandle entity) {
    Enqueue([entity](World& world) {
        (void)world.DestroyEntity(entity);
    });
}

void ECB::Playback() {
    for (auto& cmd : impl_->commands) {
        cmd(impl_->world);
    }
    impl_->commands.clear();
}

void ECB::Clear() {
    impl_->commands.clear();
}

bool ECB::IsEmpty() const noexcept {
    return impl_->commands.empty();
}

void ECB::Enqueue(Command command) {
    impl_->commands.push_back(std::move(command));
}

} // namespace duct::ecs
