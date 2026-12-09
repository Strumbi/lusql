#include "lusql/engine.h"

// Engine (faza 10, koraci 10.1 i 10.2): tokenize -> parse -> bind -> (DDL | plan -> izvrši).
//
// Lokalne varijable jednog poziva žive redom ast -> bound -> plan i uništavaju se obrnutim
// redom; plan drži `const BoundExpr*` u bound naredbu, pa mora umrijeti prvi. Ništa od toga se
// ne sprema u Impl: to je cijelo jamstvo "nema keša planova" (PLAN 8.6).
//
// Faza 11: granica naredbe (begin/commit/rollback) je u execute(). DDL commit točka je zapis
// cataloga (storage.persistCatalog u ddl.cpp), prije commitStatement().

#include <cstddef>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "analyzer/binder.h"
#include "analyzer/bound.h"
#include "catalog/catalog.h"
#include "catalog/schema.h"
#include "engine/ddl.h"
#include "executor/dml.h"
#include "executor/select.h"
#include "lusql/error.h"
#include "lusql/result.h"
#include "planner/plan.h"
#include "planner/plan_printer.h"
#include "planner/planner.h"
#include "sql/ast.h"
#include "sql/parser.h"
#include "sql/script.h"
#include "storage/in_memory_storage.h"
#include "storage/pool_stats.h"
#include "storage/storage_engine.h"

