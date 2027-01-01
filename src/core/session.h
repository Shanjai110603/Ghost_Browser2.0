#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "core/tab_model.h"

namespace ghost {

struct SavedTab {
    std::string url;
    std::string title;
};
struct SavedSession {
    std::vector<SavedTab> tabs;
    size_t active = 0;
};

// Only Normal tabs showing web pages are written.
std::string SerializeSession(const TabModel& model);
// Never throws; drops anything that is not a plain web URL.
SavedSession ParseSession(std::string_view json);

}  // namespace ghost
