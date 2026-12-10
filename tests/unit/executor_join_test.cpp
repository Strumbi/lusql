// NestedLoopJoin (faza 9, K2, korak 9a.6) i njegova integracija s parametriziranim IndexScanom.

#include <gtest/gtest.h>

#include "executor/operators.h"
#include "executor/scan.h"
#include "executor_test_util.h"
#include "storage_factory.h"

#include <tuple>

using namespace lusql;
using namespace lusql::testutil;
using executor::Filter;
using executor::IndexScan;
using executor::NestedLoopJoin;
using executor::Operator;
using executor::OperatorPtr;
using executor::OuterRowRef;
using executor::SeqScan;

namespace {

constexpr TableId kA = 1;
constexpr TableId kB = 2;
constexpr TableId kC = 3;

// Lažni operator: vraća zadane retke i broji pozive open/close. Ako je zadan ref, u svakom open()
// bilježi kopiju trenutnog vanjskog reda.
class FakeOp final : public Operator {
  public:
    explicit FakeOp(std::vector<Row> rows, const OuterRowRef* ref = nullptr)
        : rows_(std::move(rows)), ref_(ref) {}

    void open() override {
        ++opens;
        pos_ = 0;
        open_ = true;
        if (ref_ != nullptr) {
            if (ref_->row == nullptr) {
                sawNullRef = true;
            } else {
                seenOuter.push_back(*ref_->row);
            }
        }
    }
    std::optional<Row> next() override {
        if (!open_) {
            throw errors::internal("FakeOp: next before open");
        }
        if (pos_ >= rows_.size()) {
            return std::nullopt;
        }
        return rows_[pos_++];
    }
    void close() override {
        ++closes;
        open_ = false;
    }

    int opens = 0;
    int closes = 0;
    bool sawNullRef = false;
    std::vector<Row> seenOuter;

  private:
    std::vector<Row> rows_;
    const OuterRowRef* ref_;
    std::size_t pos_ = 0;
    bool open_ = false;
};

Row row2(Value a, Value b) {
    return Row{std::move(a), std::move(b)};
}

// Zajednički dio fixtura (korak 11c.6): storage odabrane vrste. TempDir je prvi član (uništava
// se zadnji). Sama gtest klasa dolazi iz izvedenih klasa, jer JoinIndexIntegration ima drukčiji
// parametar (vrsta storagea + vrsta indeksa).
struct JoinHarness {
    explicit JoinHarness(StorageKind kind)
        : ownedStorage(makeStorage(kind, dir)), st(*ownedStorage) {}

    // A(k INTEGER, v TEXT), B(k INTEGER, w TEXT), C(k INTEGER, x TEXT)
    void createTables() {
        for (TableId t : {kA, kB, kC}) {
            st.createTable(t, {Type::Integer, Type::Text});
        }
    }

    RID ins(TableId t, Value k, const char* s) { return st.insert(t, {std::move(k), makeText(s)}); }
    static Value I(std::int64_t v) { return makeInt(v); }
    static Value N() { return Value{kNull}; }

    const bound::BoundExpr* own(bound::BoundExprPtr e) {
        owned.push_back(std::move(e));
        return owned.back().get();
    }
    // a.k = b.k  (slot 0 stupac 0, slot 1 stupac 0)
    const bound::BoundExpr* eqKeys() { return own(cmp(CmpOp::Eq, col(0, 0), col(1, 0))); }

    static planner::SlotLayout layout2(std::size_t wL = 2) {
        planner::SlotLayout l;
        l.offset = {0, wL};
        return l;
    }

    OperatorPtr scan(TableId t) { return std::make_unique<SeqScan>(st, t); }

    std::unique_ptr<NestedLoopJoin> join(OperatorPtr l, OperatorPtr r,
                                         std::vector<const bound::BoundExpr*> cs,
                                         std::unique_ptr<OuterRowRef> ref = nullptr) {
        return std::make_unique<NestedLoopJoin>(std::move(l), std::move(r), std::move(cs),
                                                layout2(), std::move(ref));
    }

