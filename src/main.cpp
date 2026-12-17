#include "CommandParser.h"
#include "Repository.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char* argv[]) {
    mygit::Repository repo(std::filesystem::current_path());

    if (argc > 1) {
        std::vector<std::string> tokens;
        tokens.reserve(static_cast<std::size_t>(argc - 1));
        for (int i = 1; i < argc; ++i) {
            tokens.emplace_back(argv[i]);
        }

        const mygit::ParsedCommand cmd = mygit::CommandParser::parseTokens(tokens);
        const bool skipLoad = (cmd.name == "help" || cmd.name == "--help" ||
                               cmd.name == "-h" || cmd.name == "init");
        if (!skipLoad && repo.isInitialized()) {
            std::string loadErr;
            if (!repo.load(loadErr)) {
                std::cerr << "Error loading repository: " << loadErr << "\n";
                return 1;
            }
        }

        bool shouldExit = false;
        return mygit::CommandParser::executeCommand(repo, cmd, std::cout, std::cerr, shouldExit);
    }

    if (repo.isInitialized()) {
        std::string loadErr;
        if (!repo.load(loadErr)) {
            std::cerr << "Error loading repository: " << loadErr << "\n";
        }
    }

    std::cout << "MyGit Interactive Shell (type 'help' for commands, 'exit' to quit)\n";

    std::string line;
    while (true) {
        const std::string branch = repo.getCurrentBranchDisplay();
        if (branch.empty()) {
            std::cout << "mygit> " << std::flush;
        } else {
            std::cout << "mygit (" << branch << ")> " << std::flush;
        }

        if (!std::getline(std::cin, line)) {
            std::cout << "\n";
            break;
        }

        std::vector<std::string> tokens;
        std::string parseError;
        if (!mygit::CommandParser::tokenizeLine(line, tokens, parseError)) {
            std::cerr << "Parse error: " << parseError << "\n";
            continue;
        }
        if (tokens.empty()) {
            continue;
        }

        const mygit::ParsedCommand cmd = mygit::CommandParser::parseTokens(tokens);
        bool shouldExit = false;
        mygit::CommandParser::executeCommand(repo, cmd, std::cout, std::cerr, shouldExit);
        if (shouldExit) {
            break;
        }
    }

    return 0;
}
