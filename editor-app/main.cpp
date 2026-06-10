#include "app/editor_app.h"
#include "engine/core/core.h"

#include <iostream>

int main() {
    std::cout << "Duct Editor " << duct::core::VersionString() << '\n';

    auto result = duct::editor::RunEditor();
    if (result.IsErr()) {
        std::cerr << "Editor exited with error: " << result.GetMessage() << '\n';
        return 1;
    }
    return 0;
}
