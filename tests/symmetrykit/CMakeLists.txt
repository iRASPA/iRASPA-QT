add_executable(tst_symmetrykit
  main.cpp
  qfuzzycompare.cpp
  tst_cell.cpp
  tst_cifparser.cpp
  tst_port_cifspacegroup.cpp
  tst_raspa3_cifsymmetry.cpp
  tst_raspa3_generatedspacegroups.cpp
  tst_raspa3_nigglireduction.cpp
  tst_raspa3_spacegroupdatabase.cpp
  tst_raspa3_symmetryfixes.cpp
  tst_raspa3regressions.cpp
  tst_parsers.cpp
  tst_symmetrykitfindconventionalcell.cpp
  tst_symmetrykitfindpointgroup.cpp
  tst_symmetrykitfindpointgroupnopartialoccupancies.cpp
  tst_symmetrykitfindspacegroup.cpp
  tst_symmetrykitfindspacegroupnopartialoccupancies.cpp
  tst_symmetrykitsmallestprimitivecell.cpp
  tst_symmetrykitsmallestprimitivecellnopartialoccupancies.cpp
  tst_symmetrykittransformationmatrix.cpp
)

target_link_libraries(tst_symmetrykit PRIVATE
  iRASPA::compile_options
  iRASPA::symmetrykit
  Qt${QT_VERSION_MAJOR}::Test
  Qt${QT_VERSION_MAJOR}::Widgets
)

# The test cases open the reference structures through paths that are relative
# to the working directory.
add_test(NAME symmetrykit
  COMMAND tst_symmetrykit
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)
