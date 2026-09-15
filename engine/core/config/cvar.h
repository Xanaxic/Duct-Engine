#pragma once

#include "engine/core/config/cvar_flags.h"
#include "engine/core/config/cvar_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::config {

template <typename T> class CVar;

// Only LoadConfigFromTOML can construct this token; runtime callers use Set/SetFromString.
class CVarLoadToken {
  private:
    friend Result<void> LoadConfigFromTOML(const char* filePath);
    CVarLoadToken() = default;
};

class CVarBase {
  public:
    virtual ~CVarBase() = default;

    virtual const char* GetName() const = 0;
    virtual const char* GetDescription() const = 0;
    virtual CVarFlags GetFlags() const = 0;
    virtual const char* GetTypeInfo() const = 0;
    virtual std::string GetAsString() const = 0;
    virtual CVarSnapshotValue GetSnapshotValue() const = 0;
    /// bool CVars accept true/false/1/0/yes/no/on/off case-insensitively. This set is wider than
    /// the engine.toml subset, whose booleans accept only literal true/false; the two input
    /// formats are not unified.
    [[nodiscard]] virtual Result<void> SetFromString(const std::string& value) = 0;
    [[nodiscard]] virtual Result<void> LoadFromConfigString(const std::string& value,
                                                            CVarLoadToken token) = 0;
};

class CVarRegistry {
  public:
    [[nodiscard]] static CVarRegistry& Instance();

    [[nodiscard]] Result<void> Register(CVarBase* cvar);
    void Unregister(CVarBase* cvar) noexcept;

    [[nodiscard]] auto Get(std::string_view name) -> Result<std::reference_wrapper<CVarBase>>;
    [[nodiscard]] auto Get(std::string_view name) const
        -> Result<std::reference_wrapper<const CVarBase>>;
    [[nodiscard]] auto BuildSnapshot() const -> Result<CVarSnapshot>;
    void CheckOwnerThread() const noexcept;

    template <typename T>
    [[nodiscard]] auto GetAs(std::string_view name) -> Result<std::reference_wrapper<CVar<T>>> {
        auto cvar = Get(name);
        if (cvar.IsErr()) {
            return Result<std::reference_wrapper<CVar<T>>>::Err(std::move(cvar).TakeError());
        }

        auto* typed = dynamic_cast<CVar<T>*>(&cvar.Unwrap().get());
        if (typed == nullptr) {
            return Result<std::reference_wrapper<CVar<T>>>::Err(
                ErrorCode::InvalidData, "CVar type mismatch", duct::ErrorSubsystem::Core);
        }
        return Result<std::reference_wrapper<CVar<T>>>::Ok(std::ref(*typed));
    }

    template <typename Func> void ForEach(Func&& callback) {
        CheckOwnerThread();
        for (const std::string& name : orderedNames_) {
            auto cvar = Get(name);
            if (cvar.IsOk()) {
                callback(&cvar.Unwrap().get());
            }
        }
    }

    [[nodiscard]] std::size_t Count() const noexcept;

  private:
    template <typename T> friend class CVar;

    CVarRegistry()
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
        : ownerThread_(std::this_thread::get_id())
#endif
    {
    }

    std::map<std::string, CVarBase*> cvars_;
    std::vector<std::string> orderedNames_;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

// CVarRegistry indexes CVar objects but does not own them; CVar unregisters on destruction.
template <typename T> class CVar : public CVarBase {
  public:
    CVar(std::string_view name, T defaultValue, std::string_view description = "",
         CVarFlags flags = CVarFlags::None)
        : name_(name), description_(description), flags_(flags),
          value_(std::make_unique<T>(std::move(defaultValue))),
          snapshotValue_(std::make_unique<T>(*value_)) {
        const Result<void> registered = CVarRegistry::Instance().Register(this);
        if (registered.IsErr()) {
            Fatal("CVar", registered.GetError().Message());
        }
    }

    ~CVar() override { CVarRegistry::Instance().Unregister(this); }

    [[nodiscard]] T Get() const {
        CVarRegistry::Instance().CheckOwnerThread();
        return *value_;
    }

    [[nodiscard]] Result<void> Set(T newValue) {
        return ApplyValue(std::move(newValue), !HasFlag(flags_, CVarFlags::RequiresRestart));
    }

    const char* GetName() const override {
        CVarRegistry::Instance().CheckOwnerThread();
        return name_.c_str();
    }

    const char* GetDescription() const override {
        CVarRegistry::Instance().CheckOwnerThread();
        return description_.c_str();
    }

    CVarFlags GetFlags() const override {
        CVarRegistry::Instance().CheckOwnerThread();
        return flags_;
    }

    const char* GetTypeInfo() const override {
        CVarRegistry::Instance().CheckOwnerThread();
        return TypeName();
    }

    std::string GetAsString() const override;
    CVarSnapshotValue GetSnapshotValue() const override {
        CVarRegistry::Instance().CheckOwnerThread();
        return CVarSnapshotValue{*snapshotValue_};
    }
    [[nodiscard]] Result<void> SetFromString(const std::string& value) override;
    [[nodiscard]] Result<void> LoadFromConfigString(const std::string& value,
                                                    CVarLoadToken token) override;

  private:
    [[nodiscard]] Result<void> LoadConfigValue(T newValue) {
        return ApplyValue(std::move(newValue), true);
    }

    [[nodiscard]] Result<void> ApplyValue(T newValue, bool updateSnapshotValue) {
        CVarRegistry::Instance().CheckOwnerThread();
        if (HasFlag(flags_, CVarFlags::ReadOnly)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string("CVar is read-only: ") + name_,
                                     duct::ErrorSubsystem::Core);
        }
        *value_ = std::move(newValue);
        if (updateSnapshotValue) {
            *snapshotValue_ = *value_;
        }
        return Result<void>::Ok();
    }

    std::string name_;
    std::string description_;
    CVarFlags flags_;
    std::unique_ptr<T> value_;
    std::unique_ptr<T> snapshotValue_;

    static const char* TypeName();
};

template <> inline const char* CVar<int>::TypeName() {
    return "int";
}
template <> inline const char* CVar<float>::TypeName() {
    return "float";
}
template <> inline const char* CVar<bool>::TypeName() {
    return "bool";
}
template <> inline const char* CVar<std::string>::TypeName() {
    return "string";
}
template <> inline const char* CVar<duct::math::float4>::TypeName() {
    return "float4";
}

[[nodiscard]] Result<void> LoadConfigFromTOML(const char* filePath);

[[nodiscard]] Result<void> SaveConfigToTOML(const char* filePath);

} // namespace duct::config
