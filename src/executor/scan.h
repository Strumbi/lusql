#pragma once

// Listovi stabla operatora (faza 9). SeqScan (9a.2) i IndexScan (9a.3).
//
// IndexScan ovisi o index/index.h (čisto sučelje; ovisi samo o common/rid.h, lusql/type.h,
// lusql/value.h). Tu je ovisnost predvidio već ugovor StorageEngine::index() ("read-only pristup
// za IndexScan"); pravilo executor_deps iz K1 prošireno je u K2 jer IndexScana tada nije bilo.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "catalog/schema.h"
#include "executor/operator.h"
#include "storage/storage_engine.h"

namespace lusql::executor {

// Puni scan tablice preko StorageEngine::scan(). Svaki open() otvara novi iterator
// (ugovor RowIterator, točka 5). Kratki retci dolaze iz storagea već dopunjeni NULL-ovima.
// Storage mora nadživjeti operator.
class SeqScan final : public RowSource {
  public:
    SeqScan(StorageEngine& s, TableId t) noexcept;

    void open() override;
    std::optional<ScanItem> nextItem() override;
    void close() override;

  private:
    StorageEngine& s_;
    TableId t_;
    std::unique_ptr<RowIterator> it_; // nullptr = nije otvoren
};

// Raspon ključeva za IndexScan. nullopt = nema granice (pripadni incl flag se ignorira).
struct IndexRange {
    std::optional<Value> lo, hi;
    bool loIncl = false, hiIncl = false;
};

// Scan preko sekundarnog indeksa: open() dohvaća RID-ove iz indeksa i odmah ih kopira (referenca
// na Index vrijedi samo do dropIndex/dropTable), a nextItem() čita red sa storage.get().
// - Eq: lookup(key). Range: range(lo, hi, loIncl, hiIncl); indeks bez raspona -> internal.
// - Param: ključ je (*outer.row)[outerPos], čita se pri svakom open() (unutarnja strana
//   NestedLoopJoina). outer.row == nullptr ili pozicija izvan retka -> internal. NULL ili NaN
//   ključ daje prazan rezultat bez poziva indeksa (NULL se nikad ne spaja; indeks ih ni ne drži).
// RID-ovi dolaze uzlazno, istim redoslijedom kao SeqScan (§8). Storage i OuterRowRef moraju
// nadživjeti operator.
class IndexScan final : public RowSource {
  public:
    static std::unique_ptr<IndexScan> eq(StorageEngine& s, TableId t, std::string index, Value key);
    static std::unique_ptr<IndexScan> range(StorageEngine& s, TableId t, std::string index,
                                            IndexRange r);
    static std::unique_ptr<IndexScan> param(StorageEngine& s, TableId t, std::string index,
                                            const OuterRowRef& outer, std::size_t outerPos);

    void open() override;
    std::optional<ScanItem> nextItem() override;
    void close() override;

  private:
    enum class Mode : std::uint8_t { Eq, Range, Param };

    IndexScan(StorageEngine& s, TableId t, std::string index, Mode mode);

    StorageEngine& s_;
    TableId t_;
    std::string index_;
    Mode mode_;
    Value key_;                          // Eq
    IndexRange range_;                   // Range
    const OuterRowRef* outer_ = nullptr; // Param
    std::size_t outerPos_ = 0;           // Param
    std::vector<RID> rids_;
    std::size_t pos_ = 0;
    bool open_ = false;
};

} // namespace lusql::executor
