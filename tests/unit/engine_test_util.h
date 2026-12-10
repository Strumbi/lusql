#pragma once

// Pomagala za testove Engine fasade (faza 10, koraci 10.1 i 10.2).

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "catalog/catalog.h"
#include "lusql/engine.h"
#include "lusql/value.h"
#include "storage_doubles.h"
#include "storage_factory.h"

namespace lusql::testutil {

// Fixture iz §14, doslovno, kroz Engine::execute (ne kroz pipeline_test_util).
inline const char* const kFixtureSql[] = {
    "CREATE TABLE users  (id INTEGER, name TEXT, age INTEGER, city_id INTEGER);",
    "CREATE TABLE cities (id INTEGER, name TEXT);",
    "CREATE TABLE orders (id INTEGER, user_id INTEGER, total INTEGER);",
    ("INSERT INTO users  VALUES "
     "(1,'Ada',30,10),(2,'Ben',NULL,10),(3,'Cy',40,20),(1000,'Zoe',30,NULL);"),
    "INSERT INTO cities VALUES (10,'Zagreb'),(20,'Split'),(30,'Rijeka');",
    "INSERT INTO orders VALUES (1,1,50),(2,1,20),(3,3,99),(4,1000,5);",
    "CREATE INDEX idx_users_id ON users(id) USING HASH;",
    "CREATE INDEX idx_users_age ON users(age) USING BTREE;",
};

inline std::string describeResult(const Result& r) {
    if (const auto* e = std::get_if<Error>(&r)) {
        return std::string("Error{") + std::string(errorKindName(e->kind)) + ": " + e->message +
               "}";
    }
    if (const auto* a = std::get_if<Affected>(&r)) {
        return "Affected{" + std::to_string(a->count) + "}";
    }
    if (std::holds_alternative<Ok>(r)) {
        return "Ok";
    }
    return "RowSet";
}

inline void loadFixture(Engine& e) {
    for (const char* sql : kFixtureSql) {
        const Result r = e.execute(sql);
        ASSERT_FALSE(std::holds_alternative<Error>(r)) << sql << " -> " << describeResult(r);
    }
}

// Fixture §14 bez dva CREATE INDEX (zadnja dva retka u kFixtureSql).
inline Engine makeFixtureEngineWithoutIndexes() {
    Engine e = Engine::inMemory();
    constexpr std::size_t kTablesAndData = 6;
    for (std::size_t i = 0; i < kTablesAndData; ++i) {
        const Result r = e.execute(kFixtureSql[i]);
        EXPECT_FALSE(std::holds_alternative<Error>(r))
            << kFixtureSql[i] << " -> " << describeResult(r);
    }
    return e;
}

inline Engine makeFixtureEngine() {
    Engine e = Engine::inMemory();
    loadFixture(e);
    return e;
}

// Isti fixture nad zadanom vrstom storagea (korak 11c.6): Memory ili Persistent (pool 16).
// `dir` mora nadživjeti Engine (u fixtureu ga deklariraj PRIJE Enginea).
inline Engine makeFixtureEngine(StorageKind kind, const TempDir& dir) {
    Engine e = makeEngine(kind, dir);
    loadFixture(e);
    return e;
}

// Redak -> "1|'Ada'|30|10".
inline std::string rowText(const Row& r) {
    std::string line;
    for (std::size_t i = 0; i < r.size(); ++i) {
        line += (i ? "|" : "") + toSqlLiteral(r[i]);
    }
    return line;
}

inline std::vector<std::string> rowTexts(const RowSet& rs) {
    std::vector<std::string> out;
    for (const Row& r : rs.rows) {
        out.push_back(rowText(r));
    }
    return out;
}

// Pristup alternativi; ako je druga, test pada (ASSERT) i vraća se prazna vrijednost.
inline RowSet rowsOk(const Result& r) {
    const auto* rs = std::get_if<RowSet>(&r);
    if (rs == nullptr) {
        ADD_FAILURE() << "očekivan RowSet, dobiveno " << describeResult(r);
        return {};
    }
    return *rs;
}

inline std::vector<std::string> select(Engine& e, std::string_view sql) {
    return rowTexts(rowsOk(e.execute(sql)));
}

inline std::vector<std::string> sorted(std::vector<std::string> v) {
    std::sort(v.begin(), v.end());
    return v;
}

inline Error errOf(const Result& r) {
    const auto* e = std::get_if<Error>(&r);
    if (e == nullptr) {
        ADD_FAILURE() << "očekivan Error, dobiveno " << describeResult(r);
        return {};
    }
    return *e;
}

inline Error errOf(const OrError<std::string>& r) {
    const auto* e = std::get_if<Error>(&r);
    if (e == nullptr) {
        ADD_FAILURE() << "očekivan Error, dobiven tekst: " << std::get<std::string>(r);
        return {};
    }
    return *e;
}

inline std::string textOf(const OrError<std::string>& r) {
    const auto* s = std::get_if<std::string>(&r);
    if (s == nullptr) {
        ADD_FAILURE() << "očekivan tekst, dobiveno: " << std::get<Error>(r).message;
        return {};
    }
    return *s;
}

// Engine nad CountingStorage dvojnikom; raw vrijedi koliko i engine.
struct CountedEngine {
    CountedEngine() {
        auto st = std::make_unique<CountingStorage>();
        raw = st.get();
        engine = std::make_unique<Engine>(std::move(st));
    }
    CountingStorage* raw = nullptr;
    std::unique_ptr<Engine>
        engine; // unique_ptr: raw ostaje valjan i ako se CountedEngine premjesti
};

} // namespace lusql::testutil
