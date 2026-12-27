# The smallest app that uses the library, to check that adding it is this easy
cmake_minimum_required(VERSION 3.20)
project(App LANGUAGES CXX C)

add_subdirectory(../.. folio_sketch)
add_executable(app main.cpp)
target_link_libraries(app PRIVATE folio_sketch)
