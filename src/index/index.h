#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "common/rid.h"
#include "lusql/type.h"
#include "lusql/value.h"

namespace lusql {

// Sučelje sekundarnog indeksa (§8): ključ -> lista RID-ova.
//
// Ugovor:
// - NULL i NaN ključevi se ne pohranjuju: insert/remove su no-op, lookup/range ih ne vraćaju.
// - Ključ drugog tipa od keyType() baca internal("index: key type mismatch: ...").
// - Rezultati su RID-ovi sortirani uzlazno (isti redoslijed kao SeqScan).
// - insert postojećeg para (ključ, RID) baca internal("index: duplicate entry for rid (p,s)").
// - remove nepostojećeg para baca internal("index: no entry for rid (p,s)").
//   remove miče samo jedan RID; ključ se briše tek kad mu lista ostane prazna.
// - Greška se baca prije izmjene (jaka garancija).
// - Metoda se zove remove (a ne delete) jer je delete ključna riječ.
// - Indeks ne zna svoje ime ni stupac; to drži storage.
class Index {
  public:
    virtual ~Index() = default;
    Index(const Index&) = delete;
    Index& operator=(const Index&) = delete;

    Type keyType() const noexcept { return keyType_; }

    virtual void insert(const Value& key, RID rid) = 0;
    virtual void remove(const Value& key, RID rid) = 0;
    virtual std::vector<RID> lookup(const Value& key) const = 0;

    // nullopt = nema granice (pripadni incl flag se ignorira).
    virtual std::vector<RID> range(const std::optional<Value>& lo, const std::optional<Value>& hi,
                                   bool loIncl, bool hiIncl) const = 0;

    virtual bool supportsRange() const noexcept = 0;
    virtual std::size_t entryCount() const noexcept = 0; // broj parova (ključ, RID)
    virtual std::size_t keyCount() const noexcept = 0;   // broj različitih ključeva

  protected:
    explicit Index(Type keyType) : keyType_(keyType) {}

  private:
    Type keyType_;
};

} // namespace lusql
