#include "executor/scan.h"

#include "lusql/error.h"

namespace lusql::executor {

SeqScan::SeqScan(StorageEngine& s, TableId t) noexcept : s_(s), t_(t) {}

void SeqScan::open() {
    it_.reset();
    it_ = s_.scan(t_);
}

std::optional<ScanItem> SeqScan::nextItem() {
    if (!it_) {
        throw errors::internal("executor: SeqScan::next() called before open()");
    }
    return it_->next();
}

void SeqScan::close() {
    it_.reset();
}

} // namespace lusql::executor
