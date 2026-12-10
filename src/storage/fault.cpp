#include "storage/fault.h"

#include "lusql/error.h"

#include <csignal>
#include <cstdlib>
#include <cstring>
#include <string>

namespace lusql::fault {

namespace {

// Stanje jedne varijable okoline: zadnja viđena vrijednost (fiksni međuspremnik, da noexcept put
// ništa ne alocira) i brojač pogodaka za nju.
struct Tracker {
    char last[256] = {0};
    bool seen = false;
    unsigned long hits = 0;
};

// Vraća true ako točka `name` treba okinuti pri ovom pozivu.
bool shouldFire(Tracker& t, const char* envName, std::string_view name) noexcept {
    const char* v = std::getenv(envName);
    if (v == nullptr) {
        t.seen = false;
        t.hits = 0;
        t.last[0] = '\0';
        return false;
    }
    // Promjena vrijednosti resetira brojač.
    if (!t.seen || std::strncmp(t.last, v, sizeof t.last - 1) != 0) {
        std::strncpy(t.last, v, sizeof t.last - 1);
        t.last[sizeof t.last - 1] = '\0';
        t.seen = true;
        t.hits = 0;
    }
    // Razdvoji ime[:n]; sufiks je n samo ako se sastoji od znamenki (n >= 1).
    std::string_view spec(v);
    unsigned long target = 1;
    const auto colon = spec.rfind(':');
    if (colon != std::string_view::npos) {
        const std::string_view digits = spec.substr(colon + 1);
        bool ok = !digits.empty() && digits.size() <= 9;
        unsigned long n = 0;
        for (char c : digits) {
            if (c < '0' || c > '9') {
                ok = false;
                break;
            }
            n = n * 10 + static_cast<unsigned long>(c - '0');
        }
        if (ok && n >= 1) {
            target = n;
            spec = spec.substr(0, colon);
        }
    }
    if (spec != name)
        return false;
    ++t.hits;
    return t.hits == target;
}

Tracker crashTracker;
Tracker failTracker;

} // namespace

void crashPoint(std::string_view name) noexcept {
    if (shouldFire(crashTracker, "LUSQL_CRASH_AT", name))
        std::raise(SIGKILL);
}

void failPoint(std::string_view name) {
    if (shouldFire(failTracker, "LUSQL_FAIL_AT", name))
        throw errors::internal("storage: injected failure at " + std::string(name));
}

} // namespace lusql::fault
