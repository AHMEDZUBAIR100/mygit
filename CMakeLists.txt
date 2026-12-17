cmake_minimum_required(VERSION 3.16)
project(mygit LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(mygit_core STATIC
    src/FileManager.cpp
    src/CommitList.cpp
    src/StagingArea.cpp
    src/BranchManager.cpp
    src/CommitGraph.cpp
    src/UndoStack.cpp
    src/FileTree.cpp
    src/DiffEngine.cpp
    src/MergeEngine.cpp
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

add_executable(test_repository tests/test_repository.cpp)
target_link_libraries(test_repository PRIVATE mygit_core)
target_compile_options(test_repository PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase3And4RepositoryTests COMMAND test_repository)

add_executable(test_dsa_structures tests/test_dsa_structures.cpp)
target_link_libraries(test_dsa_structures PRIVATE mygit_core)
target_compile_options(test_dsa_structures PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase5DsaStructuresTests COMMAND test_dsa_structures)

add_executable(test_branching tests/test_branching.cpp)
target_link_libraries(test_branching PRIVATE mygit_core)
target_compile_options(test_branching PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase6BranchingTests COMMAND test_branching)

add_executable(test_diff_merge tests/test_diff_merge.cpp)
target_link_libraries(test_diff_merge PRIVATE mygit_core)
target_compile_options(test_diff_merge PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase7DiffMergeTests COMMAND test_diff_merge)

add_executable(test_hardening tests/test_hardening.cpp)
target_link_libraries(test_hardening PRIVATE mygit_core)
target_compile_options(test_hardening PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME Phase8HardeningTests COMMAND test_hardening)
