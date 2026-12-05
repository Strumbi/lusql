#include "catalog/catalog.h"

#include "lusql/error.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace lusql {
namespace {

std::vector<ColumnDef> cols() {
    return {{"id", Type::Integer}, {"name", Type::Text}};
}

template <typename F> ErrorKind kindOf(F&& f, std::string* msg = nullptr) {
    try {
        f();
    } catch (const LusqlError& e) {
        if (msg != nullptr) {
            *msg = e.what();
        }
        return e.kind();
    }
    ADD_FAILURE() << "expected throw";
    return ErrorKind::Internal;
}

TEST(CatalogValidation, CreateExistingTableThrows) {
    Catalog c;
    c.createTable("users", cols());
    std::string msg;
    EXPECT_EQ(kindOf([&] { c.createTable("users", cols()); }, &msg), ErrorKind::TableExists);
    EXPECT_NE(msg.find("users"), std::string::npos);
}

TEST(CatalogValidation, CreateExistingTableDifferentCaseThrows) {
    Catalog c;
    c.createTable("users", cols());
    EXPECT_EQ(kindOf([&] { c.createTable("USERS", cols()); }), ErrorKind::TableExists);
    EXPECT_EQ(kindOf([&] { c.createTable("UsErS", cols()); }), ErrorKind::TableExists);
}

TEST(CatalogValidation, DuplicateColumnInCreateThrows) {
    Catalog c;
    EXPECT_EQ(kindOf([&] {
                  c.createTable("t", {{"a", Type::Integer}, {"b", Type::Text}, {"a", Type::Text}});
              }),
              ErrorKind::DuplicateColumn);
    EXPECT_FALSE(c.hasTable("t"));
}

TEST(CatalogValidation, DuplicateColumnDifferentCaseThrows) {
    Catalog c;
    std::string msg;
    EXPECT_EQ(kindOf([&] { c.createTable("t", {{"a", Type::Integer}, {"A", Type::Text}}); }, &msg),
              ErrorKind::DuplicateColumn);
    EXPECT_NE(msg.find("A"), std::string::npos);
    EXPECT_FALSE(c.hasTable("t"));
}

TEST(CatalogValidation, TableExistsTakesPrecedenceOverDuplicateColumn) {
    Catalog c;
    c.createTable("t", cols());
    EXPECT_EQ(kindOf([&] { c.createTable("t", {{"a", Type::Integer}, {"a", Type::Integer}}); }),
              ErrorKind::TableExists);
}

TEST(CatalogValidation, AddDuplicateColumnThrows) {
    Catalog c;
    c.createTable("t", cols());
    EXPECT_EQ(kindOf([&] { c.addColumn("t", {"name", Type::Integer}); }),
              ErrorKind::DuplicateColumn);
    EXPECT_EQ(c.getTable("t").columns.size(), 2u);
}

TEST(CatalogValidation, AddDuplicateColumnDifferentCaseThrows) {
    Catalog c;
    c.createTable("t", cols());
    std::string msg;
    EXPECT_EQ(kindOf([&] { c.addColumn("T", {"NAME", Type::Integer}); }, &msg),
              ErrorKind::DuplicateColumn);
    EXPECT_NE(msg.find("NAME"), std::string::npos);
    EXPECT_EQ(c.getTable("t").columns.size(), 2u);
}

TEST(CatalogValidation, AddColumnUnknownTableTakesPrecedence) {
    Catalog c;
    EXPECT_EQ(kindOf([&] { c.addColumn("nope", {"id", Type::Integer}); }), ErrorKind::UnknownTable);
}

TEST(CatalogValidation, RequireTypeAcceptsAllSpellings) {
    for (std::string_view s : {"INTEGER", "integer", "Integer", "BIGINT", "bigint"}) {
        EXPECT_EQ(requireType(s), Type::Integer) << s;
    }
    for (std::string_view s : {"TEXT", "text", "VARCHAR", "varchar", "VarChar"}) {
        EXPECT_EQ(requireType(s), Type::Text) << s;
    }
    for (std::string_view s : {"BOOLEAN", "boolean"}) {
        EXPECT_EQ(requireType(s), Type::Boolean) << s;
    }
    for (std::string_view s : {"DOUBLE", "double", "Double"}) {
        EXPECT_EQ(requireType(s), Type::Double) << s;
    }
}

TEST(CatalogValidation, RequireTypeUnknownThrows) {
    std::string msg;
    EXPECT_EQ(kindOf([] { requireType("FOO"); }, &msg), ErrorKind::UnknownType);
    EXPECT_EQ(msg, "unknown type: FOO");
    EXPECT_EQ(kindOf([] { requireType("VarCharX"); }, &msg), ErrorKind::UnknownType);
    EXPECT_EQ(msg, "unknown type: VarCharX");
    EXPECT_EQ(kindOf([] { requireType(""); }), ErrorKind::UnknownType);
    EXPECT_EQ(kindOf([] { requireType("INT"); }), ErrorKind::UnknownType);
}

TEST(CatalogValidation, IndexNameGloballyUnique) {
    Catalog c;
    c.createTable("a", cols());
    c.createTable("b", cols());
    c.createIndex("ix", "a", "id", IndexKind::Hash);
    std::string msg;
    EXPECT_EQ(kindOf([&] { c.createIndex("ix", "b", "id", IndexKind::BTree); }, &msg),
              ErrorKind::IndexExists);
    EXPECT_NE(msg.find("ix"), std::string::npos);
    EXPECT_TRUE(c.getTable("b").indexes.empty());
}

TEST(CatalogValidation, IndexNameCaseInsensitive) {
    Catalog c;
    c.createTable("a", cols());
    c.createTable("b", cols());
    c.createIndex("Ix", "a", "id", IndexKind::Hash);
    EXPECT_EQ(kindOf([&] { c.createIndex("IX", "a", "name", IndexKind::Hash); }),
              ErrorKind::IndexExists);
    EXPECT_EQ(kindOf([&] { c.createIndex("ix", "b", "id", IndexKind::Hash); }),
              ErrorKind::IndexExists);
}

TEST(CatalogValidation, IndexNameMayEqualTableName) {
    Catalog c;
    c.createTable("a", cols());
    c.createTable("b", cols());
    EXPECT_NO_THROW(c.createIndex("a", "a", "id", IndexKind::Hash));
    EXPECT_NO_THROW(c.createIndex("B", "a", "name", IndexKind::Hash));
    EXPECT_EQ(c.getTable("a").indexes.size(), 2u);
}

TEST(CatalogValidation, TwoIndexesSameColumnAllowed) {
    Catalog c;
    c.createTable("a", cols());
    c.createIndex("i1", "a", "id", IndexKind::Hash);
    EXPECT_NO_THROW(c.createIndex("i2", "a", "ID", IndexKind::BTree));
    const auto& ix = c.getTable("a").indexes;
    ASSERT_EQ(ix.size(), 2u);
    EXPECT_EQ(ix[0].name, "i1");
    EXPECT_EQ(ix[1].name, "i2");
    EXPECT_EQ(ix[1].column, "id");
}

TEST(CatalogValidation, IndexCheckOrder) {
    Catalog c;
    c.createTable("a", cols());
    c.createIndex("ix", "a", "id", IndexKind::Hash);
    // Ime indeksa postoji, ali tablica/stupac imaju prednost.
    EXPECT_EQ(kindOf([&] { c.createIndex("ix", "nope", "id", IndexKind::Hash); }),
              ErrorKind::UnknownTable);
    EXPECT_EQ(kindOf([&] { c.createIndex("ix", "a", "nope", IndexKind::Hash); }),
              ErrorKind::UnknownColumn);
    EXPECT_EQ(kindOf([&] { c.createIndex("ix", "nope", "nope", IndexKind::Hash); }),
              ErrorKind::UnknownTable);
}

TEST(CatalogValidation, IndexNameFreeAfterDrop) {
    Catalog c;
    c.createTable("a", cols());
    c.createTable("b", cols());
    c.createIndex("ix", "a", "id", IndexKind::Hash);
    c.dropIndexesOf("a");
    EXPECT_NO_THROW(c.createIndex("ix", "b", "id", IndexKind::Hash));
    c.dropTable("b");
    EXPECT_NO_THROW(c.createIndex("IX", "a", "id", IndexKind::Hash));
}

TEST(CatalogValidation, FailedCallLeavesCatalogUnchanged) {
    Catalog c;
    c.createTable("a", cols());
    c.createTable("b", cols());
    c.createIndex("ix", "a", "id", IndexKind::Hash);
    const Catalog before = c;

    EXPECT_EQ(kindOf([&] { c.createTable("A", cols()); }), ErrorKind::TableExists);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.createTable("n", {{"x", Type::Integer}, {"X", Type::Integer}}); }),
              ErrorKind::DuplicateColumn);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.addColumn("a", {"ID", Type::Text}); }), ErrorKind::DuplicateColumn);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.addColumn("zz", {"q", Type::Text}); }), ErrorKind::UnknownTable);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.createIndex("IX", "b", "id", IndexKind::Hash); }),
              ErrorKind::IndexExists);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.createIndex("iy", "zz", "id", IndexKind::Hash); }),
              ErrorKind::UnknownTable);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.createIndex("iy", "b", "zz", IndexKind::Hash); }),
              ErrorKind::UnknownColumn);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.dropTable("zz"); }), ErrorKind::UnknownTable);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.dropIndexesOf("zz"); }), ErrorKind::UnknownTable);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.createTable("", cols()); }), ErrorKind::Internal);
    EXPECT_EQ(c, before);
    EXPECT_EQ(kindOf([&] { c.createTable("e", {}); }), ErrorKind::Internal);
    EXPECT_EQ(c, before);
}