    TempDir dir;
    std::unique_ptr<StorageEngine> ownedStorage;
    StorageEngine& st;
    std::vector<bound::BoundExprPtr> owned;
};

class JoinTest : public ::testing::TestWithParam<StorageKind>, protected JoinHarness {
  protected:
    JoinTest() : JoinHarness(GetParam()) {}
    void SetUp() override { createTables(); }
};
INSTANTIATE_TEST_SUITE_P(Storages, JoinTest,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

} // namespace

// --- Osnovno spajanje --------------------------------------------------------

TEST_P(JoinTest, EqualityWithDuplicatesOnBothSidesGivesAllPairsInOuterThenInnerOrder) {
    ins(kA, I(1), "a1");
    ins(kA, I(2), "a2");
    ins(kA, I(2), "a3");
    ins(kB, I(2), "b1");
    ins(kB, I(1), "b2");
    ins(kB, I(2), "b3");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    const auto rows = drain(*j);
    const std::vector<Row> expected = {
        {I(1), makeText("a1"), I(1), makeText("b2")}, {I(2), makeText("a2"), I(2), makeText("b1")},
        {I(2), makeText("a2"), I(2), makeText("b3")}, {I(2), makeText("a3"), I(2), makeText("b1")},
        {I(2), makeText("a3"), I(2), makeText("b3")},
    };
    EXPECT_EQ(rows, expected);
}

TEST_P(JoinTest, NullKeyOnLeftRightOrBothNeverJoins) {
    ins(kA, N(), "a-null");
    ins(kA, I(1), "a1");
    ins(kA, N(), "a-null2");
    ins(kB, N(), "b-null");
    ins(kB, I(1), "b1");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][1], makeText("a1"));
    EXPECT_EQ(rows[0][3], makeText("b1"));
}

TEST_P(JoinTest, OnlyNullKeysGiveNoRows) {
    ins(kA, N(), "a");
    ins(kB, N(), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    EXPECT_TRUE(drain(*j).empty());
}

TEST_P(JoinTest, NotEqualOnNullKeyAlsoDropsPair) {
    // NULL <> x je Unknown, pa se par odbacuje i za <>.
    ins(kA, N(), "a-null");
    ins(kA, I(1), "a1");
    ins(kB, I(1), "b1");
    ins(kB, I(2), "b2");
    auto j = join(scan(kA), scan(kB), {own(cmp(CmpOp::Ne, col(0, 0), col(1, 0)))});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][1], makeText("a1"));
    EXPECT_EQ(rows[0][3], makeText("b2"));
}

TEST_P(JoinTest, EmptyLeftGivesNoRowsAndNeverOpensRight) {
    auto right = std::make_unique<FakeOp>(std::vector<Row>{row2(I(1), makeText("x"))});
    FakeOp* rp = right.get();
    auto j = join(std::make_unique<FakeOp>(std::vector<Row>{}), std::move(right), {});
    EXPECT_TRUE(drain(*j).empty());
    EXPECT_EQ(rp->opens, 0);
    EXPECT_EQ(rp->closes, 0);
}

TEST_P(JoinTest, EmptyRightGivesNoRowsAndRightIsOpenedAndClosedOncePerLeftRow) {
    std::vector<Row> left = {row2(I(1), makeText("a")), row2(I(2), makeText("b")),
                             row2(I(3), makeText("c"))};
    auto right = std::make_unique<FakeOp>(std::vector<Row>{});
    FakeOp* rp = right.get();
    auto j = join(std::make_unique<FakeOp>(left), std::move(right), {eqKeys()});
    EXPECT_TRUE(drain(*j).empty());
    EXPECT_EQ(rp->opens, 3);
    EXPECT_EQ(rp->closes, 3);
}

