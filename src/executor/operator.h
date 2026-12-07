#pragma once

// Volcano sučelje executora (faza 9, korak 9a.1).
//
// Ugovor svakog operatora:
// - open() uvijek kreće ispočetka, i nakon close() i bez njega (dvostruki open = novo skeniranje).
//   NestedLoopJoin zato smije iznova otvarati desnu stranu.
// - next() vraća sljedeći red ili nullopt na kraju; nakon kraja stalno nullopt.
//   next() na operatoru koji nije otvoren baca internal("executor: ...").
// - close() je idempotentan i oslobađa resurse (npr. iterator storagea).
// - Retci se premještaju, ne kopiraju. RID ne teče kroz stablo: vide ga samo listovi
//   (RowSource::nextItem), koje DML koristi izravno.

#include <memory>
#include <optional>
#include <utility>

#include "lusql/value.h"
#include "storage/storage_engine.h"

namespace lusql::executor {

class Operator {
  public:
    virtual ~Operator() = default;
    Operator(const Operator&) = delete;
    Operator& operator=(const Operator&) = delete;

    virtual void open() = 0;
    virtual std::optional<Row> next() = 0;
    virtual void close() = 0;

  protected:
    Operator() = default;
};

using OperatorPtr = std::unique_ptr<Operator>;

// Trenutni lijevi red NestedLoopJoina za parametrizirani lookup unutarnje strane (PLAN P3).
// Join ga posjeduje na stabilnoj adresi i postavlja `row` prije svakog right->open();
// nakon close() je nullptr. Unutarnji operator ga samo čita.
struct OuterRowRef {
    const Row* row = nullptr;
};

// List stabla (SeqScan, IndexScan). Uz next() nudi i nextItem() s RID-om, samo za DML.
class RowSource : public Operator {
  public:
    virtual std::optional<ScanItem> nextItem() = 0;

    // nextItem() bez RID-a; red se premješta.
    std::optional<Row> next() final {
        std::optional<ScanItem> item = nextItem();
        if (!item) {
            return std::nullopt;
        }
        return std::optional<Row>(std::move(item->second));
    }
};

} // namespace lusql::executor
