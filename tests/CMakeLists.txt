if(MD_SYSTEM_LIBRARIES)
  find_package(GTest REQUIRED)
else()
  set(INSTALL_GTEST OFF CACHE INTERNAL "")
  FetchContent_Declare(googletest URL ${MD_GTEST_URL} URL_HASH SHA256=${MD_GTEST_SHA256}
    EXCLUDE_FROM_ALL SYSTEM)
  FetchContent_MakeAvailable(googletest)
endif()
include(GoogleTest)
# Compilados em outro sistema, os casos só são listados na hora de testar.
if(CMAKE_CROSSCOMPILING)
  set(CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
endif()

# Reúne em um grupo à parte, que não vai no instalador, o que roda também em um Windows de verdade. Ver
# packaging/lifecycle.ps1.
function(md_install_test target)
  if(WIN32)
    install(TARGETS ${target} RUNTIME DESTINATION . COMPONENT ensaio EXCLUDE_FROM_ALL)
  endif()
endfunction()

# Declara um executável de teste e registra cada caso no CTest.
function(md_add_test name)
  cmake_parse_arguments(ARG "ONE_BY_ONE" "TIMEOUT" "SOURCES;LIBS" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
  target_link_libraries(${name} PRIVATE ${ARG_LIBS} md_standalone md_warnings GTest::gmock_main)
  # Só contém um travamento. Com folga, um computador ocupado não vira falha.
  if(NOT ARG_TIMEOUT)
    set(ARG_TIMEOUT 120)
  endif()
  set(properties TIMEOUT ${ARG_TIMEOUT})
  if(ARG_ONE_BY_ONE)
    list(APPEND properties RESOURCE_LOCK ${name})
  endif()
  if(MD_SANITIZE MATCHES "thread")
    list(APPEND properties ENVIRONMENT "TSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tests/tsan.supp")
  endif()
  gtest_discover_tests(${name} PROPERTIES ${properties} DISCOVERY_TIMEOUT 60)
  md_install_test(${name})
endfunction()

md_add_test(core_tests
  SOURCES
    core/arrangement_test.cpp
    core/bytes_test.cpp
    core/clock_sync_test.cpp
    core/executor_test.cpp
    core/features_test.cpp
    core/messages_test.cpp
    core/metrics_test.cpp
    core/mux_test.cpp
    core/quality_test.cpp
    core/queue_test.cpp
    core/session_test.cpp
    core/touch_test.cpp
    core/viewport_test.cpp
  LIBS md::core nlohmann_json::nlohmann_json)

if(TARGET md_media)
  add_subdirectory(media)
endif()
if(TARGET md_transport)
  add_subdirectory(transport)
endif()
if(TARGET md_device)
  add_subdirectory(device)
endif()
if(TARGET md_host)
  add_subdirectory(host)
endif()
if(TARGET md_usb)
  add_subdirectory(usb)
endif()
if(TARGET multidisplay-agent)
  add_subdirectory(agent)
endif()
if(TARGET md_ui)
  add_subdirectory(ui)
endif()
if(TARGET md_windows)
  add_subdirectory(windows)
endif()
if(TARGET md_macos)
  add_subdirectory(macos)
endif()
if(TARGET md_linux)
  add_subdirectory(linux)
  add_subdirectory(desktop)
  # O firewalld ignora em silêncio um serviço com XML inválido, e a pessoa só veria a conexão falhar.
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME Pacote.ServicoDoFirewalld
    COMMAND ${Python3_EXECUTABLE} -c "import sys, xml.etree.ElementTree as e; e.parse(sys.argv[1])"
            ${PROJECT_SOURCE_DIR}/packaging/linux/multidisplay.firewalld.xml)
endif()
if(MD_BUILD_FUZZERS)
  add_subdirectory(fuzz)
endif()
