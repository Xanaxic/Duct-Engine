#include "engine/ui/editor_surfaces/project_list_projection_internal.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace duct::editor::project_manager {

namespace {

[[nodiscard]] constexpr auto AsciiLower(char value) noexcept -> char {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
}

[[nodiscard]] auto ContainsAsciiCaseInsensitive(std::string_view text,
                                                std::string_view search) noexcept -> bool {
    if (search.empty()) {
        return true;
    }
    if (search.size() > text.size()) {
        return false;
    }
    for (std::size_t offset = 0; offset + search.size() <= text.size(); ++offset) {
        bool matches = true;
        for (std::size_t index = 0; index < search.size(); ++index) {
            if (AsciiLower(text[offset + index]) != AsciiLower(search[index])) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto CompareAsciiCaseInsensitive(std::string_view left,
                                               std::string_view right) noexcept -> int {
    const auto count = std::min(left.size(), right.size());
    for (std::size_t index = 0; index < count; ++index) {
        const char leftValue = AsciiLower(left[index]);
        const char rightValue = AsciiLower(right[index]);
        if (leftValue < rightValue) {
            return -1;
        }
        if (leftValue > rightValue) {
            return 1;
        }
    }
    if (left.size() < right.size()) {
        return -1;
    }
    if (left.size() > right.size()) {
        return 1;
    }
    return 0;
}

} // namespace

auto ResolveProjectListProjection(std::span<const ProjectView> projects,
                                  std::string_view searchText, int sortPreset,
                                  int selectedSourceIndex) -> Result<ProjectListProjection> {
    if (sortPreset < 0 || sortPreset > 2) {
        return Result<ProjectListProjection>::Err(ErrorCode::InvalidData,
                                                  "ProjectManager project sort preset is invalid",
                                                  duct::ErrorSubsystem::Editor);
    }

    ProjectListProjection projection;
    projection.visibleSourceIndices.reserve(projects.size());
    for (std::size_t index = 0; index < projects.size(); ++index) {
        const auto& project = projects[index];
        if (ContainsAsciiCaseInsensitive(project.name, searchText) ||
            ContainsAsciiCaseInsensitive(project.path, searchText) ||
            ContainsAsciiCaseInsensitive(project.searchText, searchText)) {
            projection.visibleSourceIndices.push_back(index);
        }
    }

    if (sortPreset != 0) {
        std::sort(projection.visibleSourceIndices.begin(), projection.visibleSourceIndices.end(),
                  [projects, sortPreset](std::size_t leftIndex, std::size_t rightIndex) {
                      const auto& left = projects[leftIndex];
                      const auto& right = projects[rightIndex];
                      if (left.favorite != right.favorite) {
                          return left.favorite;
                      }
                      const auto leftValue = sortPreset == 1 ? left.name : left.path;
                      const auto rightValue = sortPreset == 1 ? right.name : right.path;
                      const int compared = CompareAsciiCaseInsensitive(leftValue, rightValue);
                      if (compared != 0) {
                          return compared < 0;
                      }
                      return left.stableId < right.stableId;
                  });
    }

    const bool selectionVisible =
        selectedSourceIndex >= 0 &&
        std::find(projection.visibleSourceIndices.begin(), projection.visibleSourceIndices.end(),
                  static_cast<std::size_t>(selectedSourceIndex)) !=
            projection.visibleSourceIndices.end();
    if (selectionVisible) {
        projection.selectedSourceIndex = selectedSourceIndex;
    } else if (!projection.visibleSourceIndices.empty()) {
        projection.selectedSourceIndex = static_cast<int>(projection.visibleSourceIndices.front());
    }
    return Result<ProjectListProjection>::Ok(std::move(projection));
}

} // namespace duct::editor::project_manager
