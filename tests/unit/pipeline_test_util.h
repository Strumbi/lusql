#pragma once

// Pomagala za testove faze 9c: puni put komponenti
// parse -> bind -> (rowCountsOf -> planSelect | planTableAccess) -> izvršenje.
// Nije Engine::execute (to dolazi u fazi 10): svaki poziv runSql ponovno prolazi parse, bind i
// plan.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "analyzer/binder.h"
#include "binder_test_util.h"
#include "catalog/catalog.h"
#include "engine/ddl.h"
#include "executor/dml.h"
#include "executor/select.h"
#include "index/index.h"
#include "lusql/error.h"
#include "planner/planner.h"
#include "sql/parser.h"
#include "storage/storage_engine.h"

namespace lusql::testutil {

using SqlResult = std::variant<executor::SelectResult, std::size_t, std::monostate>;

// Izvršava već vezanu naredbu (grananje po vrsti). Plan se gradi ovdje, nad trenutnim stanjem.
inline SqlResult runBound(Catalog& cat, StorageEngine& st, const bound::BoundStatement& stmt) {
    using bound::BoundStmtKind;
    switch (stmt.kind()) {
    case BoundStmtKind::Select: {
        const auto& s = stmt.as<bound::BoundSelect>();
        const std::vector<std::size_t> counts = executor::rowCountsOf(s, st);
        planner::PlanPtr plan = planner::planSelect(s, counts);
        return executor::runSelect(s, *plan, st);
    }
    case BoundStmtKind::Update: {
        const auto& u = stmt.as<bound::BoundUpdate>();
        auto plan = planner::planTableAccess(u.table, u.where.get());
        return executor::runUpdate(u, *plan, st);
    }
    case BoundStmtKind::Delete: {
        const auto& d = stmt.as<bound::BoundDelete>();
        auto plan = planner::planTableAccess(d.table, d.where.get());
        return executor::runDelete(d, *plan, st);
    }
    case BoundStmtKind::Insert:
        return executor::runInsert(stmt.as<bound::BoundInsert>(), st);
    case BoundStmtKind::CreateTable:
    case BoundStmtKind::DropTable:
    case BoundStmtKind::AlterAddColumn:
    case BoundStmtKind::CreateIndex:
        engine::executeDdl(stmt, cat, st);
        return std::monostate{};
    }
    return std::monostate{};
}

// Svaka naredba je jedna "naredba" storagea (kao u Engine::execute): begin -> izvršenje -> commit,
// a pri iznimci rollback. Za InMemoryStorage i dvojnike to su no-opovi; za PersistentStorage
// (korak 11c.6) je to nužno: persistCatalog odbija DDL dok postoje nepotvrđene izmjene redaka.
// Bind se radi PRIJE begina (semantičke greške ne smiju dotaknuti storage).
inline SqlResult runSql(Catalog& cat, StorageEngine& st, std::string_view sql) {
    auto ast = parseStatement(sql);
    bound::BoundStmtPtr stmt = analyzer::Binder(cat).bind(*ast);
    st.beginStatement();
    try {
        SqlResult r = runBound(cat, st, *stmt);
        st.commitStatement();
        return r;
    } catch (...) {
        st.rollbackStatement();
        throw;
    }
}

// Pomagala za čitanje rezultata.
inline std::size_t countOf(const SqlResult& r) {
    return std::get<std::size_t>(r);
}
inline const executor::SelectResult& selectOf(const SqlResult& r) {
    return std::get<executor::SelectResult>(r);
}

inline std::vector<std::string> flatten(const std::vector<Row>& rows) {
    std::vector<std::string> out;
    for (const Row& r : rows) {
        std::string line;
        for (std::size_t i = 0; i < r.size(); ++i) {
            line += (i ? "|" : "") + toSqlLiteral(r[i]);
        }
        out.push_back(std::move(line));
    }
    return out;
}

// SELECT -> "a|b|c" po retku, redoslijedom rezultata.
inline std::vector<std::string> rowsOf(Catalog& cat, StorageEngine& st, std::string_view sql) {
    return flatten(selectOf(runSql(cat, st, sql)).rows);
}

// Poruka iznimke ili "" ako nije bačena; kind kroz out parametar.
inline std::string errorOf(Catalog& cat, StorageEngine& st, std::string_view sql,
                           ErrorKind* kind = nullptr) {
    try {
        runSql(cat, st, sql);
    } catch (const LusqlError& e) {
        if (kind) {
            *kind = e.kind();
        }
        return e.what();
    }
    return "";
}

// Svi živi retci tablice po RID-u (referentni scan, mimo planera).
inline std::vector<ScanItem> allRows(StorageEngine& st, TableId id) {
    std::vector<ScanItem> out;
    auto it = st.scan(id);
    while (auto item = it->next()) {
        out.push_back(std::move(*item));
    }
    return out;
}

// Fixture iz §14. Tipovi i podaci isti kao u select_test.cpp, ali kroz pipeline.
inline void loadFixture14(Catalog& cat, StorageEngine& st) {
    for (const char* sql : {
             "CREATE TABLE users (id INTEGER, name TEXT, age INTEGER, city_id INTEGER)",
             "CREATE TABLE cities (id INTEGER, name TEXT)",
             "CREATE TABLE orders (id INTEGER, user_id INTEGER, total INTEGER)",
             "INSERT INTO users VALUES (1, 'Ada', 30, 10), (2, 'Ben', NULL, 10), "
             "(3, 'Cy', 40, 20), (1000, 'Zoe', 30, NULL)",
             "INSERT INTO cities VALUES (10, 'Zagreb'), (20, 'Split'), (30, 'Rijeka')",
             "INSERT INTO orders VALUES (1, 1, 50), (2, 1, 20), (3, 3, 99), (4, 1000, 5)",
         }) {
        runSql(cat, st, sql);
    }
}

// §8: indeks i puni scan moraju davati iste retke. Za svaki različit ne-NULL ključ iz scana
// lookup(ključ) (sortiran) mora biti jednak RID-ovima iz scana, a entryCount broju ne-NULL redaka.
// Vrijednosti s NaN se ne očekuju (Value == je strukturna jednakost).
inline void expectIndexMatchesScan(StorageEngine& st, TableId id, std::size_t column,
                                   const std::string& indexName) {
    const std::vector<ScanItem> rows = allRows(st, id);
    std::map<std::string, std::vector<RID>> byKey; // toSqlLiteral kao ključ grupe
    std::map<std::string, Value> keyValue;
    std::size_t nonNull = 0;
    for (const ScanItem& it : rows) {
        const Value& v = it.second[column];
        if (isNull(v)) {
            continue;
        }
        ++nonNull;
        const std::string k = toSqlLiteral(v);
        byKey[k].push_back(it.first);
        keyValue.emplace(k, v);
    }
    const Index& idx = st.index(id, indexName);
    EXPECT_EQ(idx.entryCount(), nonNull) << indexName;
    EXPECT_EQ(idx.keyCount(), byKey.size()) << indexName;
    for (auto& [k, rids] : byKey) {
        std::vector<RID> got = idx.lookup(keyValue.at(k));
        std::sort(got.begin(), got.end());
        std::sort(rids.begin(), rids.end());
        EXPECT_EQ(got, rids) << indexName << " key " << k;
    }
}

} // namespace lusql::testutil
