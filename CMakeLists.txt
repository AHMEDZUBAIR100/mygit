cmake_minimum_required(VERSION 3.16)
project(mygit LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(mygit_core STATIC
    src/FileManager.cpp
    src/CommitList.cpp
    src/CommandParser.cpp
    src/Repository.cpp
)

target_include_directories(mygit_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(mygit_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(mygit src/main.cpp)
target_link_libraries(mygit PRIVATE mygit_core)
target_compile_options(mygit PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_executable(test_phase1 tests/test_phase1.cpp)
target_link_libraries(test_phase1 PRIVATE mygit_core)
target_compile_options(test_phase1 PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase1Tests COMMAND test_phase1)

add_executable(test_commit_list tests/test_commit_list.cpp)
target_link_libraries(test_commit_list PRIVATE mygit_core)
target_compile_options(test_commit_list PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase2CommitListTests COMMAND test_commit_list)
