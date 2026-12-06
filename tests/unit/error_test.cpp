#include "lusql/error.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <exception>
#include <set>
#include <string>

using namespace lusql;

namespace {

void expectMsg(const LusqlError& e, ErrorKind kind, const std::string& msg) {
    EXPECT_EQ(e.kind(), kind);
    EXPECT_STREQ(e.what(), msg.c_str());
}

} // namespace

TEST(Error, ParseMessage) {
    auto e = errors::parse({1, 1}, "unexpected identifier 'SELET'");
    expectMsg(e, ErrorKind::Parse,
              "parse error at line 1, column 1: unexpected identifier 'SELET'");
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(e.pos()->line, 1u);
    EXPECT_EQ(e.pos()->column, 1u);
}

TEST(Error, ParseMessageOtherPosition) {
    auto e = errors::parse({3, 17}, "x");
    expectMsg(e, ErrorKind::Parse, "parse error at line 3, column 17: x");
    EXPECT_EQ(*e.pos(), (SourcePos{3, 17}));
}

TEST(Error, Unsupported) {
    auto e = errors::unsupported("GROUP BY");
    expectMsg(e, ErrorKind::Unsupported, "unsupported: GROUP BY");
    EXPECT_FALSE(e.pos().has_value());
}

TEST(Error, UnsupportedWithPosInMessage) {
    auto e = errors::unsupported("GROUP BY", SourcePos{1, 23});
    expectMsg(e, ErrorKind::Unsupported, "unsupported at line 1, column 23: GROUP BY");
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(e.pos()->line, 1u);
    EXPECT_EQ(e.pos()->column, 23u);
}

TEST(Error, ParseAndUnsupportedShareSuffix) {
    const SourcePos p{4, 9};
    const std::string suffix = " at line 4, column 9: x";
    const std::string parseMsg = errors::parse(p, "x").what();
    const std::string unsupMsg = errors::unsupported("x", p).what();
    EXPECT_EQ(parseMsg, "parse error" + suffix);
    EXPECT_EQ(unsupMsg, "unsupported" + suffix);
    EXPECT_EQ(parseMsg.substr(std::string("parse error").size()),
              unsupMsg.substr(std::string("unsupported").size()));
}

TEST(Error, SemanticMessages) {
    expectMsg(errors::noSuchTable("x"), ErrorKind::UnknownTable, "no such table: x");
    expectMsg(errors::noSuchColumn("u.foo"), ErrorKind::UnknownColumn, "no such column: u.foo");
    expectMsg(errors::ambiguousColumn("name"), ErrorKind::AmbiguousColumn,
              "ambiguous column: name");
    expectMsg(errors::tableExists("users"), ErrorKind::TableExists, "table already exists: users");
    expectMsg(errors::duplicateColumn("a"), ErrorKind::DuplicateColumn, "duplicate column: a");
    expectMsg(errors::unknownType("FOO"), ErrorKind::UnknownType, "unknown type: FOO");
    expectMsg(errors::typeMismatch("INTEGER > TEXT"), ErrorKind::TypeMismatch,
              "type mismatch: INTEGER > TEXT");
    expectMsg(errors::valueCount(3, 2), ErrorKind::ValueCount,
              "wrong number of values: expected 3, got 2");
    expectMsg(errors::valueCount(0, 1), ErrorKind::ValueCount,
              "wrong number of values: expected 0, got 1");
    expectMsg(errors::indexExists("idx_t_a"), ErrorKind::IndexExists,
              "index already exists: idx_t_a");
}

TEST(Error, DuplicateAliasMessage) {
    auto e = errors::duplicateAlias("u");
    expectMsg(e, ErrorKind::DuplicateAlias, "duplicate table alias: u");
    EXPECT_FALSE(e.pos().has_value());
    EXPECT_EQ(errorKindName(ErrorKind::DuplicateAlias), "duplicate_alias");
}

TEST(Error, InternalMessage) {
    expectMsg(errors::internal("x"), ErrorKind::Internal, "internal error: x");
}

