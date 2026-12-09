#pragma once

// Trajni fixture za ctest public_api_deps_selftest: sadrži točno 3 nedopuštena includea.
// Ne kompajlira se ni u jednom cilju; služi samo kao dokaz da provjera ovisnosti može pasti.

#include "catalog/catalog.h"
#include "engine/ddl.h"
#include "sql/ast.h"

// Dopušteni includei ne smiju se brojati kao prekršaj.
#include "lusql/error.h"
#include "lusql/result.h"
#include <vector>
