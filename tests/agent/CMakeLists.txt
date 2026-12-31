# A lista de aparelhos, sem o agente inteiro, que precisa de uma área de trabalho.
md_add_test(agent_tests
  SOURCES devices_test.cpp ${PROJECT_SOURCE_DIR}/host/agent/src/devices.cpp
  LIBS md::host md::usb)
target_include_directories(agent_tests PRIVATE ${PROJECT_SOURCE_DIR}/host/agent/src)
