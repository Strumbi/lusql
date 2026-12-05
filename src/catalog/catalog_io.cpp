// (De)serijalizacija cataloga. Format je opisan u catalog/codec.h.
#include "catalog/catalog.h"
#include "catalog/codec.h"
#include "catalog/name_key.h"
#include "common/ident.h"
#include "lusql/error.h"

#include <set>
#include <utility>

namespace lusql {

namespace {

constexpr char kMagic[8] = {'L', 'U', 'S', 'Q', 'L', 'C', 'A', 'T'};
constexpr std::uint16_t kVersion = 1;
constexpr std::size_t kHeader = 8 + 2;
constexpr std::size_t kChecksum = 8;
// Najmanji mogući zapisi, za provjeru brojača prije reserve.
constexpr std::size_t kMinTable = 4 + 4 + 4 + 4;
constexpr std::size_t kMinColumn = 4 + 1;
constexpr std::size_t kMinIndex = 4 + 4 + 1;

std::uint8_t typeTag(Type t) {
    switch (t) {
    case Type::Integer:
        return 0;
    case Type::Text:
        return 1;
    case Type::Boolean:
        return 2;
    case Type::Double:
        return 3;
    }
    throw errors::internal("catalog serialize: unknown type");
}

std::uint8_t kindTag(IndexKind k) {
    switch (k) {
    case IndexKind::Hash:
        return 0;
    case IndexKind::BTree:
        return 1;
    }
    throw errors::internal("catalog serialize: unknown index kind");
}

[[noreturn]] void bad(const std::string& what) {
    throw errors::corrupt("catalog: " + what);
}

void checkCount(const codec::Reader& r, std::uint32_t count, std::size_t minSize,
                const char* what) {
    if (!r.ok() || static_cast<std::uint64_t>(count) * minSize > r.remaining()) {
        bad(std::string(what) + " count exceeds remaining data");
    }
}

} // namespace

std::vector<std::uint8_t> Catalog::serialize() const {
    codec::Writer w;
    w.bytes(std::string_view(kMagic, sizeof kMagic));
    w.u16(kVersion);
    w.u32(nextTableId_);
    w.u32(static_cast<std::uint32_t>(tables_.size()));
    for (const auto& [key, t] : tables_) {
        w.u32(t.id);
        w.str(t.name);
        w.u32(static_cast<std::uint32_t>(t.columns.size()));
        for (const ColumnDef& c : t.columns) {
            w.str(c.name);
            w.u8(typeTag(c.type));
        }
        w.u32(static_cast<std::uint32_t>(t.indexes.size()));
        for (const IndexDef& ix : t.indexes) {
            w.str(ix.name);
            w.str(ix.column);
            w.u8(kindTag(ix.kind));
        }
    }
    w.u64(codec::fnv1a64(w.data()));
    return w.take();
}

Catalog Catalog::deserialize(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kHeader + kChecksum) {
        bad("data too short");
    }
    for (std::size_t i = 0; i < sizeof kMagic; ++i) {
        if (bytes[i] != static_cast<std::uint8_t>(kMagic[i])) {
            bad("bad magic");
        }
    }
    {
        codec::Reader hv(bytes.subspan(8, 2));
        std::uint16_t version = hv.u16();
        if (version != kVersion) {
            bad("unsupported version " + std::to_string(version));
        }
    }
    auto body = bytes.first(bytes.size() - kChecksum);
    codec::Reader cs(bytes.last(kChecksum));
    if (cs.u64() != codec::fnv1a64(body)) {
        bad("checksum mismatch");
    }

    codec::Reader r(body.subspan(kHeader));
    Catalog out; // lokalni; vraća se tek kad je sve valjano
    TableId nextId = r.u32();
    std::uint32_t tableCount = r.u32();
    checkCount(r, tableCount, kMinTable, "table");
    if (nextId == 0) {
        bad("nextTableId is 0");
    }

    std::set<TableId> seenIds;
    std::set<std::string> seenIndexes;
    for (std::uint32_t ti = 0; ti < tableCount; ++ti) {
        TableSchema t;
        t.id = r.u32();
        t.name = r.str();
        std::uint32_t colCount = r.u32();
        checkCount(r, colCount, kMinColumn, "column");
        t.columns.reserve(colCount);
        for (std::uint32_t ci = 0; ci < colCount; ++ci) {
            ColumnDef c;
            c.name = r.str();
            std::uint8_t tag = r.u8();
            if (!r.ok()) {
                bad("truncated column");
            }
            switch (tag) {
            case 0:
                c.type = Type::Integer;
                break;
            case 1:
                c.type = Type::Text;
                break;
            case 2:
                c.type = Type::Boolean;
                break;
            case 3:
                c.type = Type::Double;
                break;
            default:
                bad("unknown type tag " + std::to_string(tag));
            }
            t.columns.push_back(std::move(c));
        }
        std::uint32_t idxCount = r.u32();
        checkCount(r, idxCount, kMinIndex, "index");
        struct RawIndex {
            std::string name, column;
            IndexKind kind;
        };
        std::vector<RawIndex> rawIdx;
        rawIdx.reserve(idxCount);
        for (std::uint32_t ii = 0; ii < idxCount; ++ii) {
            RawIndex ix;
            ix.name = r.str();
            ix.column = r.str();
            std::uint8_t tag = r.u8();
            if (!r.ok()) {
                bad("truncated index");
            }
            switch (tag) {
            case 0:
                ix.kind = IndexKind::Hash;
                break;
            case 1:
                ix.kind = IndexKind::BTree;
                break;
            default:
                bad("unknown index kind tag " + std::to_string(tag));
            }
            rawIdx.push_back(std::move(ix));
        }
        if (!r.ok()) {
            bad("truncated data");
        }

        // Semantičke invarijante (iste kao u mutatorima).
        if (t.name.empty()) {
            bad("empty table name");
        }
        if (t.columns.empty()) {
            bad("table '" + t.name + "' has no columns");
        }
        if (t.id == kInvalidTableId) {
            bad("table id 0");
        }
        if (t.id >= nextId) {
            bad("table id " + std::to_string(t.id) + " >= nextTableId");
        }
        if (!seenIds.insert(t.id).second) {
            bad("duplicate table id " + std::to_string(t.id));
        }
        std::string key = nameKey(t.name);
        if (out.tables_.count(key) != 0) {
            bad("duplicate table '" + t.name + "'");
        }
        for (std::size_t i = 0; i < t.columns.size(); ++i) {
            if (t.columns[i].name.empty()) {
                bad("empty column name in table '" + t.name + "'");
            }
            for (std::size_t j = 0; j < i; ++j) {
                if (identEquals(t.columns[i].name, t.columns[j].name)) {
                    bad("duplicate column '" + t.columns[i].name + "' in table '" + t.name + "'");
                }
            }
        }
        for (RawIndex& ix : rawIdx) {
            if (ix.name.empty()) {
                bad("empty index name");
            }
            auto pos = t.columnIndex(ix.column);
            if (!pos) {
                bad("index '" + ix.name + "' on missing column '" + ix.column + "'");
            }
            if (!seenIndexes.insert(nameKey(ix.name)).second) {
                bad("duplicate index '" + ix.name + "'");
            }
            t.indexes.push_back(
                IndexDef{std::move(ix.name), t.name, t.columns[*pos].name, ix.kind});
        }
        out.tables_.emplace(std::move(key), std::move(t));
    }
    if (r.remaining() != 0) {
        bad("trailing bytes after payload");
    }
    out.nextTableId_ = nextId;
    return out;
}

} // namespace lusql
