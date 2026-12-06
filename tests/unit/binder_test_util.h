#pragma once

// Zajednička fixture-pomagala za testove bindera (§14 fixture, bez storagea).

#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "analyzer/binder.h"
#include "analyzer/bound_printer.h"
#include "catalog/catalog.h"
#include "lusql/error.h"
#include "sql/parser.h"

namespace lusql::testutil {

inline Catalog makeFixtureCatalog() {
    Catalog cat;
    cat.createTable("users", {{"id", Type::Integer},
                              {"name", Type::Text},
                              {"age", Type::Integer},
                              {"city_id", Type::Integer}});
    cat.createTable("cities", {{"id", Type::Integer}, {"name", Type::Text}});
    cat.createTable("orders",
                    {{"id", Type::Integer}, {"user_id", Type::Integer}, {"total", Type::Integer}});
    return cat;
}

inline bound::BoundStmtPtr bindSql(const Catalog& cat, std::string_view sql) {
    auto stmt = parseStatement(sql);
    return analyzer::Binder(cat).bind(*stmt);
}

// Provjerava i vrstu i doslovan tekst poruke.
inline void expectErr(const Catalog& cat, std::string_view sql, ErrorKind kind,
                      const std::string& msg) {
    try {
        bindSql(cat, sql);
        ADD_FAILURE() << "očekivana greška, ali bind je prošao: " << sql;
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), kind) << sql;
        EXPECT_EQ(std::string(e.what()), msg) << sql;
    }
}

} // namespace lusql::testutil
