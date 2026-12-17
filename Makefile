CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -Wpedantic -Iinclude
ASAN_FLAGS := -fsanitize=address,undefined -g -O1 -fno-omit-frame-pointer

LIB_SRCS := src/FileManager.cpp src/CommitList.cpp src/CommandParser.cpp src/Repository.cpp
MAIN_SRC := src/main.cpp
TARGET := mygit

TEST_SRCS := tests/test_phase1.cpp tests/test_commit_list.cpp

.PHONY: all test asan clean

all: $(TARGET)

$(TARGET): $(LIB_SRCS) $(MAIN_SRC)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) $(MAIN_SRC) -o $(TARGET)

test:
	mkdir -p build
	$(CXX) $(CXXFLAGS) tests/test_phase1.cpp $(LIB_SRCS) -o build/test_phase1
	./build/test_phase1
	$(CXX) $(CXXFLAGS) tests/test_commit_list.cpp $(LIB_SRCS) -o build/test_commit_list
	./build/test_commit_list

asan:
	mkdir -p build
	$(CXX) $(CXXFLAGS) $(ASAN_FLAGS) tests/test_phase1.cpp $(LIB_SRCS) -o build/test_phase1_asan
	./build/test_phase1_asan
	$(CXX) $(CXXFLAGS) $(ASAN_FLAGS) tests/test_commit_list.cpp $(LIB_SRCS) -o build/test_commit_list_asan
	./build/test_commit_list_asan

clean:
	rm -rf build $(TARGET)
