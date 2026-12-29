cmake_minimum_required(VERSION 3.28)
project(fluid_simulation)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(simulation_core
        src/core/simulation.cpp
        src/core/simulation.h
)
target_include_directories(simulation_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/core")
target_compile_options(simulation_core PRIVATE -Wall -Wextra -Wpedantic)

find_package(Threads REQUIRED)
add_executable(fluid_simulation
        src/main.cpp
        src/web/web_app.cpp
        src/web/http.cpp
)
target_include_directories(fluid_simulation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/web")
target_link_libraries(fluid_simulation PRIVATE simulation_core Threads::Threads)
target_compile_options(fluid_simulation PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(fluid_simulation PRIVATE PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
