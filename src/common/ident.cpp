#include "common/ident.h"

#include <cstddef>

namespace lusql {

std::string identKey(std::string_view s) {
    std::string key(s);
    for (char& c : key) {
        c = asciiLower(c);
    }
    return key;
}

bool identEquals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (asciiLower(a[i]) != asciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

} // namespace lusql
