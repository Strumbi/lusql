#include "executor/scan.h"

#include <cmath>
#include <string>
#include <utility>
#include <variant>

#include "index/index.h"
#include "lusql/error.h"

namespace lusql::executor {

// ---------------------------------------------------------------------------
// SeqScan
// ---------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------
// IndexScan
// ---------------------------------------------------------------------------

namespace {

// NULL i NaN se ne pohranjuju u indeks i nikad se ne spajaju.
bool isUnmatchableKey(const Value& v) noexcept {
    if (isNull(v)) {
        return true;
    }
    const double* d = std::get_if<double>(&v);
    return d != nullptr && std::isnan(*d);
}

} // namespace

IndexScan::IndexScan(StorageEngine& s, TableId t, std::string index, Mode mode)
    : s_(s), t_(t), index_(std::move(index)), mode_(mode) {}

std::unique_ptr<IndexScan> IndexScan::eq(StorageEngine& s, TableId t, std::string index,
                                         Value key) {
    // Konstruktor je privatan, pa make_unique nije dostupan.
    std::unique_ptr<IndexScan> op(new IndexScan(s, t, std::move(index), Mode::Eq));
    op->key_ = std::move(key);
    return op;
}

std::unique_ptr<IndexScan> IndexScan::range(StorageEngine& s, TableId t, std::string index,
                                            IndexRange r) {
    std::unique_ptr<IndexScan> op(new IndexScan(s, t, std::move(index), Mode::Range));
    op->range_ = std::move(r);
    return op;
}

std::unique_ptr<IndexScan> IndexScan::param(StorageEngine& s, TableId t, std::string index,
                                            const OuterRowRef& outer, std::size_t outerPos) {
    std::unique_ptr<IndexScan> op(new IndexScan(s, t, std::move(index), Mode::Param));
    op->outer_ = &outer;
    op->outerPos_ = outerPos;
    return op;
}

void IndexScan::open() {
    open_ = false;
    rids_.clear();
    pos_ = 0;

    // Param: ključ se provjeri prije dohvaćanja indeksa; NULL/NaN ne treba indeks uopće.
    const Value* paramKey = nullptr;
    if (mode_ == Mode::Param) {
        if (outer_ == nullptr || outer_->row == nullptr) {
            throw errors::internal("executor: IndexScan parameter has no outer row");
        }
        const Row& outerRow = *outer_->row;
        if (outerPos_ >= outerRow.size()) {
            throw errors::internal("executor: IndexScan parameter position " +
                                   std::to_string(outerPos_) + " out of range for row of " +
                                   std::to_string(outerRow.size()) + " values");
        }
        paramKey = &outerRow[outerPos_];
        if (isUnmatchableKey(*paramKey)) {
            open_ = true;
            return;
        }
    }

    // Referenca vrijedi samo do dropIndex/dropTable: rezultat se odmah kopira u rids_.
    const Index& idx = s_.index(t_, index_);
    switch (mode_) {
    case Mode::Eq:
        rids_ = idx.lookup(key_);
        break;
    case Mode::Range:
        if (!idx.supportsRange()) {
            throw errors::internal("executor: index " + index_ + " does not support range scan");
        }
        rids_ = idx.range(range_.lo, range_.hi, range_.loIncl, range_.hiIncl);
        break;
    case Mode::Param:
        rids_ = idx.lookup(*paramKey);
        break;
    }
    open_ = true;
}

std::optional<ScanItem> IndexScan::nextItem() {
    if (!open_) {
        throw errors::internal("executor: IndexScan::next() called before open()");
    }
    if (pos_ >= rids_.size()) {
        return std::nullopt;
    }
    const RID rid = rids_[pos_++];
    return ScanItem{rid, s_.get(t_, rid)};
}

void IndexScan::close() {
    open_ = false;
    rids_.clear();
    pos_ = 0;
}

} // namespace lusql::executor
