#pragma once

// Trajni fixture za ctest planner_deps_selftest: sadrži točno 3 nedopuštena includea.
// Ne kompajlira se ni u jednom cilju; služi samo kao dokaz da provjera ovisnosti može pasti.

#include "executor/operator.h"
#include "index/index.h"
#include "storage/storage_engine.h"

// Dopušteni includei ne smiju se brojati kao prekršaj.
#include "analyzer/bound.h"
#include "common/compare.h"
#include "planner/slot_layout.h"
#include <vector>