TEST(CatalogValidation, NextIdUnchangedAfterFailedCreate) {
    Catalog c;
    EXPECT_EQ(c.createTable("a", cols()), 1u);
    EXPECT_EQ(kindOf([&] { c.createTable("a", cols()); }), ErrorKind::TableExists);
    EXPECT_EQ(kindOf([&] { c.createTable("b", {{"x", Type::Text}, {"x", Type::Text}}); }),
              ErrorKind::DuplicateColumn);
    EXPECT_EQ(c.createTable("b", cols()), 2u);
}

TEST(CatalogValidation, EmptyNamesRejected) {
    Catalog c;
    EXPECT_EQ(kindOf([&] { c.createTable("", cols()); }), ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.createTable("t", {}); }), ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.createTable("t", {{"", Type::Integer}}); }), ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.createTable("t", {{"a", Type::Integer}, {"", Type::Text}}); }),
              ErrorKind::Internal);
    EXPECT_EQ(c, Catalog{});
    EXPECT_FALSE(c.hasTable("t"));

    c.createTable("t", cols());
    Catalog before = c;
    EXPECT_EQ(kindOf([&] { c.addColumn("t", {"", Type::Integer}); }), ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.createIndex("", "t", "id", IndexKind::Hash); }), ErrorKind::Internal);
    EXPECT_EQ(c, before);
    EXPECT_EQ(c.createTable("u", cols()), 2u);
}

TEST(CatalogValidation, EmptyNameCheckedFirst) {
    Catalog c;
    c.createTable("t", cols());
    Catalog before = c;
    EXPECT_EQ(kindOf([&] { c.createTable("t", {{"", Type::Integer}}); }), ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.addColumn("nope", {"", Type::Integer}); }), ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.createIndex("", "nope", "id", IndexKind::BTree); }),
              ErrorKind::Internal);
    EXPECT_EQ(kindOf([&] { c.createIndex("", "t", "nope", IndexKind::BTree); }),
              ErrorKind::Internal);
    EXPECT_EQ(c, before);
}

} // namespace
} // namespace lusql