TEST_P(JoinTest, RightReopenedOncePerLeftRowWithMatches) {
    std::vector<Row> left = {row2(I(1), makeText("a")), row2(I(1), makeText("b"))};
    std::vector<Row> rightRows = {row2(I(1), makeText("x")), row2(I(1), makeText("y"))};
    auto right = std::make_unique<FakeOp>(rightRows);
    FakeOp* rp = right.get();
    auto j = join(std::make_unique<FakeOp>(left), std::move(right), {eqKeys()});
    EXPECT_EQ(drain(*j).size(), 4U);
    EXPECT_EQ(rp->opens, 2);
    EXPECT_EQ(rp->closes, 2);
}

TEST_P(JoinTest, NoConjunctsGivesCartesianProduct) {
    for (int i = 0; i < 3; ++i) {
        ins(kA, I(i), "a");
    }
    for (int i = 0; i < 4; ++i) {
        ins(kB, I(i), "b");
    }
    auto j = join(scan(kA), scan(kB), {});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 12U);
    // Prvi lijevi red se pari sa svim desnima prije drugog.
    EXPECT_EQ(rows[0][0], I(0));
    EXPECT_EQ(rows[3][0], I(0));
    EXPECT_EQ(rows[3][2], I(3));
    EXPECT_EQ(rows[4][0], I(1));
    EXPECT_EQ(rows[4][2], I(0));
}

TEST_P(JoinTest, CartesianWithNullKeysStillKeepsThem) {
    ins(kA, N(), "a");
    ins(kB, N(), "b");
    auto j = join(scan(kA), scan(kB), {});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_TRUE(isNull(rows[0][0]));
    EXPECT_TRUE(isNull(rows[0][2]));
}

TEST_P(JoinTest, OutputIsExactConcatenationLeftThenRight) {
    ins(kA, I(7), "left");
    ins(kB, I(7), "right");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 1U);
    const Row expected = {I(7), makeText("left"), I(7), makeText("right")};
    EXPECT_EQ(rows[0], expected);
}

TEST_P(JoinTest, ShortRowAfterAddColumnGivesNullInRightPart) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    st.addColumn(kB, Type::Text); // B je sada široka 3, stari redak je kratak
    ins(kA, I(2), "a2");
    st.insert(kB, {I(2), makeText("b2"), makeText("novi")});
    planner::SlotLayout l;
    l.offset = {0, 2};
    NestedLoopJoin j(scan(kA), scan(kB), {eqKeys()}, l, nullptr);
    const auto rows = drain(j);
    ASSERT_EQ(rows.size(), 2U);
    ASSERT_EQ(rows[0].size(), 5U);
    EXPECT_EQ(rows[0][3], makeText("b"));
    EXPECT_TRUE(isNull(rows[0][4]));
    ASSERT_EQ(rows[1].size(), 5U);
    EXPECT_EQ(rows[1][4], makeText("novi"));
}

TEST_P(JoinTest, ShortLeftRowAfterAddColumnUsesLeftWidthInLayout) {
    ins(kA, I(1), "a");
    st.addColumn(kA, Type::Text);
    ins(kB, I(1), "b");
    planner::SlotLayout l;
    l.offset = {0, 3}; // A je sada široka 3
    NestedLoopJoin j(scan(kA), scan(kB), {eqKeys()}, l, nullptr);
    const auto rows = drain(j);
    ASSERT_EQ(rows.size(), 1U);
    ASSERT_EQ(rows[0].size(), 5U);
    EXPECT_TRUE(isNull(rows[0][2]));
    EXPECT_EQ(rows[0][3], I(1));
    EXPECT_EQ(rows[0][4], makeText("b"));
}

// --- Unknown / False konjunkti -----------------------------------------------

TEST_P(JoinTest, UnknownConjunctDropsPair) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {own(cmp(CmpOp::Gt, col(0, 0), litNull()))});
    EXPECT_TRUE(drain(*j).empty());
}

TEST_P(JoinTest, FalseConjunctDropsPair) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys(), own(triConst(Tri::False))});
    EXPECT_TRUE(drain(*j).empty());
}

