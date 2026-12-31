# Aplicativo de iPhone e iPad: o mesmo núcleo do computador mais a camada de mídia da Apple e as telas. O
# projeto do Xcode é gerado daqui e não fica no repositório. tools/ios.sh passa as opções certas.
cmake_minimum_required(VERSION 3.25)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" OR NOT CMAKE_GENERATOR STREQUAL "Xcode")
  message(FATAL_ERROR "Use tools/ios.sh ou as opções -G Xcode -DCMAKE_SYSTEM_NAME=iOS.")
endif()

get_filename_component(MD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# Uma configuração só. cmake/Hardening.cmake reserva as proteções às versões de distribuição e olha este nome.
set(CMAKE_BUILD_TYPE Release)
set(CMAKE_CONFIGURATION_TYPES Release)
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)
# A primeira versão em que a biblioteca do C++ do sistema tem tudo o que o núcleo usa.
set(CMAKE_OSX_DEPLOYMENT_TARGET 16.4 CACHE STRING "" FORCE)
# O iOS só aceita programas assinados. Para conhecer o compilador, basta uma biblioteca.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_Swift_LANGUAGE_VERSION 5)
set(CMAKE_XCODE_GENERATE_TOP_LEVEL_PROJECT_ONLY ON)

# Uma versão só, a do CMakeLists.txt da raiz, para o computador e os aplicativos.
file(READ "${MD_ROOT}/CMakeLists.txt" text)
string(REGEX MATCH "VERSION ([0-9]+\\.[0-9]+\\.[0-9]+)" text "${text}")
project(MultiDisplayiOS VERSION "${CMAKE_MATCH_1}" LANGUAGES C CXX Swift)

# O aparelho e o simulador têm o mesmo processador e formatos diferentes, cada um com a própria OpenSSL.
if(CMAKE_OSX_SYSROOT MATCHES "simulator")
  set(MD_IOS_TARGET ios-simulator-arm64)
else()
  set(MD_IOS_TARGET ios-arm64)
endif()
set(CMAKE_XCODE_ATTRIBUTE_SUPPORTED_PLATFORMS "${CMAKE_OSX_SYSROOT}")
set(CMAKE_XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2") # iPhone e iPad
include("${MD_ROOT}/cmake/OpenSSL.cmake")
md_build_openssl("${MD_ROOT}/build/terceiros" ${MD_IOS_TARGET} "${CMAKE_OSX_DEPLOYMENT_TARGET}")

set(MD_BUILD_HOST OFF CACHE BOOL "" FORCE)
set(MD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
# O compilador é o do Xcode instalado, e não um fixado: um aviso novo não pode parar a compilação.
set(MD_WARNINGS_AS_ERRORS OFF CACHE BOOL "")
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
add_subdirectory("${MD_ROOT}" nucleo)

# As licenças saem da mesma lista dos pacotes do computador, que conta com o que a raiz definiu.
block(SCOPE_FOR VARIABLES PROPAGATE MD_NOTICE)
  foreach(variable PROJECT_SOURCE_DIR PROJECT_BINARY_DIR PROJECT_HOMEPAGE_URL MD_SYSTEM_LIBRARIES
      libdatachannel_SOURCE_DIR MD_LIBDATACHANNEL_REPOSITORY MD_LIBDATACHANNEL_COMMIT
      opus_SOURCE_DIR MD_OPUS_URL)
    get_directory_property(${variable} DIRECTORY "${MD_ROOT}" DEFINITION ${variable})
  endforeach()
  include("${MD_ROOT}/cmake/Notices.cmake")
  md_notice("Montserrat" https://github.com/JulietaUla/Montserrat
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/montserrat-ofl.txt")
endblock()

# A ponte entre as telas e o núcleo. Em uma biblioteca, os testes usam a mesma do aplicativo.
add_library(multidisplay_native STATIC
  native/audio_devices.mm
  native/avcc.cpp
  native/encoded_frame.cpp
  native/MDDeviceEngine.mm
  native/screen_player.mm)
target_compile_features(multidisplay_native PRIVATE cxx_std_20)
target_include_directories(multidisplay_native PUBLIC native)
# As mesmas proteções do núcleo, que só alcançam o que está dentro da raiz.
get_directory_property(options DIRECTORY "${MD_ROOT}" COMPILE_OPTIONS)
target_compile_options(multidisplay_native PRIVATE ${options})
target_link_libraries(multidisplay_native PRIVATE
  md::device nlohmann_json::nlohmann_json md_warnings
  "-framework AVFAudio" "-framework AVFoundation" "-framework AudioToolbox"
  "-framework CoreFoundation" "-framework CoreMedia" "-framework Foundation")
set_target_properties(multidisplay_native PROPERTIES XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES)

set(MD_IOS_BRIDGE "${CMAKE_CURRENT_SOURCE_DIR}/native/MultiDisplay-Bridging-Header.h")
set(MD_IOS_RESOURCES
  resources/Assets.xcassets
  "${MD_ROOT}/apps/android/app/src/main/res/font/montserrat_bold.otf"
  "${MD_NOTICE}")
set_source_files_properties(${MD_IOS_RESOURCES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

add_executable(MultiDisplay MACOSX_BUNDLE
  app/MultiDisplayApp.swift
  app/core/DeviceController.swift
  app/core/DeviceState.swift
  app/core/IdentityVault.swift
  app/core/Settings.swift
  app/device/CameraGeometry.swift
  app/device/CameraOwner.swift
  app/device/CodeScanner.swift
  app/device/HostDiscovery.swift
  app/device/MediaAbilities.swift
  app/device/WebcamEncoder.swift
  app/ui/Controls.swift
  app/ui/Desk.swift
  app/ui/HomeScreen.swift
  app/ui/Phrases.swift
  app/ui/ScanScreen.swift
  app/ui/ScreenArea.swift
  app/ui/ScreenGeometry.swift
  app/ui/SensorAccess.swift
  app/ui/SessionScreen.swift
  app/ui/SettingsScreen.swift
  app/ui/Texts.swift
  app/ui/Theme.swift
  ${MD_IOS_RESOURCES})
target_link_libraries(MultiDisplay PRIVATE multidisplay_native c++)
set_target_properties(MultiDisplay PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  XCODE_GENERATE_SCHEME ON
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER br.multidisplay.ios
  XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${MD_IOS_BRIDGE}"
  XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
  XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
  XCODE_ATTRIBUTE_DEAD_CODE_STRIPPING YES)

if(MD_IOS_TARGET STREQUAL "ios-simulator-arm64")
  add_subdirectory(tests)
endif()
