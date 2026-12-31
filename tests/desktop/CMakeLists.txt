# Ensaios que exigem uma sessão gráfica. Rodam no KDE ou no GNOME isolado de tools/desktop-test.sh,
# nunca na área de trabalho de quem compila.
find_package(Qt6 REQUIRED COMPONENTS Gui)
pkg_check_modules(TEST_GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)
pkg_check_modules(TEST_PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
include_directories(${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests/support/linux)

# Janela que cobre a saída virtual, pinta um padrão conhecido e relata os toques recebidos.
add_executable(touch_window touch_window.cpp)
target_link_libraries(touch_window PRIVATE Qt6::Gui)

add_executable(desktop_probe desktop_probe.cpp)
target_link_libraries(desktop_probe PRIVATE md::linux PkgConfig::TEST_GST md_warnings)

# Dedos que se perdem sobre a barra de título de uma janela.
add_executable(title_probe title_probe.cpp)
target_link_libraries(title_probe PRIVATE md::linux md_warnings)

# Nitidez de letras miúdas depois de cada mudança na tela.
add_executable(text_probe text_probe.cpp)
target_link_libraries(text_probe PRIVATE md::linux md_warnings)

# Alto-falante, microfone e câmera virtuais usados por programas comuns do sistema.
add_executable(devices_probe devices_probe.cpp)
target_link_libraries(devices_probe PRIVATE md::linux md_warnings)

# Computador completo contra um aparelho simulado, e contra dois ao mesmo tempo.
foreach(probe session_probe several_probe)
    add_executable(${probe} ${probe}.cpp)
    target_link_libraries(${probe} PRIVATE md::linux md::device md_warnings)
endforeach()

# Sessão completa por uma rede simulada: trinta conexões e resistência, e a rede ruim do caso T08.
add_library(simulated_network STATIC ${PROJECT_SOURCE_DIR}/tests/support/simulated_network.cpp)
target_link_libraries(simulated_network PUBLIC md::core PRIVATE md_warnings)
target_link_options(simulated_network INTERFACE LINKER:--wrap=sendto)
foreach(probe endurance_probe network_probe)
    add_executable(${probe} ${probe}.cpp)
    target_link_libraries(${probe} PRIVATE md::linux md::device simulated_network md_warnings)
endforeach()

# Sessão completa em um computador que engasga.
add_executable(stall_probe stall_probe.cpp)
target_link_libraries(stall_probe PRIVATE md::linux md::device md_warnings)

# Cofre, bloqueio de tela, anúncio na rede e diagnóstico.
add_executable(system_probe system_probe.cpp)
target_link_libraries(system_probe PRIVATE md::linux md_warnings)

# Aparelho simulado em processo próprio, usado por agent_e2e.py contra o agente completo.
add_executable(device_sim device_sim.cpp)
target_link_libraries(device_sim PRIVATE md::linux md::device md_warnings)

# A janela de verdade, com o mouse arrastando a tela do aparelho. Usado por agent_e2e.py.
if(TARGET md_ui)
  find_package(Qt6 REQUIRED COMPONENTS Test Network Quick QuickControls2)
  add_executable(desk_probe desk_probe.cpp)
  target_link_libraries(desk_probe PRIVATE md_ui md_uiplugin md::core Qt6::Test md_warnings)
endif()

# O agente completo com um aparelho de verdade ligado só pelo adb. Usado por tools/device-test.sh.
set(agent_dir ${PROJECT_SOURCE_DIR}/host/agent/src)
add_executable(adb_agent
    adb_cable.cpp ${agent_dir}/agent.cpp ${agent_dir}/devices.cpp ${agent_dir}/main.cpp
    ${agent_dir}/storage.cpp ${agent_dir}/posix/process.cpp)
target_include_directories(adb_agent PRIVATE ${PROJECT_SOURCE_DIR}/platform/usb/include)
target_link_libraries(adb_agent PRIVATE
    md::ipc md::host md::linux nlohmann_json::nlohmann_json md_warnings)