TEST_P(JoinTest, TrueConjunctsAllMustHold) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto both = join(scan(kA), scan(kB), {eqKeys(), own(triConst(Tri::True))});
    EXPECT_EQ(drain(*both).size(), 1U);
    auto unk = join(scan(kA), scan(kB), {own(triConst(Tri::True)), own(triConst(Tri::Unknown))});
    EXPECT_TRUE(drain(*unk).empty());
}

TEST_P(JoinTest, LeftFilterBelowJoinPrunesLeftRows) {
    ins(kA, I(1), "a1");
    ins(kA, I(2), "a2");
    ins(kB, I(1), "b1");
    ins(kB, I(2), "b2");
    const auto* leftPred = own(cmp(CmpOp::Gt, col(0, 0), litInt(1)));
    planner::SlotLayout l0 = planner::SlotLayout::single(2, 0);
    auto left =
        std::make_unique<Filter>(scan(kA), std::vector<const bound::BoundExpr*>{leftPred}, l0);
    auto j = join(std::move(left), scan(kB), {eqKeys()});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][1], makeText("a2"));
    EXPECT_EQ(rows[0][3], makeText("b2"));
}

TEST_P(JoinTest, DeletedRowInRightTableDoesNotAppear) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b1");
    const RID mid = ins(kB, I(1), "b2");
    ins(kB, I(1), "b3");
    st.remove(kB, mid);
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0][3], makeText("b1"));
    EXPECT_EQ(rows[1][3], makeText("b3"));
}

TEST_P(JoinTest, DeletedRowInLeftTableDoesNotAppear) {
    const RID dead = ins(kA, I(1), "a-dead");
    ins(kA, I(1), "a-live");
    ins(kB, I(1), "b");
    st.remove(kA, dead);
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    const auto rows = drain(*j);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][1], makeText("a-live"));
}

// --- Ponovna otvorivost i ugovor ---------------------------------------------

TEST_P(JoinTest, ReopenAfterFullDrainGivesIdenticalResult) {
    ins(kA, I(1), "a1");
    ins(kA, I(2), "a2");
    ins(kB, I(1), "b1");
    ins(kB, I(2), "b2");
    ins(kB, I(1), "b3");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    const auto first = drain(*j);
    EXPECT_EQ(first.size(), 3U);
    EXPECT_EQ(drain(*j), first);
    EXPECT_EQ(drain(*j), first);
}

TEST_P(JoinTest, DoubleOpenWithoutCloseRestarts) {
    ins(kA, I(1), "a1");
    ins(kA, I(1), "a2");
    ins(kB, I(1), "b1");
    ins(kB, I(1), "b2");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    j->open();
    ASSERT_TRUE(j->next().has_value());
    ASSERT_TRUE(j->next().has_value());
    j->open(); // usred iteracije, bez close()
    std::vector<Row> rows;
    while (auto r = j->next()) {
        rows.push_back(std::move(*r));
    }
    j->close();
    EXPECT_EQ(rows.size(), 4U);
    EXPECT_EQ(rows, drain(*j));
}

TEST_P(JoinTest, CloseMidIterationThenOpenRestartsAndClosesRight) {
    std::vector<Row> left = {row2(I(1), makeText("a")), row2(I(1), makeText("b"))};
    std::vector<Row> rightRows = {row2(I(1), makeText("x")), row2(I(1), makeText("y"))};
    auto right = std::make_unique<FakeOp>(rightRows);
    FakeOp* rp = right.get();
    auto j = join(std::make_unique<FakeOp>(left), std::move(right), {eqKeys()});
    j->open();
    ASSERT_TRUE(j->next().has_value());
    EXPECT_EQ(rp->opens, 1);
    EXPECT_EQ(rp->closes, 0);
    j->close();
    EXPECT_EQ(rp->closes, 1); // desna strana zatvorena
    EXPECT_EQ(drain(*j).size(), 4U);
    EXPECT_EQ(rp->opens, rp->closes);
}

