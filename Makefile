CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -Wpedantic -Iinclude
DEPFLAGS := -MMD -MP
ASAN_FLAGS := -fsanitize=address,undefined -g -O1 -fno-omit-frame-pointer

LIB_SRCS := src/FileManager.cpp src/CommitList.cpp src/StagingArea.cpp \
            src/BranchManager.cpp src/CommitGraph.cpp src/UndoStack.cpp \
            src/FileTree.cpp src/DiffEngine.cpp src/MergeEngine.cpp \
            src/CommandParser.cpp src/Repository.cpp
MAIN_SRC := src/main.cpp
TARGET := mygit

LIB_OBJS := $(patsubst src/%.cpp,build/obj/%.o,$(LIB_SRCS))
MAIN_OBJ := build/obj/main.o
LIB_ASAN_OBJS := $(patsubst src/%.cpp,build/obj_asan/%.o,$(LIB_SRCS))

TEST_NAMES := test_phase1 test_commit_list test_repository \
              test_dsa_structures test_branching test_diff_merge test_hardening
TEST_BINS := $(addprefix build/,$(TEST_NAMES))
ASAN_BINS := $(addprefix build/,$(addsuffix _asan,$(TEST_NAMES)))

DEPS := $(LIB_OBJS:.o=.d) $(MAIN_OBJ:.o=.d) $(LIB_ASAN_OBJS:.o=.d)

.PHONY: all test asan clean

all: $(TARGET)

build/obj/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

build/obj_asan/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(ASAN_FLAGS) $(DEPFLAGS) -c $< -o $@

$(TARGET): $(LIB_OBJS) $(MAIN_OBJ)
	$(CXX) $(CXXFLAGS) $(LIB_OBJS) $(MAIN_OBJ) -o $(TARGET)

build/%: tests/%.cpp $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $< $(LIB_OBJS) -o $@

build/%_asan: tests/%.cpp $(LIB_ASAN_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(ASAN_FLAGS) $< $(LIB_ASAN_OBJS) -o $@

test: $(TEST_BINS)
	@for t in $(TEST_BINS); do echo "Running $$t..."; ./$$t || exit 1; done

asan: $(ASAN_BINS)
	@for t in $(ASAN_BINS); do echo "Running $$t..."; ./$$t || exit 1; done

clean:
	rm -rf build $(TARGET)

-include $(DEPS)
