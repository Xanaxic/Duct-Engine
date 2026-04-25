#pragma once

#include "../error/result.h"

#include <string>

namespace duct {
namespace io {

class PhysicalFileSystem {
public:
    [[nodiscard]] Result<std::string> ReadTextFile(const std::string& path) const {
        return Result<std::string>::Err(ErrorCode::FileNotFound, path);
    }
};

} // namespace io
} // namespace duct
