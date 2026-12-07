#pragma once

// Listovi stabla operatora (faza 9). SeqScan (9a.2); IndexScan dolazi u K2.

#include <memory>
#include <optional>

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

} // namespace lusql::executor
