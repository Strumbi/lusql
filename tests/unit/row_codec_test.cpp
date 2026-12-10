// Testovi kodiranja retka (korak 11a.3).
#include "storage/row_codec.h"

#include "lusql/error.h"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace lusql {
namespace {

using Bytes = std::vector<std::uint8_t>;

const std::vector<Type> kTypes4 = {Type::Integer, Type::Text, Type::Integer, Type::Boolean};

void expectInternal(const Row& row, const std::vector<Type>& types) {
    try {
        (void)encodedSize(row, types);
        FAIL() << "encodedSize nije bacio";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
    try {
        (void)encodeRow(row, types);
        FAIL() << "encodeRow nije bacio";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
}

TEST(RowCodec, ExactBytesForMixedRowWithNull) {
    const Row row{makeInt(1), makeText("ab"), kNull, makeBool(true)};
    // col_count=4 | bitmapa 0b0100 | i64 1 | u32 2 + "ab" | bool 1
    const Bytes expect = {0x04, 0x00, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
                          0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 'a',  'b',  0x01};
    const Bytes got = encodeRow(row, kTypes4);
    EXPECT_EQ(got, expect);
    EXPECT_EQ(encodedSize(row, kTypes4), expect.size());
    const auto back = decodeRow(got, kTypes4);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(*back, row);
}

TEST(RowCodec, NegativeIntegerAndDoubleBytesAreLittleEndian) {
    const std::vector<Type> t = {Type::Integer, Type::Double};
    const Bytes got = encodeRow(Row{makeInt(-2), makeDouble(1.0)}, t);
    const Bytes expect = {0x02, 0x00, 0x00, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                          0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F};
    EXPECT_EQ(got, expect);
}

TEST(RowCodec, EmptyRowIsJustColCount) {
    const Bytes got = encodeRow(Row{}, kTypes4);
    EXPECT_EQ(got, (Bytes{0x00, 0x00}));
    const auto back = decodeRow(got, kTypes4);
    ASSERT_TRUE(back.has_value());
    EXPECT_TRUE(back->empty());
}

TEST(RowCodec, RoundTripExtremesAndEmptyString) {
    const std::vector<Type> t = {Type::Integer, Type::Integer, Type::Text,
                                 Type::Text,    Type::Boolean, Type::Boolean};
    const Row row{makeInt(std::numeric_limits<std::int64_t>::min()),
                  makeInt(std::numeric_limits<std::int64_t>::max()),
                  makeText(""),
                  makeText(std::string("a\0b\xff", 4)),
                  makeBool(false),
                  makeBool(true)};
    const auto back = decodeRow(encodeRow(row, t), t);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(*back, row);
}

TEST(RowCodec, DoubleRoundTripIsBitExact) {
    const std::vector<Type> t(1, Type::Double);
    const double nan_payload = std::bit_cast<double>(0x7FF8000000001234ull);
    for (double d :
         {0.0, -0.0, 1.5, -1.5, std::numeric_limits<double>::infinity(),
          -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::denorm_min(),
          std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(),
          std::numeric_limits<double>::quiet_NaN(), nan_payload}) {
        const auto back = decodeRow(encodeRow(Row{makeDouble(d)}, t), t);
        ASSERT_TRUE(back.has_value());
        ASSERT_EQ(back->size(), 1u);
        EXPECT_EQ(std::bit_cast<std::uint64_t>(std::get<double>((*back)[0])),
                  std::bit_cast<std::uint64_t>(d));
    }
    // -0.0 se razlikuje od 0.0 u bajtovima
    EXPECT_NE(encodeRow(Row{makeDouble(-0.0)}, t), encodeRow(Row{makeDouble(0.0)}, t));
}

TEST(RowCodec, BitmapSizeFor8_9_16_17Columns) {
    for (std::size_t cols : {1u, 8u, 9u, 16u, 17u}) {
        const std::vector<Type> t(cols, Type::Boolean);
        const Row allNull(cols, kNull);
        const Bytes b = encodeRow(allNull, t);
        EXPECT_EQ(b.size(), 2 + (cols + 7) / 8) << cols;
        const auto back = decodeRow(b, t);
        ASSERT_TRUE(back.has_value());
        EXPECT_EQ(*back, allNull);
    }
}

TEST(RowCodec, BitmapBitOrderIsLsbFirstAcrossBytes) {
    const std::vector<Type> t(9, Type::Boolean);
    Row row(9, makeBool(true));
    row[0] = kNull;
    row[8] = kNull;
    const Bytes b = encodeRow(row, t);
    // bitmapa je 2 bajta: bit 0 u bajtu 0, bit 8 (= bit 0) u bajtu 1
    EXPECT_EQ(b[2], 0x01);
    EXPECT_EQ(b[3], 0x01);
    EXPECT_EQ(b.size(), 2u + 2u + 7u); // 7 bool vrijednosti
    EXPECT_EQ(*decodeRow(b, t), row);
}

TEST(RowCodec, SeventeenColumnsMixedRoundTrip) {
    std::vector<Type> t;
    Row row;
    for (int i = 0; i < 17; ++i) {
        t.push_back(i % 2 ? Type::Text : Type::Integer);
        if (i % 3 == 0)
            // Zaobilaženje GCC -Wmaybe-uninitialized (lažno pozitivno, -O2, inline-an
            // std::variant move): konstruiraj NULL na mjestu umjesto kopije kNull. Ne vraćaj na
            // push_back(kNull).
            row.emplace_back(Null{});
        else if (i % 2)
            row.push_back(makeText(std::string(static_cast<std::size_t>(i), 'x')));
        else
            row.push_back(makeInt(i * 1000));
    }
    const Bytes b = encodeRow(row, t);
    EXPECT_EQ(b.size(), encodedSize(row, t));
    EXPECT_EQ(*decodeRow(b, t), row);
}

TEST(RowCodec, ShortRecordDecodedAgainstWiderSchemaIsShorterRow) {
    const std::vector<Type> narrow = {Type::Integer, Type::Text};
    const Row row{makeInt(5), makeText("hi")};
    const Bytes b = encodeRow(row, narrow);
    const std::vector<Type> wide = {Type::Integer, Type::Text, Type::Boolean, Type::Double};
    const auto back = decodeRow(b, wide);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(*back, row); // dopunu NULL-ovima radi storage, ne codec
}

TEST(RowCodec, EncodeRowShorterThanTypesIsAllowed) {
    const Row row{makeInt(1)};
    const Bytes b = encodeRow(row, kTypes4);
    EXPECT_EQ(b[0], 1);
    EXPECT_EQ(b.size(), 2u + 1u + 8u);
}

TEST(RowCodec, DecodeRejectsTruncatedRecords) {
    const Row row{makeInt(1), makeText("abc"), makeInt(2), makeBool(true)};
    const Bytes full = encodeRow(row, kTypes4);
    ASSERT_TRUE(decodeRow(full, kTypes4).has_value());
    for (std::size_t len = 0; len < full.size(); ++len) {
        const Bytes cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(len));
        EXPECT_EQ(decodeRow(cut, kTypes4), std::nullopt) << "duljina " << len;
    }
}

TEST(RowCodec, DecodeRejectsBadBoolean) {
    const std::vector<Type> t = {Type::Boolean};
    EXPECT_TRUE(decodeRow(Bytes{0x01, 0x00, 0x00, 0x00}, t).has_value());
    EXPECT_TRUE(decodeRow(Bytes{0x01, 0x00, 0x00, 0x01}, t).has_value());
    EXPECT_EQ(decodeRow(Bytes{0x01, 0x00, 0x00, 0x02}, t), std::nullopt);
    EXPECT_EQ(decodeRow(Bytes{0x01, 0x00, 0x00, 0xFF}, t), std::nullopt);
}

TEST(RowCodec, DecodeRejectsColCountWiderThanTypes) {
    const std::vector<Type> t = {Type::Boolean};
    // col_count 2, bitmapa 1 B, dvije vrijednosti
    EXPECT_EQ(decodeRow(Bytes{0x02, 0x00, 0x00, 0x01, 0x01}, t), std::nullopt);
    // col_count 0xFFFF
    EXPECT_EQ(decodeRow(Bytes{0xFF, 0xFF}, t), std::nullopt);
}

TEST(RowCodec, DecodeRejectsTrailingBytes) {
    const std::vector<Type> t = {Type::Boolean};
    EXPECT_TRUE(decodeRow(Bytes{0x01, 0x00, 0x00, 0x01}, t).has_value());
    EXPECT_EQ(decodeRow(Bytes{0x01, 0x00, 0x00, 0x01, 0x00}, t), std::nullopt);
    // i kad je sve NULL
    EXPECT_EQ(decodeRow(Bytes{0x01, 0x00, 0x01, 0x00}, t), std::nullopt);
}

TEST(RowCodec, DecodeRejectsTextLengthBeyondRecord) {
    const std::vector<Type> t = {Type::Text};
    // duljina 5, a ima samo 2 bajta
    EXPECT_EQ(decodeRow(Bytes{0x01, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 'a', 'b'}, t),
              std::nullopt);
    // ogromna duljina ne smije overflowati
    EXPECT_EQ(decodeRow(Bytes{0x01, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 'a'}, t), std::nullopt);
}

TEST(RowCodec, DecodeRejectsMissingBitmap) {
    EXPECT_EQ(decodeRow(Bytes{}, kTypes4), std::nullopt);
    EXPECT_EQ(decodeRow(Bytes{0x04}, kTypes4), std::nullopt);
    EXPECT_EQ(decodeRow(Bytes{0x04, 0x00}, kTypes4), std::nullopt); // bitmapa fali
}

TEST(RowCodec, DecodeNeverThrowsOnGarbage) {
    // Deterministički "smeće" ulazi svih malih duljina.
    std::uint32_t s = 12345;
    for (int n = 0; n < 2000; ++n) {
        Bytes b(static_cast<std::size_t>(n % 40));
        for (auto& x : b) {
            s = s * 1664525u + 1013904223u;
            x = static_cast<std::uint8_t>(s >> 24);
        }
        EXPECT_NO_THROW((void)decodeRow(b, kTypes4));
    }
}

TEST(RowCodec, EncodeThrowsInternalForRowWiderThanTypes) {
    expectInternal(Row{makeInt(1), makeText("a")}, std::vector<Type>{Type::Integer});
}

TEST(RowCodec, EncodeThrowsInternalForTypeMismatch) {
    expectInternal(Row{makeText("x")}, std::vector<Type>{Type::Integer});
    expectInternal(Row{makeInt(1)}, std::vector<Type>{Type::Text});
    expectInternal(Row{makeBool(true)}, std::vector<Type>{Type::Integer});
    expectInternal(Row{makeInt(1)}, std::vector<Type>{Type::Double});
    expectInternal(Row{makeDouble(1.0)}, std::vector<Type>{Type::Integer});
}

TEST(RowCodec, EncodeThrowsInternalForMoreThan65535Values) {
    const std::vector<Type> t(65536, Type::Boolean);
    expectInternal(Row(65536, kNull), t);
}

TEST(RowCodec, NullIsAcceptedForEveryType) {
    for (Type ty : {Type::Integer, Type::Text, Type::Boolean, Type::Double}) {
        const std::vector<Type> t = {ty};
        const Bytes b = encodeRow(Row{kNull}, t);
        EXPECT_EQ(b, (Bytes{0x01, 0x00, 0x01}));
    }
}

} // namespace
} // namespace lusql
