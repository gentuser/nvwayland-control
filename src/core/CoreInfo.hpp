#pragma once

#include <string_view>

namespace nvwayland {

class CoreInfo {
public:
    static constexpr std::string_view kVersion = "0.1.0";
    static constexpr std::string_view kAppName = "nvwayland-control";
};

}  // namespace nvwayland
