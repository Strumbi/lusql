#include "common/tri.h"

#include <ostream>

namespace lusql {

std::string_view triName(Tri t) noexcept {
    switch (t) {
        case Tri::False:
            return "FALSE";
        case Tri::True:
            return "TRUE";
        case Tri::Unknown:
            return "UNKNOWN";
    }
    return "UNKNOWN";  // nedostižno za valjane enum vrijednosti
}

std::ostream& operator<<(std::ostream& os, Tri t) { return os << triName(t); }

}  // namespace lusql