TEST_P(JoinTest, NextBeforeOpenAndAfterCloseThrows) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    EXPECT_THROW(j->next(), InternalError);
    j->open();
    EXPECT_TRUE(j->next().has_value());
    j->close();
    EXPECT_THROW(j->next(), InternalError);
}

TEST_P(JoinTest, CloseTwiceAndCloseWithoutOpenDoNotThrow) {
    auto j = join(scan(kA), scan(kB), {});
    EXPECT_NO_THROW(j->close());
    j->open();
    EXPECT_NO_THROW(j->close());
    EXPECT_NO_THROW(j->close());
}

TEST_P(JoinTest, StaysAtEndAfterExhaustion) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys()});
    j->open();
    EXPECT_TRUE(j->next().has_value());
    EXPECT_FALSE(j->next().has_value());
    EXPECT_FALSE(j->next().has_value());
    EXPECT_FALSE(j->next().has_value());
    j->close();
}

TEST_P(JoinTest, ConstructorRejectsNullChildrenAndNullConjunct) {
    EXPECT_THROW(NestedLoopJoin(nullptr, scan(kB), {}, layout2(), nullptr), InternalError);
    EXPECT_THROW(NestedLoopJoin(scan(kA), nullptr, {}, layout2(), nullptr), InternalError);
    EXPECT_THROW(NestedLoopJoin(scan(kA), scan(kB), {nullptr}, layout2(), nullptr), InternalError);
    EXPECT_THROW(NestedLoopJoin(scan(kA), scan(kB), {eqKeys(), nullptr}, layout2(), nullptr),
                 InternalError);
}

// --- OuterRowRef -------------------------------------------------------------

TEST_P(JoinTest, OuterRefHoldsCurrentLeftRowAtEveryRightOpen) {
    const std::vector<Row> left = {row2(I(1), makeText("a")), row2(N(), makeText("b")),
                                   row2(I(3), makeText("c"))};
    auto ref = std::make_unique<OuterRowRef>();
    auto right = std::make_unique<FakeOp>(std::vector<Row>{row2(I(1), makeText("x"))}, ref.get());
    FakeOp* rp = right.get();
    auto j = join(std::make_unique<FakeOp>(left), std::move(right), {eqKeys()}, std::move(ref));
    ASSERT_NE(j->outerRef(), nullptr);
    EXPECT_EQ(j->outerRef()->row, nullptr); // prije open()
    drain(*j);
    EXPECT_FALSE(rp->sawNullRef);
    EXPECT_EQ(rp->seenOuter, left);
}

TEST_P(JoinTest, OuterRefIsNullAfterExhaustionAndAfterClose) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto ref = std::make_unique<OuterRowRef>();
    auto j = join(scan(kA), scan(kB), {eqKeys()}, std::move(ref));
    j->open();
    ASSERT_TRUE(j->next().has_value());
    EXPECT_NE(j->outerRef()->row, nullptr); // usred iteracije pokazuje na lijevi red
    EXPECT_EQ(*j->outerRef()->row, row2(I(1), makeText("a")));
    EXPECT_FALSE(j->next().has_value());
    EXPECT_EQ(j->outerRef()->row, nullptr); // nakon iscrpljenja
    j->close();
    EXPECT_EQ(j->outerRef()->row, nullptr); // nakon close()
}

TEST_P(JoinTest, OuterRefIsNullAfterCloseMidIteration) {
    ins(kA, I(1), "a1");
    ins(kA, I(1), "a2");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys()}, std::make_unique<OuterRowRef>());
    j->open();
    ASSERT_TRUE(j->next().has_value());
    ASSERT_NE(j->outerRef()->row, nullptr);
    j->close();
    EXPECT_EQ(j->outerRef()->row, nullptr);
}

TEST_P(JoinTest, JoinWithoutRefHasNullOuterRef) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys()}, nullptr);
    EXPECT_EQ(j->outerRef(), nullptr);
    EXPECT_EQ(drain(*j).size(), 1U); // radi i bez ref-a
    EXPECT_EQ(j->outerRef(), nullptr);
}

