#include "CommandParser.h"

#include "Repository.h"

#include <cctype>

namespace mygit {

namespace {

bool isPlannedCommand(const std::string& name) {
    static const char* const kPlanned[] = {
        "add", "unstage", "status", "commit", "log", "show",
        "restore", "branch", "checkout", "diff", "merge", "undo", "tree"
    };
    for (const char* cmd : kPlanned) {
        if (name == cmd) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool CommandParser::tokenizeLine(const std::string& line,
                                 std::vector<std::string>& outTokens,
                                 std::string& outError) {
    outTokens.clear();
    outError.clear();

    std::string current;
    bool inToken = false;
    bool inSingleQuote = false;
    bool inDoubleQuote = false;

    for (std::size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];

        if (inSingleQuote) {
            if (ch == '\'') {
                inSingleQuote = false;
            } else {
                current += ch;
            }
            continue;
        }

        if (inDoubleQuote) {
            if (ch == '\\') {
                if (i + 1 >= line.size()) {
                    outError = "Unterminated escape sequence inside double quotes.";
                    outTokens.clear();
                    return false;
                }
                const char next = line[i + 1];
                if (next == '"' || next == '\\') {
                    current += next;
                    ++i;
                } else {
                    current += ch;
                }
            } else if (ch == '"') {
                inDoubleQuote = false;
            } else {
                current += ch;
            }
            continue;
        }

        if (std::isspace(static_cast<unsigned char>(ch))) {
            if (inToken) {
                outTokens.push_back(current);
                current.clear();
                inToken = false;
            }
            continue;
        }

        inToken = true;
        if (ch == '\'') {
            inSingleQuote = true;
        } else if (ch == '"') {
            inDoubleQuote = true;
        } else if (ch == '\\') {
            if (i + 1 >= line.size()) {
                outError = "Trailing backslash at end of command line.";
                outTokens.clear();
                return false;
            }
            current += line[++i];
        } else {
            current += ch;
        }
    }

    if (inSingleQuote || inDoubleQuote) {
        outError = "Unterminated quoted string in command line.";
        outTokens.clear();
        return false;
    }

    if (inToken) {
        outTokens.push_back(current);
    }
    return true;
}

ParsedCommand CommandParser::parseTokens(const std::vector<std::string>& tokens) {
    ParsedCommand cmd;
    if (tokens.empty()) {
        return cmd;
    }
    cmd.name = tokens[0];
    cmd.args.assign(tokens.begin() + 1, tokens.end());
    return cmd;
}

void CommandParser::printHelp(std::ostream& os) {
    os << "MyGit - Educational Local Version Control System (C++17)\n"
       << "\nUsage:\n"
       << "  mygit <command> [args...]    Run a single command\n"
       << "  mygit                        Start interactive REPL\n"
       << "\nCommands:\n"
       << "  init                         Initialize a new .mygit repository\n"
       << "  add <path>                   Stage a file for the next commit\n"
       << "  unstage <path>               Remove a file from the staging area\n"
       << "  status                       Show staged, modified, and untracked files\n"
       << "  commit \"<message>\"           Create a commit from staged files\n"
       << "  log [--dfs|--bfs|--all]      Show commit history\n"
       << "  show <id>                    Inspect commit metadata and snapshot files\n"
       << "  restore <id> [--force]       Restore a commit snapshot to working dir\n"
       << "  branch [name]                List branches or create a new branch\n"
       << "  checkout <branch>            Switch active branch and working tree\n"
       << "  diff <id1> <id2>             Compare two commit snapshots\n"
       << "  merge <branch|--continue|--abort>\n"
       << "                               Merge another branch into current branch\n"
       << "  undo                         Undo the last supported local operation\n"
       << "  tree [--find <name>]         Display or search the working file tree\n"
       << "  help                         Show this help message\n"
       << "  exit                         Exit interactive mode\n";
}

int CommandParser::executeCommand(Repository& repo,
                                  const ParsedCommand& cmd,
                                  std::ostream& out,
                                  std::ostream& err,
                                  bool& outShouldExit) {
    outShouldExit = false;

    if (cmd.name.empty()) {
        return 0;
    }

    if (cmd.name == "help" || cmd.name == "--help" || cmd.name == "-h") {
        printHelp(out);
        return 0;
    }

    if (cmd.name == "exit" || cmd.name == "quit") {
        if (!cmd.args.empty()) {
            err << "Error: '" << cmd.name << "' does not accept arguments.\n";
            return 1;
        }
        outShouldExit = true;
        out << "Exiting MyGit.\n";
        return 0;
    }

    if (cmd.name == "init") {
        if (!cmd.args.empty()) {
            err << "Error: 'init' does not accept arguments. Usage: mygit init\n";
            return 1;
        }
        std::string message;
        if (!repo.init(message)) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    if (isPlannedCommand(cmd.name)) {
        err << "Command '" << cmd.name
            << "' is planned for an upcoming phase and is not implemented yet.\n";
        return 1;
    }

    err << "Unknown command '" << cmd.name << "'. Run 'help' for usage.\n";
    return 1;
}

}  // namespace mygit
