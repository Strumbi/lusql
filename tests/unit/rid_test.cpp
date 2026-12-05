#include "common/rid.h"

#include <gtest/gtest.h>

#include <functional>
#include <set>
#include <unordered_set>
#include <vector>

using lusql::RID;

static_assert(RID{1, 2} == RID{1, 2});
static_assert(RID{1, 2} != RID{1, 3});
static_assert(RID{0, 5} < RID{1, 0});

TEST(RID, Equality) {
    EXPECT_TRUE((RID{1, 2} == RID{1, 2}));
    EXPECT_TRUE((RID{1, 2} != RID{1, 3}));
    EXPECT_TRUE((RID{1, 2} != RID{2, 2}));
}

TEST(RID, Ordering) {
    EXPECT_TRUE((RID{0, 5} < RID{1, 0}));
    EXPECT_TRUE((RID{1, 2} < RID{1, 3}));
    EXPECT_FALSE((RID{1, 3} < RID{1, 2}));
    EXPECT_FALSE((RID{1, 2} < RID{1, 2}));
}

TEST(RID, OrderedSetIteratesPageThenSlot) {
    std::set<RID> s{RID{1, 0}, RID{0, 5}, RID{0, 1}};
    std::vector<RID> got(s.begin(), s.end());
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(got[0], (RID{0, 1}));
    EXPECT_EQ(got[1], (RID{0, 5}));
    EXPECT_EQ(got[2], (RID{1, 0}));
}

TEST(RID, UnorderedSetDeduplicates) {
    std::unordered_set<RID> s;
    s.insert(RID{0, 1});
    s.insert(RID{0, 1});
    EXPECT_EQ(s.size(), 1u);
    s.insert(RID{1, 0});
    EXPECT_EQ(s.size(), 2u);
}

TEST(RID, HashDistinguishesPageAndSlot) {
    std::hash<RID> h;
    EXPECT_NE(h(RID{0, 1}), h(RID{1, 0}));
    EXPECT_EQ(h(RID{3, 4}), h(RID{3, 4}));
}

TEST(RID, DefaultIsZero) {
    RID r{};
    EXPECT_EQ(r.page, 0u);
    EXPECT_EQ(r.slot, 0u);
}
