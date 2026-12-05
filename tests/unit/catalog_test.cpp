#include "catalog/catalog.h"

#include "lusql/error.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace lusql {
namespace {

std::vector<ColumnDef> cols() {
    return {{"id", Type::Integer}, {"name", Type::Text}};
}

TEST(Catalog, CreateTableAssignsIncreasingIds) {
    Catalog c;
    EXPECT_EQ(c.createTable("a", cols()), 1u);
    EXPECT_EQ(c.createTable("b", cols()), 2u);
    EXPECT_EQ(c.createTable("c", cols()), 3u);
}

TEST(Catalog, GetTableReturnsSchema) {
    Catalog c;
    TableId id = c.createTable("users", cols());
    const TableSchema& t = c.getTable("users");
    EXPECT_EQ(t.id, id);
    EXPECT_EQ(t.name, "users");
    EXPECT_EQ(t.columns, cols());
    EXPECT_TRUE(t.indexes.empty());
    EXPECT_TRUE(c.hasTable("users"));
}

TEST(Catalog, GetUnknownTableThrowsNoSuchTable) {
    Catalog c;
    try {
        c.getTable("x");
        FAIL() << "expected throw";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
        EXPECT_EQ(std::string(e.what()), "no such table: x");
    }
}

TEST(Catalog, DropTableRemovesTableAndIndexes) {
    Catalog c;
    TableId id = c.createTable("t", cols());
    c.createIndex("i1", "t", "id", IndexKind::Hash);
    TableSchema removed = c.dropTable("t");
    EXPECT_EQ(removed.id, id);
    EXPECT_EQ(removed.name, "t");
    ASSERT_EQ(removed.indexes.size(), 1u);
    EXPECT_EQ(removed.indexes[0].name, "i1");
    EXPECT_FALSE(c.hasTable("t"));
    EXPECT_EQ(c.findTable("t"), nullptr);
    EXPECT_TRUE(c.listTables().empty());
}

TEST(Catalog, DropUnknownTableThrows) {
    Catalog c;
    try {
        c.dropTable("x");
        FAIL() << "expected throw";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
    }
}

TEST(Catalog, TableIdNotReusedAfterDrop) {
    Catalog c;
    c.createTable("a", cols());
    c.createTable("b", cols());
    c.dropTable("b");
    EXPECT_EQ(c.createTable("c", cols()), 3u);
}

TEST(Catalog, AddColumnAppendsAtEnd) {
    Catalog c;
    c.createTable("t", cols());
    c.addColumn("t", {"age", Type::Integer});
    const TableSchema& t = c.getTable("t");
    ASSERT_EQ(t.columns.size(), 3u);
    EXPECT_EQ(t.columns[0].name, "id");
    EXPECT_EQ(t.columns[1].name, "name");
    EXPECT_EQ(t.columns[2], (ColumnDef{"age", Type::Integer}));
}

TEST(Catalog, AddColumnReturnsPosition) {
    Catalog c;
    c.createTable("t", cols());
    EXPECT_EQ(c.addColumn("t", {"a", Type::Integer}), 2u);
    EXPECT_EQ(c.addColumn("t", {"b", Type::Text}), 3u);
}

TEST(Catalog, CreateIndexStoresDef) {
    Catalog c;
    c.createTable("t", cols());
    IndexDef d = c.createIndex("idx", "t", "name", IndexKind::BTree);
    EXPECT_EQ(d, (IndexDef{"idx", "t", "name", IndexKind::BTree}));
    const TableSchema& t = c.getTable("t");
    ASSERT_EQ(t.indexes.size(), 1u);
    EXPECT_EQ(t.indexes[0], d);
}

TEST(Catalog, CreateIndexUnknownTableThrows) {
    Catalog c;
    try {
        c.createIndex("idx", "nope", "id", IndexKind::Hash);
        FAIL() << "expected throw";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
        EXPECT_NE(std::string(e.what()).find("nope"), std::string::npos);
    }
}

TEST(Catalog, CreateIndexUnknownColumnThrows) {
    Catalog c;
    c.createTable("t", cols());
    try {
        c.createIndex("idx", "t", "missingCol", IndexKind::Hash);
        FAIL() << "expected throw";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownColumn);
        EXPECT_NE(std::string(e.what()).find("missingCol"), std::string::npos);
    }
}

TEST(Catalog, DropIndexesOfReturnsRemoved) {
    Catalog c;
    c.createTable("t", cols());
    IndexDef a = c.createIndex("i1", "t", "id", IndexKind::Hash);
    IndexDef b = c.createIndex("i2", "t", "name", IndexKind::BTree);
    std::vector<IndexDef> removed = c.dropIndexesOf("t");
    EXPECT_EQ(removed, (std::vector<IndexDef>{a, b}));
    EXPECT_TRUE(c.getTable("t").indexes.empty());
    EXPECT_TRUE(c.dropIndexesOf("t").empty());
    EXPECT_THROW(c.dropIndexesOf("nope"), LusqlError);
}

TEST(Catalog, ListTablesSorted) {
    Catalog c;
    c.createTable("c", cols());
    c.createTable("a", cols());
    c.createTable("b", cols());
    EXPECT_EQ(c.listTables(), (std::vector<std::string>{"a", "b", "c"}));
}

TEST(Catalog, ListTablesEmpty) {
    Catalog c;
    EXPECT_TRUE(c.listTables().empty());
}

TEST(Catalog, ColumnIndexDelegates) {
    Catalog c;
    c.createTable("t", cols());
    EXPECT_EQ(c.columnIndex("t", "id"), std::optional<std::size_t>(0));
    EXPECT_EQ(c.columnIndex("t", "name"), std::optional<std::size_t>(1));
    EXPECT_EQ(c.columnIndex("t", "zzz"), std::nullopt);
}

TEST(Catalog, ColumnIndexUnknownTableThrows) {
    Catalog c;
    try {
        c.columnIndex("x", "id");
        FAIL() << "expected throw";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
    }
}

TEST(Catalog, FindTableNullptrWhenMissing) {
    Catalog c;
    EXPECT_EQ(c.findTable("x"), nullptr);
    c.createTable("x", cols());
    EXPECT_NE(c.findTable("x"), nullptr);
}

TEST(Catalog, FailedCreateIndexOrAddColumnLeavesCatalogUnchanged) {
    Catalog c;
    c.createTable("t", cols());
    c.createIndex("i1", "t", "id", IndexKind::Hash);
    const Catalog before = c;

    EXPECT_THROW(c.createIndex("i2", "nope", "id", IndexKind::Hash), LusqlError);
    EXPECT_EQ(c, before);
    EXPECT_THROW(c.createIndex("i2", "t", "nocol", IndexKind::Hash), LusqlError);
    EXPECT_EQ(c, before);
    EXPECT_THROW(c.addColumn("nope", {"x", Type::Integer}), LusqlError);
    EXPECT_EQ(c, before);
    EXPECT_THROW(c.dropTable("nope"), LusqlError);
    EXPECT_EQ(c, before);
}

} // namespace
} // namespace lusql
