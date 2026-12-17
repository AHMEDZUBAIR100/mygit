#ifndef MYGIT_COMMAND_PARSER_H
#define MYGIT_COMMAND_PARSER_H

#include <ostream>
#include <string>
#include <vector>

namespace mygit {

class Repository;

struct ParsedCommand {
    std::string name;
    std::vector<std::string> args;
};

/**
 * @brief Tokenizes CLI/REPL input lines and dispatches MyGit commands.
 */
class CommandParser {
public:
    static bool tokenizeLine(const std::string& line,
                             std::vector<std::string>& outTokens,
                             std::string& outError);

    static ParsedCommand parseTokens(const std::vector<std::string>& tokens);

    static void printHelp(std::ostream& os);

    static int executeCommand(Repository& repo,
                              const ParsedCommand& cmd,
                              std::ostream& out,
                              std::ostream& err,
                              bool& outShouldExit);
};

}  // namespace mygit

#endif  // MYGIT_COMMAND_PARSER_H
