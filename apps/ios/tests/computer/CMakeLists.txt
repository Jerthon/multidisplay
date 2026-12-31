# O computador de ensaio, que o aplicativo encontra no próprio Mac em que o simulador roda.
cmake_minimum_required(VERSION 3.25)
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.3 CACHE STRING "" FORCE)
project(MultiDisplayEnsaio LANGUAGES C CXX)

get_filename_component(MD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
include("${MD_ROOT}/cmake/OpenSSL.cmake")
md_build_openssl("${MD_ROOT}/build/terceiros" macos-${CMAKE_HOST_SYSTEM_PROCESSOR}
  "${CMAKE_OSX_DEPLOYMENT_TARGET}")

# O motor do computador sem o programa do Mac, que lê e muda a área de trabalho de verdade.
set(MD_BUILD_HOST OFF CACHE BOOL "" FORCE)
set(MD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(MD_WARNINGS_AS_ERRORS OFF CACHE BOOL "")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_subdirectory("${MD_ROOT}" nucleo)
add_subdirectory("${MD_ROOT}/host" motor)

set(native "${CMAKE_CURRENT_SOURCE_DIR}/../../native")
add_executable(computador main.mm ${native}/avcc.cpp ${native}/encoded_frame.cpp)
target_include_directories(computador PRIVATE ${native})
target_compile_options(computador PRIVATE -fobjc-arc)
target_link_libraries(computador PRIVATE
  md::host md::media md_warnings
  "-framework CoreFoundation" "-framework CoreGraphics" "-framework CoreMedia" "-framework CoreText"
  "-framework CoreVideo" "-framework Foundation" "-framework VideoToolbox")
