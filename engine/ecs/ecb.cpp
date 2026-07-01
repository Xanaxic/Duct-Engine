#include "ecb.h"
#include "world.h"

#include <algorithm>
#include <utility>

namespace duct::ecs {

class ECB::Impl {
public:
    World& world;
    // One command list per logical stream. Sequential execution records only
    // into stream 0.
    std::vector<std::vector<Command>> streams;

    Impl(World& w, std::size_t streamCount)
        : world(w), streams(streamCount == 0 ? 1 : streamCount) {}
};

ECB::ECB(World& world, std::size_t streamCount)
    : impl_(std::make_unique<Impl>(world, streamCount)) {}

ECB::~ECB() = default;

auto ECB::CreateEntity(std::size_t streamIndex) -> Result<void> {
    Command command;
    command.op = Op::CreateEntity;
    command.entity = EntityHandle{};
    return Enqueue(streamIndex, std::move(command));
}

auto ECB::DestroyEntity(EntityHandle entity, std::size_t streamIndex) -> Result<void> {
    Command command;
    command.op = Op::DestroyEntity;
    command.entity = entity;
    return Enqueue(streamIndex, std::move(command));
}

auto ECB::ValidateStreamIndex(std::size_t streamIndex) const -> Result<void> {
    if (streamIndex >= impl_->streams.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ECB stream index is out of range");
    }
    return Result<void>::Ok();
}

auto ECB::Enqueue(std::size_t streamIndex, Command&& command) -> Result<void> {
    auto streamResult = ValidateStreamIndex(streamIndex);
    if (streamResult.IsErr()) {
        return streamResult;
    }

    impl_->streams[streamIndex].push_back(std::move(command));
    return Result<void>::Ok();
}

auto ECB::Playback() -> Result<void> {
    // Deterministic merge: stream 0 fully, then stream 1, etc.; within a stream,
    // submission order. Independent of how commands were distributed by workers.
    std::string failures;
    std::size_t failureCount = 0;
    ErrorCode firstError = ErrorCode::Unknown;
    bool hasFirstError = false;

    const auto recordFailure = [&](std::size_t streamIdx, std::size_t cmdIdx,
                                   const Command& cmd, ErrorCode code,
                                   std::string_view message) {
        ++failureCount;
        if (!hasFirstError) {
            firstError = code;
            hasFirstError = true;
        }
        if (!failures.empty()) {
            failures += "; ";
        }
        failures += "[stream " + std::to_string(streamIdx) + " cmd " +
                    std::to_string(cmdIdx) + " op " +
                    std::to_string(static_cast<int>(cmd.op)) + " comp " +
                    std::to_string(cmd.componentType) + " entity " +
                    std::to_string(cmd.entity.index) + ":" +
                    std::to_string(cmd.entity.generation) + "] " +
                    std::string(message);
    };

    for (std::size_t s = 0; s < impl_->streams.size(); ++s) {
        auto& stream = impl_->streams[s];
        for (std::size_t c = 0; c < stream.size(); ++c) {
            auto& cmd = stream[c];
            switch (cmd.op) {
            case Op::CreateEntity: {
                (void)impl_->world.CreateEntity(); // create cannot fail
                break;
            }
            case Op::DestroyEntity: {
                auto result = impl_->world.DestroyEntity(cmd.entity);
                if (result.IsErr()) {
                    recordFailure(s, c, cmd, result.GetError(), result.GetMessage());
                }
                break;
            }
            case Op::AddComponent: {
                auto result = cmd.applyAdd(impl_->world, cmd.entity, cmd.data.get());
                if (result.IsErr()) {
                    recordFailure(s, c, cmd, result.GetError(), result.GetMessage());
                }
                break;
            }
            case Op::RemoveComponent: {
                auto result = cmd.remove(impl_->world, cmd.entity);
                if (result.IsErr()) {
                    recordFailure(s, c, cmd, result.GetError(), result.GetMessage());
                }
                break;
            }
            }
        }
    }

    Clear();

    if (failureCount > 0) {
        return Result<void>::Err(firstError,
                                 std::to_string(failureCount) +
                                     " ECB command(s) failed during playback: " + failures);
    }
    return Result<void>::Ok();
}

void ECB::Clear() {
    for (auto& stream : impl_->streams) {
        stream.clear();
    }
}

auto ECB::IsEmpty() const noexcept -> bool {
    for (const auto& stream : impl_->streams) {
        if (!stream.empty()) {
            return false;
        }
    }
    return true;
}

auto ECB::StreamCount() const noexcept -> std::size_t {
    return impl_->streams.size();
}

} // namespace duct::ecs
