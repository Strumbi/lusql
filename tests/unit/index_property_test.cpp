// Property test (zahtjev §8/§15): upit preko indeksa == upit preko punog scana, nakon
// nasumičnih mutacija. Referenca se gradi isključivo iz scan() + compare(), nikad iz indeksa.
#include "storage_factory.h"

#include "common/compare.h"
#include "common/tri.h"
#include "index/index.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace lusql {
namespace {

constexpr TableId kT = 1;

struct Idx {
    std::string name;
    std::size_t col;
    IndexKind kind;
};

Value randomValue(std::mt19937& g, Type t) {
    if (g() % 6 == 0)
        return kNull;
    switch (t) {
    case Type::Integer:
        return makeInt(static_cast<std::int64_t>(g() % 5) - 2);
    case Type::Text: {
        static const char* d[] = {"", "a", "b", "ab", "B"};
        return makeText(d[g() % 5]);
    }
    case Type::Double: {
        static const double d[] = {0.0, -0.0, 1.5, -2.5, std::numeric_limits<double>::quiet_NaN()};
        return makeDouble(d[g() % 5]);
    }
    case Type::Boolean:
        return makeBool(g() % 2 == 0);
    }
    return kNull;
}

std::vector<Value> domain(Type t) {
    switch (t) {
    case Type::Integer:
        return {makeInt(-2), makeInt(-1), makeInt(0), makeInt(1), makeInt(2), makeInt(7)};
    case Type::Text:
        return {makeText(""),   makeText("a"), makeText("b"),
                makeText("ab"), makeText("B"), makeText("zz")};
    case Type::Double:
        return {makeDouble(0.0), makeDouble(-0.0), makeDouble(1.5), makeDouble(-2.5),
                makeDouble(9.0)};
    case Type::Boolean:
        return {makeBool(false), makeBool(true)};
    }
    return {};
}

std::vector<std::pair<RID, Row>> scanAll(StorageEngine& s) {
    std::vector<std::pair<RID, Row>> out;
    auto it = s.scan(kT);
    while (auto x = it->next())
        out.push_back(std::move(*x));
    return out;
}

bool isIndexableRef(const Value& v) {
    if (isNull(v))
        return false;
    const auto* d = std::get_if<double>(&v);
    return !(d && std::isnan(*d));
}

std::vector<RID> sorted(std::vector<RID> v) {
    std::sort(v.begin(), v.end());
    return v;
}

void verify(StorageEngine& s, const std::vector<Type>& types, const std::vector<Idx>& idxs) {
    const auto rows = scanAll(s);
    for (const Idx& ix : idxs) {
        SCOPED_TRACE("index " + ix.name);
        const Index& index = s.index(kT, ix.name);
        const Type t = types[ix.col];
        const auto dom = domain(t);

        // lookup == scan
        for (const Value& k : dom) {
            std::vector<RID> expect;
            for (const auto& [rid, row] : rows)
                if (compare(row[ix.col], CmpOp::Eq, k) == Tri::True)
                    expect.push_back(rid);
            ASSERT_EQ(index.lookup(k), sorted(expect)) << "lookup mismatch";
        }

        // entryCount == živi redovi s indeksabilnim ključem
        std::size_t live = 0;
        for (const auto& [rid, row] : rows) {
            const Value& v = row[ix.col];
            if (isNull(v))
                continue;
            if (const auto* d = std::get_if<double>(&v); d && std::isnan(*d))
                continue;
            ++live;
        }
        ASSERT_EQ(index.entryCount(), live);

        if (!index.supportsRange())
            continue;
        std::vector<std::optional<Value>> bounds{std::nullopt};
        for (const Value& k : dom)
            bounds.push_back(k);
        for (const auto& lo : bounds)
            for (const auto& hi : bounds)
                for (bool li : {false, true})
                    for (bool hiI : {false, true}) {
                        std::vector<RID> expect;
                        for (const auto& [rid, row] : rows) {
                            const Value& v = row[ix.col];
                            Tri a = lo ? compare(v, li ? CmpOp::Ge : CmpOp::Gt, *lo) : Tri::True;
                            Tri b = hi ? compare(v, hiI ? CmpOp::Le : CmpOp::Lt, *hi) : Tri::True;
                            // Bez granica bi NULL i NaN prošli kao TRUE; ugovor indeksa ih ne
                            // pohranjuje, pa ih referenca izuzima (SQL: range uvijek ima uvjet).
                            if (!lo && !hi && !isIndexableRef(v))
                                continue;
                            if (triAnd(a, b) == Tri::True)
                                expect.push_back(rid);
                        }
                        ASSERT_EQ(index.range(lo, hi, li, hiI), sorted(expect)) << "range mismatch";
                    }
    }
}

void runSeed(unsigned seed, testutil::StorageKind kind) {
    SCOPED_TRACE("seed " + std::to_string(seed) + " " + testutil::kindName(kind));
    std::mt19937 g(seed);
    testutil::TempDir dir; // prije storagea: uništava se zadnji
    std::unique_ptr<StorageEngine> owned = testutil::makeStorage(kind, dir);
    StorageEngine& s = *owned;
    s.beginStatement();
    std::vector<Type> types{Type::Integer, Type::Text, Type::Double, Type::Boolean};
    s.createTable(kT, types);

    std::vector<Idx> idxs;
    auto add = [&](std::string n, std::size_t c, IndexKind k) {
        s.createIndex(kT, n, c, k);
        idxs.push_back({std::move(n), c, k});
    };
    add("i_h", 0, IndexKind::Hash);
    add("i_b", 0, IndexKind::BTree);
    add("t_h", 1, IndexKind::Hash);
    add("d_b", 2, IndexKind::BTree);

    std::vector<RID> live;
    auto fullRow = [&] {
        Row r;
        for (Type t : types)
            r.push_back(randomValue(g, t));
        return r;
    };

    constexpr int kOps = 2000;
    for (int step = 0; step < kOps; ++step) {
        SCOPED_TRACE("step " + std::to_string(step));
        const unsigned op = g() % 100;
        if (step == 600) { // indeksi usred niza: gradnja skeniranjem
            add("t_b", 1, IndexKind::BTree);
            add("d_h", 2, IndexKind::Hash);
            add("b_h", 3, IndexKind::Hash);
            add("b_b", 3, IndexKind::BTree);
        } else if (step % 500 == 250) {
            const std::size_t c = types.size();
            s.addColumn(kT, Type::Integer);
            types.push_back(Type::Integer);
            add("x" + std::to_string(c) + (c % 2 ? "_h" : "_b"), c,
                c % 2 ? IndexKind::Hash : IndexKind::BTree);
        } else if (op < 45 || live.empty()) {
            live.push_back(s.insert(kT, fullRow()));
        } else if (op < 75) {
            const std::size_t i = g() % live.size();
            s.update(kT, live[i], fullRow());
        } else {
            const std::size_t i = g() % live.size();
            s.remove(kT, live[i]);
            live.erase(live.begin() + static_cast<std::ptrdiff_t>(i));
        }
        if (step % 50 == 0) {
            // Kraj "naredbe": Persistent radi write-through + journal; Memory je no-op.
            s.commitStatement();
            s.beginStatement();
            verify(s, types, idxs);
            if (::testing::Test::HasFatalFailure())
                return;
        }
    }
    verify(s, types, idxs);
    if (::testing::Test::HasFatalFailure())
        return;

    // Referenca stvarno koristi scan: broj živih redova se slaže s praćenjem.
    EXPECT_EQ(scanAll(s).size(), live.size());
}

// Korak 11c.6: ista tri sjemena nad InMemoryStorage i PersistentStorage (pool 16).
class IndexProperty : public ::testing::TestWithParam<testutil::StorageKind> {};
INSTANTIATE_TEST_SUITE_P(Storages, IndexProperty,
                         ::testing::Values(testutil::StorageKind::Memory,
                                           testutil::StorageKind::Persistent),
                         testutil::StorageKindName{});

TEST_P(IndexProperty, Seed1) {
    runSeed(1, GetParam());
}
TEST_P(IndexProperty, Seed42) {
    runSeed(42, GetParam());
}
TEST_P(IndexProperty, Seed1337) {
    runSeed(1337, GetParam());
}

} // namespace
} // namespace lusql