TEST_P(JoinTest, OuterRefPointerIsStableAcrossReopen) {
    ins(kA, I(1), "a");
    ins(kB, I(1), "b");
    auto j = join(scan(kA), scan(kB), {eqKeys()}, std::make_unique<OuterRowRef>());
    const OuterRowRef* before = j->outerRef();
    drain(*j);
    drain(*j);
    EXPECT_EQ(j->outerRef(), before);
}

// --- Troslojni join ----------------------------------------------------------

TEST_P(JoinTest, ThreeWayJoinUsesCorrectPositions) {
    ins(kA, I(1), "a1");
    ins(kA, I(2), "a2");
    ins(kA, I(3), "a3");
    ins(kB, I(1), "b1");
    ins(kB, I(2), "b2");
    ins(kB, I(2), "b2x");
    ins(kC, I(2), "c2");
    ins(kC, I(1), "c1");
    ins(kC, N(), "cn");

    planner::SlotLayout l2;
    l2.offset = {0, 2, planner::SlotLayout::kAbsent};
    planner::SlotLayout l3;
    l3.offset = {0, 2, 4};
    auto ab = std::make_unique<NestedLoopJoin>(
        scan(kA), scan(kB), std::vector<const bound::BoundExpr*>{eqKeys()}, l2, nullptr);
    // b.k = c.k: slot 1 stupac 0 prema slotu 2 stupac 0 -> pozicije 2 i 4
    const auto* bc = own(cmp(CmpOp::Eq, col(1, 0), col(2, 0)));
    NestedLoopJoin abc(std::move(ab), scan(kC), {bc}, l3, nullptr);
    const auto rows = drain(abc);
    const std::vector<Row> expected = {
        {I(1), makeText("a1"), I(1), makeText("b1"), I(1), makeText("c1")},
        {I(2), makeText("a2"), I(2), makeText("b2"), I(2), makeText("c2")},
        {I(2), makeText("a2"), I(2), makeText("b2x"), I(2), makeText("c2")},
    };
    EXPECT_EQ(rows, expected);
}

TEST_P(JoinTest, ThreeWayConjunctOnOuterAndInnermostSlotsSkippingMiddle) {
    ins(kA, I(1), "a");
    ins(kB, I(9), "b");
    ins(kC, I(1), "c");
    planner::SlotLayout l2;
    l2.offset = {0, 2, planner::SlotLayout::kAbsent};
    planner::SlotLayout l3;
    l3.offset = {0, 2, 4};
    auto ab = std::make_unique<NestedLoopJoin>(scan(kA), scan(kB),
                                               std::vector<const bound::BoundExpr*>{}, l2, nullptr);
    const auto* ac = own(cmp(CmpOp::Eq, col(0, 0), col(2, 0))); // a.k = c.k, preko b
    NestedLoopJoin abc(std::move(ab), scan(kC), {ac}, l3, nullptr);
    const auto rows = drain(abc);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][2], I(9));
    EXPECT_EQ(rows[0][3], makeText("b"));
    EXPECT_EQ(rows[0][5], makeText("c"));
}

// --- Integracija: IndexScan::param unutarnje strane naspram SeqScana ---------

using JoinIndexParam = std::tuple<StorageKind, IndexKind>;

class JoinIndexIntegration : public ::testing::TestWithParam<JoinIndexParam>,
                             protected JoinHarness {
  protected:
    JoinIndexIntegration() : JoinHarness(std::get<0>(GetParam())) {}
    void SetUp() override { createTables(); }
    IndexKind indexKind() const { return std::get<1>(GetParam()); }
};

