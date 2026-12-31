# Biblioteca nativa do aplicativo: o mesmo núcleo do computador mais a camada de mídia do Android.
cmake_minimum_required(VERSION 3.25)
project(multidisplay_android VERSION "${MD_PROJECT_VERSION}" LANGUAGES C CXX)

get_filename_component(MD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../.." ABSOLUTE)
set(MD_ANDROID "${MD_ROOT}/apps/android")
set(MD_THIRD_PARTY "${MD_ANDROID}/third_party")

# Uma OpenSSL por arquitetura e nível do Android, dividida por todas as variantes.
include("${MD_ROOT}/cmake/OpenSSL.cmake")
md_build_openssl("${MD_THIRD_PARTY}" "${ANDROID_ABI}" "${ANDROID_PLATFORM_LEVEL}" "${ANDROID_NDK}")

# Fontes comuns a todas as arquiteturas, baixados uma única vez.
include(FetchContent)
include("${MD_ROOT}/cmake/Versions.cmake")
file(MAKE_DIRECTORY "${MD_THIRD_PARTY}")
file(LOCK "${MD_THIRD_PARTY}/.fontes.lock")
function(md_fetch name directory)
  if(NOT EXISTS "${MD_THIRD_PARTY}/${directory}/CMakeLists.txt")
    FetchContent_Populate(${name}
      SOURCE_DIR "${MD_THIRD_PARTY}/${directory}"
      BINARY_DIR "${CMAKE_BINARY_DIR}/fetch/${name}-build"
      SUBBUILD_DIR "${CMAKE_BINARY_DIR}/fetch/${name}-subbuild"
      ${ARGN})
  endif()
  string(TOUPPER "${name}" upper)
  set(FETCHCONTENT_SOURCE_DIR_${upper} "${MD_THIRD_PARTY}/${directory}" CACHE PATH "" FORCE)
endfunction()
string(SUBSTRING "${MD_LIBDATACHANNEL_COMMIT}" 0 12 MD_LIBDATACHANNEL_SHORT)
string(SUBSTRING "${MD_OPUS_SHA256}" 0 12 MD_OPUS_SHORT)
md_fetch(libdatachannel "libdatachannel-${MD_LIBDATACHANNEL_SHORT}"
  GIT_REPOSITORY "${MD_LIBDATACHANNEL_REPOSITORY}" GIT_TAG "${MD_LIBDATACHANNEL_COMMIT}")
md_fetch(opus "opus-${MD_OPUS_SHORT}" URL "${MD_OPUS_URL}" URL_HASH "SHA256=${MD_OPUS_SHA256}")
file(LOCK "${MD_THIRD_PARTY}/.fontes.lock" RELEASE)

set(MD_BUILD_HOST OFF CACHE BOOL "" FORCE)
set(MD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
add_subdirectory("${MD_ROOT}" nucleo)

# A AAudio só é confiável a partir do Android 9. A biblioteca nem carregaria onde ela não existe.
if(ANDROID_PLATFORM_LEVEL LESS 28)
  set(MD_AUDIO audio_opensl.cpp)
  set(MD_AUDIO_LIBRARY OpenSLES)
else()
  set(MD_AUDIO audio_aaudio.cpp)
  set(MD_AUDIO_LIBRARY aaudio)
endif()

add_library(multidisplay SHARED
  accessory_channel.cpp
  audio_devices.cpp
  ${MD_AUDIO}
  device_bridge.cpp
  jni_entry.cpp
  jni_support.cpp
  screen_player.cpp)
target_compile_features(multidisplay PRIVATE cxx_std_20)
target_link_libraries(multidisplay PRIVATE
  md::device nlohmann_json::nlohmann_json md_warnings ${MD_AUDIO_LIBRARY} mediandk android log)
# Páginas de 16 KB, exigidas pelos aparelhos mais novos.
target_link_options(multidisplay PRIVATE -Wl,-z,max-page-size=16384)
