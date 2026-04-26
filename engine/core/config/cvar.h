#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace duct::config {

template <typename T>
class CVar;

enum class CVarFlags : uint32_t {
    None = 0,
    Archive = 1,
    ReadOnly = 2,
    RequiresRestart = 4,
};

inline constexpr CVarFlags operator|(CVarFlags a, CVarFlags b) {
    return static_cast<CVarFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline constexpr CVarFlags operator&(CVarFlags a, CVarFlags b) {
    return static_cast<CVarFlags>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

class CVarBase {
public:
    virtual ~CVarBase() = default;

    virtual const char* GetName() const = 0;
    virtual const char* GetDescription() const = 0;
    virtual CVarFlags GetFlags() const = 0;
    virtual const char* GetTypeInfo() const = 0;
    virtual std::string GetAsString() const = 0;
    [[nodiscard]] virtual Result<void> SetFromString(const std::string& value) = 0;
};

class CVarRegistry {
public:
    [[nodiscard]] static CVarRegistry& Instance();

    [[nodiscard]] Result<void> Register(CVarBase* cvar);
    void Unregister(CVarBase* cvar) noexcept;

    [[nodiscard]] CVarBase* Get(const char* name);
    [[nodiscard]] const CVarBase* Get(const char* name) const;

    template <typename T>
    [[nodiscard]] CVar<T>* GetAs(const char* name) {
        return dynamic_cast<CVar<T>*>(Get(name));
    }

    template <typename Func>
    void ForEach(Func&& callback) {
        for (const std::string& name : orderedNames_) {
            if (CVarBase* cvar = Get(name.c_str())) {
                callback(cvar);
            }
        }
    }

    [[nodiscard]] std::size_t Count() const noexcept;

private:
    CVarRegistry() = default;

    std::map<std::string, CVarBase*> cvars_;
    std::vector<std::string> orderedNames_;
};

// CVarRegistry indexes CVar objects but does not own them; CVar unregisters on destruction.
template <typename T>
class CVar : public CVarBase {
public:
    CVar(const char* name, T defaultValue, const char* description = "",
         CVarFlags flags = CVarFlags::None)
                : name_(name), description_(description), flags_(flags),
                    value_(std::make_unique<T>(std::move(defaultValue))),
                    defaultValue_(std::make_unique<T>(*value_)) {
        const Result<void> registered = CVarRegistry::Instance().Register(this);
        if (registered.IsErr()) {
            Fatal("CVar", registered.GetMessage());
        }
    }

    ~CVar() override { CVarRegistry::Instance().Unregister(this); }

    [[nodiscard]] T Get() const {
        return *value_;
    }

    [[nodiscard]] Result<void> Set(T newValue) {
        if ((flags_ & CVarFlags::ReadOnly) != CVarFlags::None) {
            return Result<void>::Err(
                ErrorCode::InvalidData, std::string("CVar is read-only: ") + name_);
        }
        *value_ = std::move(newValue);
        return Result<void>::Ok();
    }

    const char* GetName() const override {
        return name_;
    }

    const char* GetDescription() const override {
        return description_;
    }

    CVarFlags GetFlags() const override {
        return flags_;
    }

    const char* GetTypeInfo() const override {
        return TypeName();
    }

    std::string GetAsString() const override;
    [[nodiscard]] Result<void> SetFromString(const std::string& value) override;

private:
    const char* name_;
    const char* description_;
    CVarFlags flags_;
    std::unique_ptr<T> value_;
    std::unique_ptr<T> defaultValue_;

    static const char* TypeName();
};

template <> inline const char* CVar<int>::TypeName() { return "int"; }
template <> inline const char* CVar<float>::TypeName() { return "float"; }
template <> inline const char* CVar<bool>::TypeName() { return "bool"; }
template <> inline const char* CVar<std::string>::TypeName() { return "string"; }
template <> inline const char* CVar<duct::math::float4>::TypeName() { return "float4"; }

[[nodiscard]] Result<void> LoadConfigFromTOML(const char* filePath);

[[nodiscard]] Result<void> SaveConfigToTOML(const char* filePath);

} // namespace duct::config
