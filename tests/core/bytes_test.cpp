// Leitura e escrita binárias: nenhuma entrada lê além do fim nem estoura contas.
#include <gtest/gtest.h>

#include "md/core/bytes.hpp"

using namespace md;

TEST(Bytes, IdaEVoltaEmOrdemDeRede) {
    Bytes data;
    ByteWriter writer(data);
    writer.u8(0x12);
    writer.u16(0x3456);
    writer.u32(0x789ABCDE);
    writer.u64(0x0102030405060708);
    EXPECT_EQ(data[1], 0x34);

    ByteReader reader(data);
    EXPECT_EQ(reader.u8(), 0x12);
    EXPECT_EQ(reader.u16(), 0x3456);
    EXPECT_EQ(reader.u32(), 0x789ABCDEU);
    EXPECT_EQ(reader.u64(), 0x0102030405060708U);
    EXPECT_TRUE(reader.ok());
    EXPECT_EQ(reader.remaining(), 0U);
}

TEST(Bytes, LeituraAlemDoFimFalhaDeFormaPermanente) {
    const Bytes data{1, 2, 3};
    ByteReader reader(data);
    EXPECT_EQ(reader.u32(), 0U);
    EXPECT_FALSE(reader.ok());
    // Mesmo havendo bytes, uma leitura válida depois da falha não pode parecer confiável.
    EXPECT_EQ(reader.u8(), 0);
    EXPECT_EQ(reader.remaining(), 0U);
}

TEST(Bytes, TamanhoGiganteNaoEstouraAConta) {
    const Bytes data{1, 2, 3};
    ByteReader reader(data);
    (void)reader.u8();
    EXPECT_TRUE(reader.bytes(SIZE_MAX).empty());
    EXPECT_FALSE(reader.ok());
}
