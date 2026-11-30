cmake_minimum_required(VERSION 3.20)
project(NativeERPDocs NONE)
enable_testing()
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
add_test(NAME G1_purge COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" -P "${CMAKE_CURRENT_SOURCE_DIR}/purge.cmake")
if(BIND_CLAIMS)
 add_test(NAME G2_bind COMMAND "${TEST_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/claims.py"
  "${root}" "${CMAKE_CTEST_COMMAND}" "${PRODUCT_BUILD}" "${CMAKE_BINARY_DIR}")
endif()
