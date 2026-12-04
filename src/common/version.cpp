#include "lusql/version.h"

#ifndef LUSQL_VERSION_STRING
#error "LUSQL_VERSION_STRING mora biti definiran iz CMakea"
#endif

namespace lusql {

std::string_view version() noexcept {
    return LUSQL_VERSION_STRING;
}

}  // namespace lusql
