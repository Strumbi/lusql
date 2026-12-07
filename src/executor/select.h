#pragma once

// Izvršavanje SELECT-a (faza 9, odjeljak 9b): plan -> operatori -> materijalizirani rezultat.
//
// Engine (faza 10) radi: bind -> rowCountsOf -> planner::planSelect -> runSelect.
// Planer ne ovisi o storageu; brojeve redaka mu ovdje priprema executor.

#include <cstddef>
#include <string>
#include <vector>

#include "analyzer/bound.h"
#include "lusql/value.h"
#include "planner/plan.h"
#include "storage/storage_engine.h"

namespace lusql::executor {

struct SelectResult {
    std::vector<std::string> columns; // OutputColumn::name, redoslijedom iz upita
    std::vector<Row> rows;
};

// rowCount po slotu za heuristiku redoslijeda joina. Za jednu tablicu vraća prazno i ne dira
// storage (heuristika tada nema što birati).
std::vector<std::size_t> rowCountsOf(const bound::BoundSelect& s, StorageEngine& storage);

// Gradi stablo iz plana, open(), iscrpi next(), close(). Red čija širina nije jednaka broju
// stupaca rezultata daje internal. `s` (izrazi) mora biti ista naredba iz koje je plan nastao.
SelectResult runSelect(const bound::BoundSelect& s, const planner::PlanNode& plan,
                       StorageEngine& storage);

} // namespace lusql::executor
