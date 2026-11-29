add_executable(tst_mathkit
  main.cpp
  tst_hnf.cpp
  tst_smf.cpp
  tst_mathkitfixes.cpp
  # the marching-cubes implementation is compiled into the application, not into a kit library
  ${CMAKE_SOURCE_DIR}/iraspa/simulationkit/marchingcubes.cpp
)

target_include_directories(tst_mathkit PRIVATE
  ${CMAKE_SOURCE_DIR}/iraspa/simulationkit
)

target_link_libraries(tst_mathkit PRIVATE
  iRASPA::compile_options
  iRASPA::mathkit
  Qt${QT_VERSION_MAJOR}::Test
  Qt${QT_VERSION_MAJOR}::Widgets
)

add_test(NAME mathkit COMMAND tst_mathkit)
