cmake_minimum_required(VERSION 3.5)
project(pencildungeon CXX)

add_executable(pencildungeon.app main.cpp ../core/pd_core.cpp)
target_include_directories(pencildungeon.app PRIVATE ../core)
target_link_libraries(pencildungeon.app inkview)