TEST(Error, NoPositionForSemanticAndInternal) {
    EXPECT_FALSE(errors::noSuchTable("x").pos().has_value());
    EXPECT_FALSE(errors::noSuchColumn("x").pos().has_value());
    EXPECT_FALSE(errors::ambiguousColumn("x").pos().has_value());
    EXPECT_FALSE(errors::tableExists("x").pos().has_value());
    EXPECT_FALSE(errors::duplicateColumn("x").pos().has_value());
    EXPECT_FALSE(errors::unknownType("x").pos().has_value());
    EXPECT_FALSE(errors::typeMismatch("x").pos().has_value());
    EXPECT_FALSE(errors::valueCount(1, 2).pos().has_value());
    EXPECT_FALSE(errors::indexExists("x").pos().has_value());
    EXPECT_FALSE(errors::internal("x").pos().has_value());
}

TEST(Error, CatchAsLusqlErrorAndStdException) {
    try {
        throw errors::noSuchTable("t");
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
    }
    try {
        throw errors::parse({2, 5}, "bad");
    } catch (const std::exception& e) {
        EXPECT_STREQ(e.what(), "parse error at line 2, column 5: bad");
    }
}

TEST(Error, CatchAsConcreteSubclasses) {
    try {
        throw errors::parse({1, 2}, "p");
    } catch (const ParseError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Parse);
    }
    try {
        throw errors::valueCount(1, 2);
    } catch (const SemanticError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::ValueCount);
    }
    try {
        throw errors::internal("i");
    } catch (const InternalError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
    // Semantička greška se ne hvata kao ParseError.
    bool caughtAsParse = false;
    try {
        try {
            throw errors::noSuchTable("t");
        } catch (const ParseError&) {
            caughtAsParse = true;
        }
    } catch (const SemanticError&) {
    }
    EXPECT_FALSE(caughtAsParse);
}

TEST(Error, KindNamesDistinctAndNonEmpty) {
    std::set<std::string> names;
    for (int i = 0; i <= static_cast<int>(ErrorKind::Internal); ++i) {
        auto n = errorKindName(static_cast<ErrorKind>(i));
        EXPECT_FALSE(n.empty());
        names.insert(std::string(n));
    }
    EXPECT_EQ(names.size(), static_cast<std::size_t>(ErrorKind::Internal) + 1);
    EXPECT_EQ(errorKindName(ErrorKind::Internal), "internal");
    EXPECT_EQ(errorKindName(ErrorKind::Parse), "parse");
}

TEST(Error, SourcePosDefaultsAndEquality) {
    SourcePos p;
    EXPECT_EQ(p.line, 1u);
    EXPECT_EQ(p.column, 1u);
    EXPECT_EQ(p, (SourcePos{1, 1}));
    EXPECT_NE(p, (SourcePos{1, 2}));
}

TEST(Error, CorruptKindName) {
    EXPECT_EQ(errorKindName(ErrorKind::Corrupt), "corrupt");
}

TEST(Error, CorruptMessage) {
    auto e = errors::corrupt("catalog: bad magic");
    expectMsg(e, ErrorKind::Corrupt, "database corrupt: catalog: bad magic");
    EXPECT_FALSE(e.pos().has_value());
}

TEST(Error, CorruptEmptyDetail) {
    auto e = errors::corrupt("");
    EXPECT_EQ(e.kind(), ErrorKind::Corrupt);
    EXPECT_NE(std::string(e.what()).find("database corrupt:"), std::string::npos);
    EXPECT_FALSE(e.pos().has_value());
}

TEST(Error, CorruptHierarchy) {
    bool asCorrupt = false;
    try {
        throw errors::corrupt("x");
    } catch (const CorruptError&) {
        asCorrupt = true;
    }
    EXPECT_TRUE(asCorrupt);

    bool asLusql = false;
    try {
        throw errors::corrupt("x");
    } catch (const LusqlError& e) {
        asLusql = true;
        EXPECT_EQ(e.kind(), ErrorKind::Corrupt);
    }
    EXPECT_TRUE(asLusql);

    bool wrong = false;
    try {
        try {
            throw errors::corrupt("x");
        } catch (const SemanticError&) {
            wrong = true;
        } catch (const InternalError&) {
            wrong = true;
        } catch (const ParseError&) {
            wrong = true;
        }
    } catch (const CorruptError&) {
    }
    EXPECT_FALSE(wrong);
}