namespace lusql {

struct Engine::Impl {
    std::unique_ptr<StorageEngine> storage;
    Catalog catalog;
};

namespace {

Error toError(const LusqlError& e) {
    return Error{e.kind(), e.what(), e.pos()};
}

// Svaku iznimku pretvara u Error. Poziva se samo iz catch bloka (std::current_exception).
// Tekstovi nastaju isključivo u errors:: (§12).
Error currentError() {
    try {
        throw;
    } catch (const LusqlError& e) {
        return toError(e);
    } catch (const std::bad_alloc&) {
        return toError(errors::internal("out of memory"));
    } catch (const std::exception& e) {
        return toError(errors::internal(std::string("unexpected exception: ") + e.what()));
    } catch (...) {
        return toError(errors::internal("unknown exception"));
    }
}

LusqlError movedFrom() {
    return errors::internal("engine: moved-from Engine");
}

// Ime naredbe za poruku "unsupported: plan for <X>".
std::string_view stmtName(bound::BoundStmtKind k) noexcept {
    switch (k) {
    case bound::BoundStmtKind::CreateTable:
        return "CREATE TABLE";
    case bound::BoundStmtKind::DropTable:
        return "DROP TABLE";
    case bound::BoundStmtKind::AlterAddColumn:
        return "ALTER TABLE";
    case bound::BoundStmtKind::CreateIndex:
        return "CREATE INDEX";
    case bound::BoundStmtKind::Insert:
        return "INSERT";
    case bound::BoundStmtKind::Update:
        return "UPDATE";
    case bound::BoundStmtKind::Delete:
        return "DELETE";
    case bound::BoundStmtKind::Select:
        return "SELECT";
    }
    return "statement"; // nedostižno za valjane enum vrijednosti
}

RowSet runSelect(const bound::BoundSelect& s, StorageEngine& storage) {
    const std::vector<std::size_t> counts = executor::rowCountsOf(s, storage);
    const planner::PlanPtr plan = planner::planSelect(s, counts);
    executor::SelectResult r = executor::runSelect(s, *plan, storage);
    if (r.columns.size() != s.output.size()) {
        throw errors::internal("engine: SELECT result width differs from bound output");
    }
    RowSet out;
    out.columns.reserve(s.output.size());
    for (const bound::OutputColumn& c : s.output) {
        out.columns.push_back(ResultColumn{c.name, c.type});
    }
    out.rows = std::move(r.rows);
    return out;
}

// Jedino grananje po vrsti naredbe. switch bez default: -Wswitch javlja nepokrivenu vrstu.
Result run(const bound::BoundStatement& stmt, Catalog& catalog, StorageEngine& storage) {
    using bound::BoundStmtKind;
    switch (stmt.kind()) {
    case BoundStmtKind::CreateTable:
    case BoundStmtKind::DropTable:
    case BoundStmtKind::AlterAddColumn:
    case BoundStmtKind::CreateIndex:
        engine::executeDdl(stmt, catalog, storage);
        return Ok{};
    case BoundStmtKind::Insert:
        return Affected{executor::runInsert(stmt.as<bound::BoundInsert>(), storage)};
    case BoundStmtKind::Update: {
        const auto& u = stmt.as<bound::BoundUpdate>();
        const auto access = planner::planTableAccess(u.table, u.where.get());
        return Affected{executor::runUpdate(u, *access, storage)};
    }
    case BoundStmtKind::Delete: {
        const auto& d = stmt.as<bound::BoundDelete>();
        const auto access = planner::planTableAccess(d.table, d.where.get());
        return Affected{executor::runDelete(d, *access, storage)};
    }
    case BoundStmtKind::Select:
        return runSelect(stmt.as<bound::BoundSelect>(), storage);
    }
    throw errors::internal("engine: unknown statement kind");
}

// Tekst plana bez izvršavanja.
std::string planText(const bound::BoundStatement& stmt, StorageEngine& storage) {
    using bound::BoundStmtKind;
    switch (stmt.kind()) {
    case BoundStmtKind::Select: {
        const auto& s = stmt.as<bound::BoundSelect>();
        const std::vector<std::size_t> counts = executor::rowCountsOf(s, storage);
        const planner::PlanPtr plan = planner::planSelect(s, counts);
        return planner::toString(*plan, std::span<const bound::BoundTableRef>(s.tables));
    }
    case BoundStmtKind::Update: {
        const auto& u = stmt.as<bound::BoundUpdate>();
        const auto access = planner::planTableAccess(u.table, u.where.get());
        return planner::toString(*access, u.table);
    }
    case BoundStmtKind::Delete: {
        const auto& d = stmt.as<bound::BoundDelete>();
        const auto access = planner::planTableAccess(d.table, d.where.get());
        return planner::toString(*access, d.table);
    }
    case BoundStmtKind::CreateTable:
    case BoundStmtKind::DropTable:
    case BoundStmtKind::AlterAddColumn:
    case BoundStmtKind::CreateIndex:
    case BoundStmtKind::Insert:
        break;
    }
    throw errors::unsupported(std::string("plan for ") + std::string(stmtName(stmt.kind())));
}

TableInfo toTableInfo(const TableSchema& t) {
    TableInfo info;
    info.name = t.name;
    info.columns.reserve(t.columns.size());
    for (const ColumnDef& c : t.columns) {
        info.columns.push_back(ColumnInfo{c.name, c.type});
    }
    info.indexes.reserve(t.indexes.size());
    for (const IndexDef& i : t.indexes) {
        info.indexes.push_back(IndexInfo{i.name, i.column, std::string(indexKindName(i.kind))});
    }
    return info;
}

} // namespace

std::vector<StatementText> splitStatements(std::string_view sql, SourcePos origin) {
    std::vector<ScriptStatement> parts = parseScript(sql, origin);
    std::vector<StatementText> out;
    out.reserve(parts.size());
    for (ScriptStatement& p : parts) {
        out.push_back(StatementText{std::move(p.text), p.start, p.terminated});
    }
    return out;
}

Engine Engine::inMemory() {
    return Engine(std::make_unique<InMemoryStorage>());
}

Engine::Engine(std::unique_ptr<StorageEngine> storage) : impl_(std::make_unique<Impl>()) {
    if (storage == nullptr) {
        throw errors::internal("engine: null storage");
    }
    impl_->storage = std::move(storage);
}

Engine::~Engine() = default;
Engine::Engine(Engine&&) noexcept = default;
Engine& Engine::operator=(Engine&&) noexcept = default;

Result Engine::execute(std::string_view sql, SourcePos origin) {
    try {
        if (!impl_) {
            throw movedFrom();
        }
        const ast::StmtPtr ast = parseStatement(sql, origin);
        const bound::BoundStmtPtr stmt = analyzer::Binder(impl_->catalog).bind(*ast);
        // Do ovdje storage nije dotaknut: sve semantičke greške su već bačene.
        // Granica naredbe (11c.2): beginStatement() i commitStatement() su unutar try-a, pa
        // neuspjeh bilo kojeg od njih (ili run()) vodi u rollbackStatement() — ugovor iz
        // storage_engine.h dopušta rollback i bez uspjelog begina i nakon neuspjelog commita.
        // Svaka naredba koja je došla do storagea završava commitom ili rollbackom.
        // Plan i operatori su lokalni u run(), pa su uništeni (pinovi otpušteni) prije nego
        // catch pokrene rollback.
        StorageEngine& storage = *impl_->storage;
        try {
            storage.beginStatement();
            Result r = run(*stmt, impl_->catalog, storage);
            storage.commitStatement();
            return r;
        } catch (...) {
            storage.rollbackStatement();
            throw; // vanjski catch pretvara u Error
        }
    } catch (...) {
        return currentError();
    }
}

OrError<std::string> Engine::explain(std::string_view sql, SourcePos origin) {
    try {
        if (!impl_) {
            throw movedFrom();
        }
        const ast::StmtPtr ast = parseStatement(sql, origin);
        const bound::BoundStmtPtr stmt = analyzer::Binder(impl_->catalog).bind(*ast);
        return planText(*stmt, *impl_->storage);
    } catch (...) {
        return currentError();
    }
}

std::vector<std::string> Engine::tables() const {
    if (!impl_) {
        return {};
    }
    return impl_->catalog.listTables();
}

OrError<TableInfo> Engine::describe(std::string_view table) const {
    try {
        if (!impl_) {
            throw movedFrom();
        }
        const TableSchema* t = impl_->catalog.findTable(table);
        if (t == nullptr) {
            throw errors::noSuchTable(table);
        }
        return toTableInfo(*t);
    } catch (...) {
        return currentError();
    }
}

StorageStats Engine::storageStats() const {
    if (!impl_) {
        return {};
    }
    const std::optional<PoolStats> p = impl_->storage->poolStats();
    if (!p) {
        return {};
    }
    return StorageStats{PoolStatsView{
        .capacity = p->capacity,
        .resident = p->resident,
        .maxResident = p->maxResident,
        .dirty = p->dirty,
        .hits = p->hits,
        .misses = p->misses,
        .evictions = p->evictions,
    }};
}

const Catalog& Engine::catalog() const noexcept {
    return impl_->catalog;
}

} // namespace lusql
