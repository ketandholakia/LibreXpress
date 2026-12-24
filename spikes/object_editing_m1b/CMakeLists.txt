cmake_minimum_required(VERSION 3.21)
project(object_editing_m1b LANGUAGES CXX)
# Isolated read-only lexer investigation, never included in production.
set(PDFFIX_BUILD_APP OFF CACHE BOOL "" FORCE)
set(PDFFIX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}/project-core")
add_executable(object_editing_m1b_lexer lexer.cpp)
target_compile_features(object_editing_m1b_lexer PRIVATE cxx_std_17)
target_link_libraries(object_editing_m1b_lexer PRIVATE pdffix_core)
