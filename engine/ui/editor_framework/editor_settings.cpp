#include "editor_settings.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <string>

namespace duct::editor_framework {

namespace {
constexpr log::Category kLogCategory{"EditorSettings"};

// ---------------------------------------------------------------------------
// JSON keys (schema v1)
// ---------------------------------------------------------------------------
constexpr const char* kKeyVersion           = "version";
constexpr const char* kKeyViewportCamera    = "viewportCamera";
constexpr const char* kKeyMoveSpeed         = "moveSpeed";
constexpr const char* kKeyBoostMultiplier   = "boostMultiplier";
constexpr const char* kKeyMouseSensitivity  = "mouseSensitivity";
constexpr const char* kKeyMinMoveSpeed      = "minMoveSpeed";
constexpr const char* kKeyMaxMoveSpeed      = "maxMoveSpeed";
constexpr const char* kKeySpeedAdjustFactor = "speedAdjustFactor";

// Helper: extract a float from a JSON object, returning defaultVal if missing.
[[nodiscard]] float OptFloat(const nlohmann::json& obj, const char* key, float defaultVal) {
    if (!obj.contains(key)) {
        return defaultVal;
    }
    const auto& v = obj.at(key);
    if (!v.is_number()) {
        return defaultVal;
    }
    return v.get<float>();
}

// Parse viewportCamera subsection.
[[nodiscard]] auto ParseViewportCamera(const nlohmann::json& root)
    -> editor::EditorViewportCameraTuning {
    editor::EditorViewportCameraTuning def{};
    if (!root.contains(kKeyViewportCamera) || !root.at(kKeyViewportCamera).is_object()) {
        return def;
    }
    const auto& vc = root.at(kKeyViewportCamera);
    editor::EditorViewportCameraTuning t;
    t.moveSpeed         = OptFloat(vc, kKeyMoveSpeed,         def.moveSpeed);
    t.boostMultiplier   = OptFloat(vc, kKeyBoostMultiplier,   def.boostMultiplier);
    t.mouseSensitivity  = OptFloat(vc, kKeyMouseSensitivity,  def.mouseSensitivity);
    t.minMoveSpeed      = OptFloat(vc, kKeyMinMoveSpeed,      def.minMoveSpeed);
    t.maxMoveSpeed      = OptFloat(vc, kKeyMaxMoveSpeed,      def.maxMoveSpeed);
    t.speedAdjustFactor = OptFloat(vc, kKeySpeedAdjustFactor, def.speedAdjustFactor);
    // Clamp to legal domains after reading.
    editor::ClampCameraTuning(t);
    return t;
}

} // namespace

auto LoadEditorSettings(const std::filesystem::path& path) -> Result<EditorSettings> {
    EditorSettings defaults{};

    if (!std::filesystem::exists(path)) {
        // Missing file is Ok — use defaults.
        DUCT_LOG_INFO(kLogCategory, "editor_settings.json not found — using defaults (%s)",
                      path.generic_string().c_str());
        return Result<EditorSettings>::Ok(defaults);
    }

    std::ifstream file(path);
    if (!file.is_open()) {
        return Result<EditorSettings>::Err(
            ErrorCode::FileNotFound,
            "editor_settings.json: cannot open " + path.generic_string());
    }

    nlohmann::json root;
    try {
        file >> root;
    } catch (const nlohmann::json::parse_error& e) {
        // Corrupted JSON: return Err; caller rebuilds from defaults.
        DUCT_LOG_ERROR(kLogCategory,
                       "editor_settings.json corrupted (%s) — will rebuild from defaults",
                       e.what());
        return Result<EditorSettings>::Err(
            ErrorCode::InvalidData,
            "editor_settings.json corrupted: " + std::string(e.what()));
    }

    if (!root.is_object()) {
        DUCT_LOG_ERROR(kLogCategory, "editor_settings.json: root is not a JSON object");
        return Result<EditorSettings>::Err(ErrorCode::InvalidData,
                                           "editor_settings.json: root is not an object");
    }

    EditorSettings s{};

    // Read version.
    if (root.contains(kKeyVersion) && root.at(kKeyVersion).is_number_integer()) {
        s.version = root.at(kKeyVersion).get<int>();
    }

    // Version migration: for any version < current, parse what we can and
    // fill missing fields with struct defaults.  Unknown future versions are
    // forward-compatible (extra fields ignored, existing fields used).
    if (s.version < EditorSettings::kCurrentVersion) {
        DUCT_LOG_INFO(kLogCategory,
                      "editor_settings.json: version %d < current %d, migrating",
                      s.version, EditorSettings::kCurrentVersion);
    }
    s.version = EditorSettings::kCurrentVersion;  // normalise after migration

    s.viewportCamera = ParseViewportCamera(root);
    return Result<EditorSettings>::Ok(std::move(s));
}

auto SaveEditorSettingsAtomic(const EditorSettings& settings, const std::filesystem::path& path)
    -> Result<void> {
    // Build JSON.
    nlohmann::json root;
    root[kKeyVersion] = EditorSettings::kCurrentVersion;

    nlohmann::json vc;
    vc[kKeyMoveSpeed]         = settings.viewportCamera.moveSpeed;
    vc[kKeyBoostMultiplier]   = settings.viewportCamera.boostMultiplier;
    vc[kKeyMouseSensitivity]  = settings.viewportCamera.mouseSensitivity;
    vc[kKeyMinMoveSpeed]      = settings.viewportCamera.minMoveSpeed;
    vc[kKeyMaxMoveSpeed]      = settings.viewportCamera.maxMoveSpeed;
    vc[kKeySpeedAdjustFactor] = settings.viewportCamera.speedAdjustFactor;
    root[kKeyViewportCamera]  = std::move(vc);

    const bool isNewFile = !std::filesystem::exists(path);

    // Ensure parent directory exists.
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "editor_settings: cannot create directory " +
                path.parent_path().generic_string() + ": " + ec.message());
    }

    // Atomic write: temp file → rename.
    const auto tempPath = std::filesystem::path(path.parent_path()) /
                          (path.filename().generic_string() + ".tmp");

    {
        std::ofstream tmp(tempPath);
        if (!tmp.is_open()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "editor_settings: cannot write temp file " + tempPath.generic_string());
        }
        tmp << root.dump(2);
        if (!tmp) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "editor_settings: write error on temp file");
        }
    }

    std::filesystem::rename(tempPath, path, ec);
    if (ec) {
        std::filesystem::remove(tempPath, ec);
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "editor_settings: atomic rename failed: " + ec.message());
    }

    if (isNewFile) {
        DUCT_LOG_INFO(kLogCategory, "Generated default editor_settings.json at %s",
                      path.generic_string().c_str());
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