INSTANTIATE_TEST_SUITE_P(Kinds, JoinIndexIntegration,
                         ::testing::Combine(::testing::Values(StorageKind::Memory,
                                                              StorageKind::Persistent),
                                            ::testing::Values(IndexKind::Hash, IndexKind::BTree)),
                         [](const ::testing::TestParamInfo<JoinIndexParam>& i) {
                             return std::string(kindName(std::get<0>(i.param))) +
                                    (std::get<1>(i.param) == IndexKind::Hash ? "_Hash" : "_BTree");
                         });

TEST_P(JoinIndexIntegration, ParamIndexScanEqualsSeqScanJoinIncludingOrder) {
    // A.k: 1,2,2,NULL,3,5,NULL ; B.k: 2,2,NULL,3,3,7,1,NULL
    for (auto k : {1, 2, 2, -1, 3, 5, -1}) {
        ins(kA, k < 0 ? N() : I(k), "a");
    }
    for (auto k : {2, 2, -1, 3, 3, 7, 1, -1}) {
        ins(kB, k < 0 ? N() : I(k), "b");
    }
    st.createIndex(kB, "ix_b_k", 0, indexKind());

    // Referenca: join dvaju scanova.
    NestedLoopJoin reference(scan(kA), scan(kB), {eqKeys()}, layout2(), nullptr);
    const auto expected = drain(reference);

    auto ref = std::make_unique<OuterRowRef>();
    const OuterRowRef& refAddr = *ref;
    NestedLoopJoin indexed(scan(kA), IndexScan::param(st, kB, "ix_b_k", refAddr, 0), {eqKeys()},
                           layout2(), std::move(ref));
    const auto actual = drain(indexed);

    // A1 -> 1 (B1); A2,A2 -> 2 x 2 = 4; A3 -> 2 ; A5 -> 0. Ukupno 7.
    EXPECT_EQ(expected.size(), 7U);
    EXPECT_EQ(actual, expected);
    // Ponovno otvaranje daje isto.
    EXPECT_EQ(drain(indexed), expected);
    for (const Row& r : actual) {
        EXPECT_FALSE(isNull(r[0]));
        EXPECT_FALSE(isNull(r[2]));
    }
}

TEST_P(JoinIndexIntegration, ParamIndexScanStaysEqualAfterDeletesAndUpdates) {
    std::vector<RID> bRids;
    for (auto k : {1, 2, 2, 3, 3, 4}) {
        ins(kA, I(k), "a");
    }
    for (auto k : {2, 2, 3, 3, 1, 5}) {
        bRids.push_back(ins(kB, I(k), "b"));
    }
    st.createIndex(kB, "ix_b_k", 0, indexKind());
    st.remove(kB, bRids[1]);
    st.update(kB, bRids[2], {N(), makeText("b-null")});
    st.update(kB, bRids[4], {I(4), makeText(std::string(4000, 'z').c_str())});

    NestedLoopJoin reference(scan(kA), scan(kB), {eqKeys()}, layout2(), nullptr);
    auto ref = std::make_unique<OuterRowRef>();
    const OuterRowRef& refAddr = *ref;
    NestedLoopJoin indexed(scan(kA), IndexScan::param(st, kB, "ix_b_k", refAddr, 0), {eqKeys()},
                           layout2(), std::move(ref));
    const auto expected = drain(reference);
    EXPECT_FALSE(expected.empty());
    EXPECT_EQ(drain(indexed), expected);
}

TEST_P(JoinIndexIntegration, ParamIndexScanReceivesOuterRefViaOuterRefAccessor) {
    ins(kA, I(1), "a");
    ins(kA, I(2), "a");
    ins(kB, I(2), "b");
    st.createIndex(kB, "ix_b_k", 0, indexKind());
    // ref se dohvaća tek nakon izgradnje joina, preko outerRef().
    auto ref = std::make_unique<OuterRowRef>();
    const OuterRowRef* raw = ref.get();
    NestedLoopJoin j(scan(kA), IndexScan::param(st, kB, "ix_b_k", *raw, 0), {eqKeys()}, layout2(),
                     std::move(ref));
    EXPECT_EQ(j.outerRef(), raw);
    const auto rows = drain(j);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][0], I(2));
}
