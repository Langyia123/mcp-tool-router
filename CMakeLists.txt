cmake_minimum_required(VERSION 3.16)

project(MCPToolRouter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_executable(router main.cpp)
target_link_libraries(router PRIVATE Threads::Threads)