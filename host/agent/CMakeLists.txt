# Agente da pessoa e canal local usado pelas interfaces. O que muda de um sistema para outro fica em uma
# pasta própria.
if(MD_SYSTEM STREQUAL "windows")
  set(MD_AGENT_SYSTEM windows)
else()
  set(MD_AGENT_SYSTEM posix)
endif()

add_library(md_ipc STATIC src/ipc_frame.cpp src/${MD_AGENT_SYSTEM}/ipc.cpp)
add_library(md::ipc ALIAS md_ipc)
target_include_directories(md_ipc PUBLIC include)
target_link_libraries(md_ipc PUBLIC md::core PRIVATE md_warnings)
if(TARGET md::windows_base)
  target_link_libraries(md_ipc PRIVATE md::windows_base)
endif()

add_executable(multidisplay-agent src/agent.cpp src/devices.cpp src/main.cpp src/storage.cpp
  src/${MD_AGENT_SYSTEM}/process.cpp)
target_compile_definitions(multidisplay-agent PRIVATE MD_VERSION="${PROJECT_VERSION}")
target_link_libraries(multidisplay-agent PRIVATE
  md::ipc md::host md::system md::usb nlohmann_json::nlohmann_json md_standalone md_warnings)
if(TARGET md::windows_base)
  target_link_libraries(multidisplay-agent PRIVATE md::windows_base)
endif()
# No Windows, um programa comum abriria uma janela de terminal ao começar com a conta.
set_target_properties(multidisplay-agent PROPERTIES WIN32_EXECUTABLE ON)
md_describe(multidisplay-agent "MultiDisplay: agente da sessão")

add_executable(multidisplayctl ../ctl/main.cpp)
target_link_libraries(multidisplayctl PRIVATE
  md::ipc nlohmann_json::nlohmann_json md_standalone md_warnings)
md_describe(multidisplayctl "MultiDisplay: linha de comando")
