# Versões de terceiros, em um só lugar para todos os sistemas. Cada uma é fixada por identificador
# imutável. A da OpenSSL fica em tools/build-openssl.sh.
set(MD_LIBDATACHANNEL_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git)
set(MD_LIBDATACHANNEL_COMMIT af4d275e6a61ba3da7ed83dec8d2edb63f51a2bc) # v0.25.0
set(MD_OPUS_URL https://downloads.xiph.org/releases/opus/opus-1.6.1.tar.gz)
set(MD_OPUS_SHA256 6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1)
# No Linux, as próximas vêm da distribuição.
set(MD_LIBUSB_URL https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.tar.bz2)
set(MD_LIBUSB_SHA256 fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf)
set(MD_QRENCODE_URL https://github.com/fukuchi/libqrencode/archive/refs/tags/v4.1.1.tar.gz)
set(MD_QRENCODE_SHA256 5385bc1b8c2f20f3b91d258bf8ccc8cf62023935df2d2676b5b67049f31a049c)
# Só no Windows: o driver das telas, assinado por quem o faz.
set(MD_DRIVER_URL https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/download/26.12.3/VirtualDisplayDriver-x64.Driver.Only.zip)
set(MD_DRIVER_SHA256 9238068c6288e05445381e7bfb111d71e1a554d44f5f9293d5156d181c83c066)
set(MD_GTEST_URL https://github.com/google/googletest/releases/download/v1.18.0/googletest-1.18.0.tar.gz)
set(MD_GTEST_SHA256 6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5)
