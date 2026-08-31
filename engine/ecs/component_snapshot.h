#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/ecs/world.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace duct::ecs {

class ErasedComponentBlob final {
  public:
    ErasedComponentBlob() noexcept = default;
    ~ErasedComponentBlob();

    ErasedComponentBlob(const ErasedComponentBlob&) = delete;
    auto operator=(const ErasedComponentBlob&) -> ErasedComponentBlob& = delete;
    ErasedComponentBlob(ErasedComponentBlob&&) noexcept;
    auto operator=(ErasedComponentBlob&&) noexcept -> ErasedComponentBlob&;

    [[nodiscard]] auto Type() const noexcept -> ComponentTypeId { return type_; }
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value_ != nullptr; }

  private:
    struct Concept {
        virtual ~Concept() = default;
        [[nodiscard]] virtual auto Data() const noexcept -> const void* = 0;
    };

    template <typename T> struct Model final : Concept {
        explicit Model(T value) : value_(std::move(value)) {}
        [[nodiscard]] auto Data() const noexcept -> const void* override { return &value_; }
        T value_;
    };

    template <typename T> static auto Make(ComponentTypeId type, T value) -> ErasedComponentBlob {
        ErasedComponentBlob result;
        result.type_ = type;
        result.value_ = std::make_unique<Model<T>>(std::move(value));
        return result;
    }

    [[nodiscard]] auto Data() const noexcept -> const void*;

    ComponentTypeId type_{};
    std::unique_ptr<Concept> value_;

    friend class ComponentSnapshotRegistry;
};

class ComponentSnapshotRegistry final {
  public:
    ComponentSnapshotRegistry() = default;
    ~ComponentSnapshotRegistry() = default;

    ComponentSnapshotRegistry(const ComponentSnapshotRegistry&) = delete;
    auto operator=(const ComponentSnapshotRegistry&) -> ComponentSnapshotRegistry& = delete;
    ComponentSnapshotRegistry(ComponentSnapshotRegistry&&) noexcept = default;
    auto operator=(ComponentSnapshotRegistry&&) noexcept -> ComponentSnapshotRegistry& = default;

    template <typename T, typename SnapshotT, typename CaptureFn, typename RestoreFn>
    auto Register(std::string_view diagnosticName, CaptureFn&& capture, RestoreFn&& restore)
        -> Result<void>;

    template <typename T> auto RegisterCopyable() -> Result<void>;

    [[nodiscard]] auto Contains(ComponentTypeId type) const noexcept -> bool;
    [[nodiscard]] auto GetDiagnosticName(ComponentTypeId type) const noexcept
        -> std::optional<std::string_view>;

    [[nodiscard]] auto Clone(ComponentTypeId type, const void* instance) const
        -> Result<ErasedComponentBlob>;

    [[nodiscard]] auto Restore(World& world, EntityHandle entity,
                               const ErasedComponentBlob& blob) const -> Result<void>;

  private:
    struct Entry {
        std::string diagnosticName{};
        std::function<Result<ErasedComponentBlob>(const void*)> capture;
        std::function<Result<void>(World&, EntityHandle, const ErasedComponentBlob&)> restore;
    };

    std::unordered_map<ComponentTypeId, Entry> entries_;
};

template <typename T, typename SnapshotT, typename CaptureFn, typename RestoreFn>
auto ComponentSnapshotRegistry::Register(std::string_view diagnosticName, CaptureFn&& capture,
                                         RestoreFn&& restore) -> Result<void> {
    const auto type = ComponentTypeIdOf<T>();
    if (entries_.find(type) != entries_.end()) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Component snapshot codec already registered for " +
                                     std::string(diagnosticName),
                                 duct::ErrorSubsystem::ECS);
    }

    auto captureFunction = std::forward<CaptureFn>(capture);
    auto restoreFunction = std::forward<RestoreFn>(restore);
    Entry entry;
    entry.diagnosticName = std::string(diagnosticName);
    entry.capture = [captureFunction = std::move(captureFunction),
                     type](const void* instance) mutable -> Result<ErasedComponentBlob> {
        if (instance == nullptr) {
            return Result<ErasedComponentBlob>::Err(ErrorCode::InvalidData,
                                                    "Cannot snapshot a null component instance",
                                                    duct::ErrorSubsystem::ECS);
        }
        auto captured = captureFunction(*static_cast<const T*>(instance));
        if (captured.IsErr()) {
            return Result<ErasedComponentBlob>::Err(std::move(captured).TakeError());
        }
        return Result<ErasedComponentBlob>::Ok(
            ErasedComponentBlob::Make<SnapshotT>(type, std::move(captured).Unwrap()));
    };
    entry.restore = [restoreFunction = std::move(restoreFunction),
                     type](World& world, EntityHandle entity,
                           const ErasedComponentBlob& blob) mutable -> Result<void> {
        if (blob.Type() != type || !blob.IsValid() || blob.Data() == nullptr) {
            return Result<void>::Err(ErrorCode::ComponentTypeMismatch,
                                     "Component snapshot blob identity does not match its codec",
                                     duct::ErrorSubsystem::ECS);
        }
        return restoreFunction(world, entity, *static_cast<const SnapshotT*>(blob.Data()));
    };
    entries_.emplace(type, std::move(entry));
    return Result<void>::Ok();
}

template <typename T> auto ComponentSnapshotRegistry::RegisterCopyable() -> Result<void> {
    const auto type = ComponentTypeIdOf<T>();
    if (entries_.find(type) != entries_.end()) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Component snapshot codec is already registered",
                                 duct::ErrorSubsystem::ECS);
    }
    if constexpr (!std::is_copy_constructible_v<T>) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RegisterCopyable requires a copy-constructible component",
                                 duct::ErrorSubsystem::ECS);
    } else {
        return Register<T, T>(
            detail::ComponentDiagnosticName<T>(),
            [](const T& value) -> Result<T> { return Result<T>::Ok(value); },
            [](World& world, EntityHandle entity, const T& value) -> Result<void> {
                if (auto* existing = world.TryGetComponent<T>(entity); existing != nullptr) {
                    if constexpr (std::is_copy_assignable_v<T>) {
                        *existing = value;
                        return Result<void>::Ok();
                    } else {
                        return Result<void>::Err(
                            ErrorCode::InvalidData,
                            "Registered copyable component is not copy-assignable",
                            duct::ErrorSubsystem::ECS);
                    }
                }
                auto added = world.AddComponent<T>(entity, value);
                if (added.IsErr()) {
                    return Result<void>::Err(std::move(added).TakeError());
                }
                return Result<void>::Ok();
            });
    }
}

} // namespace duct::ecs
