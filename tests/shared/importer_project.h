#pragma once

#include <filesystem>
#include <fstream>

namespace duct::tests {

[[nodiscard]] inline auto CreateImporterProject(const std::filesystem::path& projectRoot)
    -> std::filesystem::path {
    const auto contentRoot = projectRoot / "Content";
    const auto configRoot = projectRoot / "Config";
    std::filesystem::create_directories(contentRoot);
    std::filesystem::create_directories(configRoot);

    std::ofstream(configRoot / "engine.toml") << "[rendering]\nmode = \"clear\"\n";

    const auto projectPath = projectRoot / "ImporterTest.ductproj";
    std::ofstream(projectPath) << "[project]\n"
                                  "version = 1\n"
                                  "id = \"16fcaa90-2a8f-47dd-bbf6-5e169877e741\"\n"
                                  "name = \"ImporterTest\"\n"
                                  "content_root = \"Content\"\n"
                                  "default_scene = \"Scenes/Main.ductscene\"\n"
                                  "engine_config = \"Config/engine.toml\"\n";
    return projectPath;
}

} // namespace duct::tests
