#pragma once

// Trajni fixture za ctest engine_deps_selftest: sadrži točno 3 nedopuštena includea.
// Ne kompajlira se ni u jednom cilju; služi samo kao dokaz da provjera ovisnosti može pasti.

#include "cli/repl.h"
#include "executor/operators.h"
#include "index/hash_index.h"

// Dopušteni includei ne smiju se brojati kao prekršaj.
#include "analyzer/binder.h"
#include "catalog/catalog.h"
#include "common/tri.h"
#include "engine/ddl.h"
#include "executor/select.h"
#include "lusql/engine.h"
#include "planner/planner.h"
#include "sql/parser.h"
#include "storage/storage_engine.h"
#include <vector>
