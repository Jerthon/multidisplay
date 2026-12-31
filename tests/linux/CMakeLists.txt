# Partes do Linux que dispensam sessão gráfica.
pkg_check_modules(TEST_SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(TEST_EIS REQUIRED IMPORTED_TARGET libeis-1.0)
pkg_check_modules(TEST_PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
md_add_test(portal_tests SOURCES kwin_touch_test.cpp loopback_test.cpp
                                 pipewire_test.cpp portal_test.cpp process_test.cpp
            LIBS md::linux PkgConfig::TEST_SYSTEMD PkgConfig::TEST_EIS PkgConfig::TEST_PIPEWIRE)
target_include_directories(portal_tests PRIVATE ${PROJECT_SOURCE_DIR}/platform/linux/src)
target_link_options(portal_tests PRIVATE
    LINKER:--wrap=pw_thread_loop_start,--wrap=pw_context_load_module)

# Fora do preset tsan: quase tudo aqui roda em threads do GStreamer, um binário sem instrumentação, e
# a ferramenta só produziria alarmes falsos.
if(MD_SANITIZE MATCHES "thread")
  return()
endif()
pkg_check_modules(TEST_GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)
md_add_test(linux_tests SOURCES video_test.cpp LIBS md::linux PkgConfig::TEST_GST)
