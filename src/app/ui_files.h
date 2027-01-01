#pragma once
#include <cstddef>

namespace ghost::app {

struct UiFile {
    const char* name;
    const unsigned char* data;
    size_t size;
};
extern const UiFile kUiFiles[];
extern const size_t kUiFileCount;

}  // namespace ghost::app
