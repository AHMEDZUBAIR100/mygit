#include "CommandParser.h"

#include "Repository.h"

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <limits>

namespace mygit {

namespace {

bool parsePositiveCommitId(const std::string& text, int& outId) {
    if (text.empty() || text[0] == ' ' || text[0] == '\t') {
        return false;
    }
    errno = 0;
    char* endPtr = nullptr;
    const long parsed = std::strtol(text.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == text.c_str() || *endPtr != '\0') {
        return false;
    }
    if (parsed <= 0 || parsed > std::numeric_limits<int>::max()) {
        return false;
    }
    outId = static_cast<int>(parsed);
    return true;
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

    if (cmd.name == "add") {
        if (cmd.args.size() != 1) {
            err << "Error: Usage: mygit add <path>\n";
            return 1;
        }
        std::string message;
        if (!repo.addFile(cmd.args[0], message)) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    if (cmd.name == "unstage") {
        if (cmd.args.size() != 1) {
            err << "Error: Usage: mygit unstage <path>\n";
            return 1;
        }
        std::string message;
        if (!repo.unstageFile(cmd.args[0], message)) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    if (cmd.name == "status") {
        if (!cmd.args.empty()) {
            err << "Error: 'status' does not accept arguments. Usage: mygit status\n";
            return 1;
        }
        std::string report;
        std::string error;
        if (!repo.getStatus(report, error)) {
            err << "Error: " << error << "\n";
            return 1;
        }
        out << report;
        return 0;
    }

    if (cmd.name == "commit") {
        std::string message;
        if (cmd.args.size() == 1) {
            message = cmd.args[0];
        } else if (cmd.args.size() == 2 && cmd.args[0] == "-m") {
            message = cmd.args[1];
        } else {
            err << "Error: Usage: mygit commit \"<message>\" (or mygit commit -m \"<message>\")\n";
            return 1;
        }
        int commitId = -1;
        std::string resultMsg;
        if (!repo.createCommit(message, commitId, resultMsg)) {
            err << "Error: " << resultMsg << "\n";
            return 1;
        }
        out << resultMsg << "\n";
        return 0;
    }

    if (cmd.name == "log") {
        LogMode mode = LogMode::FIRST_PARENT;
        if (cmd.args.size() == 1) {
            if (cmd.args[0] == "--dfs") {
                mode = LogMode::DFS;
            } else if (cmd.args[0] == "--bfs") {
                mode = LogMode::BFS;
            } else if (cmd.args[0] == "--all") {
                mode = LogMode::ALL;
            } else {
                err << "Error: Unknown log option '" << cmd.args[0]
                    << "'. Usage: mygit log [--dfs|--bfs|--all]\n";
                return 1;
            }
        } else if (!cmd.args.empty()) {
            err << "Error: Usage: mygit log [--dfs|--bfs|--all]\n";
            return 1;
        }
        std::string logOutput;
        std::string error;
        if (!repo.getLog(logOutput, error, mode)) {
            err << "Error: " << error << "\n";
            return 1;
        }
        out << logOutput;
        return 0;
    }

    if (cmd.name == "show") {
        if (cmd.args.size() != 1) {
            err << "Error: Usage: mygit show <commit-id>\n";
            return 1;
        }
        int commitId = -1;
        if (!parsePositiveCommitId(cmd.args[0], commitId)) {
            err << "Error: Invalid commit ID '" << cmd.args[0] << "'.\n";
            return 1;
        }
        std::string details;
        std::string error;
        if (!repo.showCommit(commitId, details, error)) {
            err << "Error: " << error << "\n";
            return 1;
        }
        out << details;
        return 0;
    }

    if (cmd.name == "restore") {
        bool force = false;
        std::string idArg;
        if (cmd.args.size() == 1) {
            idArg = cmd.args[0];
        } else if (cmd.args.size() == 2 && cmd.args[1] == "--force") {
            idArg = cmd.args[0];
            force = true;
        } else if (cmd.args.size() == 2 && cmd.args[0] == "--force") {
            idArg = cmd.args[1];
            force = true;
        } else {
            err << "Error: Usage: mygit restore <commit-id> [--force]\n";
            return 1;
        }

        int commitId = -1;
        if (!parsePositiveCommitId(idArg, commitId)) {
            err << "Error: Invalid commit ID '" << idArg << "'.\n";
            return 1;
        }

        std::string message;
        if (!repo.restoreCommit(commitId, force, message)) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    if (cmd.name == "undo") {
        if (!cmd.args.empty()) {
            err << "Error: 'undo' does not accept arguments. Usage: mygit undo\n";
            return 1;
        }
        std::string message;
        if (!repo.undoLastOperation(message)) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    if (cmd.name == "tree") {
        if (cmd.args.empty()) {
            std::string rendered;
            std::string error;
            if (!repo.renderFileTree(rendered, error)) {
                err << "Error: " << error << "\n";
                return 1;
            }
            out << rendered;
            return 0;
        }
        if (cmd.args.size() == 2 && cmd.args[0] == "--find") {
            std::string result;
            std::string error;
            if (!repo.findInFileTree(cmd.args[1], result, error)) {
                err << "Error: " << error << "\n";
                return 1;
            }
            out << result;
            return 0;
        }
        err << "Error: Usage: mygit tree [--find <name>]\n";
        return 1;
    }

    if (cmd.name == "branch") {
        if (cmd.args.empty()) {
            std::string listOut;
            std::string error;
            if (!repo.listBranches(listOut, error)) {
                err << "Error: " << error << "\n";
                return 1;
            }
            out << listOut;
            return 0;
        }
        if (cmd.args.size() == 1) {
            std::string message;
            if (!repo.createBranch(cmd.args[0], message)) {
                err << "Error: " << message << "\n";
                return 1;
            }
            out << message << "\n";
            return 0;
        }
        err << "Error: Usage: mygit branch [name]\n";
        return 1;
    }

    if (cmd.name == "checkout") {
        if (cmd.args.size() != 1) {
            err << "Error: Usage: mygit checkout <branch>\n";
            return 1;
        }
        std::string message;
        if (!repo.checkoutBranch(cmd.args[0], message)) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    if (cmd.name == "diff") {
        if (cmd.args.size() != 2) {
            err << "Error: Usage: mygit diff <id1> <id2>\n";
            return 1;
        }
        int id1 = -1;
        int id2 = -1;
        if (!parsePositiveCommitId(cmd.args[0], id1)) {
            err << "Error: Invalid commit ID '" << cmd.args[0] << "'.\n";
            return 1;
        }
        if (!parsePositiveCommitId(cmd.args[1], id2)) {
            err << "Error: Invalid commit ID '" << cmd.args[1] << "'.\n";
            return 1;
        }
        std::string diffOut;
        std::string error;
        if (!repo.diffCommits(id1, id2, diffOut, error)) {
            err << "Error: " << error << "\n";
            return 1;
        }
        out << diffOut;
        return 0;
    }

    if (cmd.name == "merge") {
        if (cmd.args.size() != 1) {
            err << "Error: Usage: mygit merge <branch|--continue|--abort>\n";
            return 1;
        }
        std::string message;
        bool ok = false;
        if (cmd.args[0] == "--continue") {
            ok = repo.mergeContinue(message);
        } else if (cmd.args[0] == "--abort") {
            ok = repo.mergeAbort(message);
        } else {
            ok = repo.mergeBranch(cmd.args[0], message);
        }
        if (!ok) {
            err << "Error: " << message << "\n";
            return 1;
        }
        out << message << "\n";
        return 0;
    }

    err << "Unknown command '" << cmd.name << "'. Run 'help' for usage.\n";
    return 1;
}

}  // namespace mygit
