#pragma once

// Trajni fixture za ctest ui_deps_selftest: sadrži točno 3 nedopuštena includea.
// Ne kompajlira se ni u jednom cilju; služi samo kao dokaz da provjera ovisnosti može pasti.
// UI smije uključivati samo ui/ i lusql/ (i std); ni cli/, ni common/, ni unutrašnjost enginea.

#include "cli/format.h"
#include "common/compare.h"
#include "executor/select.h"

// Dopušteni includei ne smiju se brojati kao prekršaj.
#include "lusql/engine.h"
#include "ui/json.h"
#include <vector>
