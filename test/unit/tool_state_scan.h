/*
 * The reading of a tool's sources by the tests which check that a fixture
 * resets every file-scope variable of the tool.
 */
#ifndef TIFF_TEST_TOOL_STATE_SCAN_H
#define TIFF_TEST_TOOL_STATE_SCAN_H

#include <algorithm>
#include <cctype>
#include <string>

namespace toolstate
{

/* The name of the variable which a line of a module defines, or "".  This
 * reads the layout clang-format gives the tool: a definition at the start of
 * a line, or an indented "static" one, on a single line.  It does not see a
 * definition which spans lines or one made by a macro, and it passes over a
 * const object. */
inline std::string definedVariable(const std::string &line)
{
    const size_t first = line.find_first_not_of(' ');
    if (first == std::string::npos)
    {
        return {};
    }
    const std::string text = line.substr(first);
    if (first != 0 && text.compare(0, 7, "static ") != 0)
    {
        return {};
    }
    const size_t semicolon = text.find(';');
    if (semicolon == std::string::npos ||
        !std::isalpha(static_cast<unsigned char>(text[0])))
    {
        return {};
    }
    std::string left = text.substr(0, std::min(semicolon, text.find('=')));
    for (const char *skip : {"typedef ", "extern ", "return ", "goto ",
                             "const struct"})
    {
        if (left.compare(0, std::string(skip).size(), skip) == 0)
        {
            return {};
        }
    }
    /* "static const char *p" defines a variable; without a '*', or with
     * "*const", what a "static const" line defines cannot change. */
    const size_t star = left.rfind('*');
    if (left.compare(0, 13, "static const ") == 0 &&
        (star == std::string::npos ||
         left.compare(star + 1, 6, "const ") == 0))
    {
        return {};
    }
    if (left.find('(') != std::string::npos ||
        left.find(' ') == std::string::npos)
    {
        return {};
    }
    while (!left.empty() &&
           (left.back() == ' ' || left.back() == ']' || left.back() == '['))
    {
        left.pop_back();
    }
    size_t begin = left.size();
    while (begin > 0 &&
           (std::isalnum(static_cast<unsigned char>(left[begin - 1])) ||
            left[begin - 1] == '_'))
    {
        begin--;
    }
    return left.substr(begin);
}

} // namespace toolstate

#endif /* TIFF_TEST_TOOL_STATE_SCAN_H */
