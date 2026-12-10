#pragma once

// Trajni fixture za ctest cli_deps_selftest: sadrži točno 3 nedopuštena includea.
// Ne kompajlira se ni u jednom cilju; služi samo kao dokaz da provjera ovisnosti može pasti.

#include "common/compare.h"
#include "engine/ddl.h"
#include "executor/select.h"

// Dopušteni includei ne smiju se brojati kao prekršaj.
#include "cli/format.h"
#include "lusql/engine.h"
#include "ui/console.h"
#include <vector>
