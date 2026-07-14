#pragma once

#include <string>

namespace duct::editor {

// App-owned presentation state for a failure that returns startup to Project Manager.
// The surface receives these fields separately and never parses core diagnostic text.
struct ProjectManagerStartupError {
    std::string summary;
    std::string detail;
};

} // namespace duct::editor
