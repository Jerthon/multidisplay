# O canal do lado do Android entra aqui porque só depende do que o Linux também tem: os dois lados do cabo
# são testados juntos, sem aparelho.
set(ANDROID_NATIVE ${PROJECT_SOURCE_DIR}/apps/android/app/src/main/cpp)
if(MD_SYSTEM STREQUAL "linux")
  set(ANDROID_SIDE accessory_channel_test.cpp ${ANDROID_NATIVE}/accessory_channel.cpp)
endif()
md_add_test(usb_tests SOURCES accessory_test.cpp ${ANDROID_SIDE} LIBS md::usb)
target_include_directories(usb_tests PRIVATE ${ANDROID_NATIVE})
target_compile_definitions(usb_tests PRIVATE
  MD_UDEV_RULE="${PROJECT_SOURCE_DIR}/packaging/linux/70-multidisplay.rules")

# O cabo inteiro contra um celular simulado no barramento. O umockdev entra no lugar do sistema por
# pré-carregamento, o que o ThreadSanitizer não aceita.
if(MD_SYSTEM_LIBRARIES)
  pkg_check_modules(UMOCKDEV IMPORTED_TARGET umockdev-1.0)
endif()
if(UMOCKDEV_FOUND AND NOT MD_SANITIZE MATCHES "thread")
  add_executable(usb_host_tests usb_host_test.cpp)
  target_include_directories(usb_host_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
  target_link_libraries(usb_host_tests PRIVATE md::usb md_warnings PkgConfig::UMOCKDEV GTest::gmock_main)
  gtest_discover_tests(usb_host_tests PROPERTIES TIMEOUT 120
    # O ponto e vírgula escapado mantém as duas variáveis em um valor só.
    ENVIRONMENT "LD_PRELOAD=libumockdev-preload.so.0\\;ASAN_OPTIONS=verify_asan_link_order=0")
endif()
