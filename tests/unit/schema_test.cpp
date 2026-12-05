#include "catalog/schema.h"

#include <gtest/gtest.h>

#include <optional>

namespace lusql {
namespace {

TableSchema makeSchema() {
    TableSchema s;
    s.name = "users";
    s.columns = {{"id", Type::Integer}, {"name", Type::Text}, {"age", Type::Integer}};
    return s;
}

TEST(Schema, IndexKindName) {
    EXPECT_EQ(indexKindName(IndexKind::Hash), "HASH");
    EXPECT_EQ(indexKindName(IndexKind::BTree), "BTREE");
}

TEST(Schema, ColumnDefEquality) {
    ColumnDef a{"id", Type::Integer};
    EXPECT_EQ(a, (ColumnDef{"id", Type::Integer}));
    EXPECT_NE(a, (ColumnDef{"other", Type::Integer}));
    EXPECT_NE(a, (ColumnDef{"id", Type::Text}));
}

TEST(Schema, IndexDefEquality) {
    IndexDef a{"idx", "users", "id", IndexKind::Hash};
    EXPECT_EQ(a, (IndexDef{"idx", "users", "id", IndexKind::Hash}));
    EXPECT_NE(a, (IndexDef{"idx2", "users", "id", IndexKind::Hash}));
    EXPECT_NE(a, (IndexDef{"idx", "orders", "id", IndexKind::Hash}));
    EXPECT_NE(a, (IndexDef{"idx", "users", "age", IndexKind::Hash}));
    EXPECT_NE(a, (IndexDef{"idx", "users", "id", IndexKind::BTree}));
}

TEST(Schema, ColumnIndexFindsPosition) {
    const TableSchema s = makeSchema();
    EXPECT_EQ(s.columnIndex("id"), std::optional<std::size_t>(0));
    EXPECT_EQ(s.columnIndex("name"), std::optional<std::size_t>(1));
    EXPECT_EQ(s.columnIndex("age"), std::optional<std::size_t>(2));
}

TEST(Schema, ColumnIndexCaseInsensitive) {
    const TableSchema s = makeSchema();
    EXPECT_EQ(s.columnIndex("ID"), std::optional<std::size_t>(0));
    EXPECT_EQ(s.columnIndex("NaMe"), std::optional<std::size_t>(1));
    EXPECT_EQ(s.columnIndex("AGE"), std::optional<std::size_t>(2));
    EXPECT_EQ(s.columnIndex("agee"), std::nullopt);
}

TEST(Schema, ColumnIndexMissingIsNullopt) {
    const TableSchema s = makeSchema();
    EXPECT_EQ(s.columnIndex("nope"), std::nullopt);
    EXPECT_EQ(s.columnIndex(""), std::nullopt);
    TableSchema empty;
    EXPECT_EQ(empty.columnIndex("id"), std::nullopt);
}

TEST(Schema, DefaultIdIsInvalid) {
    EXPECT_EQ(TableSchema{}.id, kInvalidTableId);
    EXPECT_EQ(kInvalidTableId, 0u);
}

TEST(Schema, TableSchemaEquality) {
    const TableSchema a = makeSchema();
    EXPECT_EQ(a, makeSchema());

    TableSchema b = makeSchema();
    b.id = 1;
    EXPECT_NE(a, b);
    b = makeSchema();
    b.name = "x";
    EXPECT_NE(a, b);
    b = makeSchema();
    b.columns.push_back({"extra", Type::Text});
    EXPECT_NE(a, b);
    b = makeSchema();
    b.indexes.push_back({"idx", "users", "id", IndexKind::Hash});
    EXPECT_NE(a, b);
}

} // namespace
} // namespace lusql
