#pragma once
#include <string>

namespace ghost {

// Shortens text to at most `max` bytes without splitting a UTF-8 character.
inline std::string CutUtf8(std::string text, size_t max) {
    if (text.size() <= max) return text;
    while (max > 0 && (static_cast<unsigned char>(text[max]) & 0xC0) == 0x80) --max;
    text.resize(max);
    return text;
}

}  // namespace ghost
