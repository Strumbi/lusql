#pragma once

// Trajni fixture za ctest executor_deps_selftest: sadrži točno 3 nedopuštena includea.
// Ne kompajlira se ni u jednom cilju; služi samo kao dokaz da provjera ovisnosti može pasti.

#include "engine/engine.h"
#include "sql/parser.h"
#include "storage/in_memory_storage.h"

// Dopušteni includei ne smiju se brojati kao prekršaj.
#include "common/tri.h"
#include "executor/operator.h"
#include <vector>
