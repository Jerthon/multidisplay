# Testes para o simulador. O esquema do aplicativo os reúne, e tools/ios.sh os roda.
set(app "${CMAKE_CURRENT_SOURCE_DIR}/../app")
# Ao lado do aplicativo, onde o Xcode espera achar o que vai testar.
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# `kind` é unit-test ou ui-testing.
function(md_ios_tests name kind)
  add_library(${name} MODULE ${ARGN})
  set_target_properties(${name} PROPERTIES
    BUNDLE TRUE
    BUNDLE_EXTENSION xctest
    XCTEST TRUE
    XCTEST_TESTEE MultiDisplay
    XCODE_PRODUCT_TYPE com.apple.product-type.bundle.${kind}
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER br.multidisplay.ios.${name}
    XCODE_ATTRIBUTE_INFOPLIST_FILE ""
    XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE YES
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks @loader_path/Frameworks")
endfunction()

# As partes sem tela do aplicativo entram no próprio pacote de testes, que assim não precisa abri-lo.
set(contract "${MD_ROOT}/tests/fixtures/device-state.json")
set_source_files_properties("${contract}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
md_ios_tests(MultiDisplayTests unit-test
  unit/CameraGeometryTests.swift
  unit/DeviceStateTests.swift
  unit/HostDiscoveryTests.swift
  unit/InviteTests.swift
  unit/ScreenGeometryTests.swift
  unit/SettingsTests.swift
  ${app}/core/DeviceState.swift
  ${app}/core/Settings.swift
  ${app}/device/CameraGeometry.swift
  ${app}/device/HostDiscovery.swift
  ${app}/ui/ScreenGeometry.swift
  "${contract}")
target_link_libraries(MultiDisplayTests PRIVATE multidisplay_native c++)
set_target_properties(MultiDisplayTests PROPERTIES
  XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${MD_IOS_BRIDGE}")

# Separado porque o CMake usa as opções de uma linguagem só em cada alvo.
md_ios_tests(MultiDisplayNativeTests unit-test unit/AvccTests.mm)
target_compile_features(MultiDisplayNativeTests PRIVATE cxx_std_20)
target_link_libraries(MultiDisplayNativeTests PRIVATE multidisplay_native md::media)

md_ios_tests(MultiDisplayUITests ui-testing ui/ScreensTests.swift)
add_dependencies(MultiDisplayUITests MultiDisplay)
set_target_properties(MultiDisplayUITests PROPERTIES XCODE_ATTRIBUTE_TEST_TARGET_NAME MultiDisplay)
