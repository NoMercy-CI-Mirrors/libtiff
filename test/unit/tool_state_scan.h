/*
 * The reading of a tool's sources by the tests which check that a fixture
 * resets every file-scope variable of the tool.
 */
#ifndef TIFF_TEST_TOOL_STATE_SCAN_H
#define TIFF_TEST_TOOL_STATE_SCAN_H

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace toolstate
{

/* The value of a variable as it can be held and compared: a copy of it, or a
 * std::array of the values of the elements of an array, which may itself be
 * multidimensional. */
template <class T> constexpr T valueOf(const T &value) noexcept
{
    return value;
}

template <class T, size_t N>
constexpr auto valueOf(const T (&value)[N]) noexcept
{
    std::array<decltype(valueOf(value[0])), N> copy{};
    for (size_t i = 0; i < N; i++)
    {
        copy[i] = valueOf(value[i]);
    }
    return copy;
}

/* Give a variable, which may be an array, the value @p value. */
template <class T, class U> void restore(T &variable, const U &value)
{
    variable = value;
}

template <class T, class U, size_t N>
void restore(T (&variable)[N], const std::array<U, N> &value)
{
    for (size_t i = 0; i < N; i++)
    {
        restore(variable[i], value[i]);
    }
}

/* The name which ends the declarator @p left, without any initialiser:
 * what comes after the type, the '*'s and, for an array, before the
 * dimensions. */
inline std::string declaratorName(std::string left)
{
    left = left.substr(0, left.find('='));
    /* The dimensions of an array, with any size, follow the name. */
    while (!left.empty() && (left.back() == ' ' || left.back() == ']'))
    {
        const size_t open =
            left.back() == ']' ? left.rfind('[') : left.size() - 1;
        left.erase(open == std::string::npos ? 0 : open);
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

/* The parts of @p text between the commas which are not inside brackets,
 * braces or parentheses. */
inline std::vector<std::string> declarators(const std::string &text)
{
    std::vector<std::string> parts(1);
    int depth = 0;
    for (const char c : text)
    {
        depth += c == '(' || c == '[' || c == '{'   ? 1
                 : c == ')' || c == ']' || c == '}' ? -1
                                                    : 0;
        if (c == ',' && depth == 0)
        {
            parts.emplace_back();
        }
        else
        {
            parts.back() += c;
        }
    }
    return parts;
}

/* The names of the variables which a line of a module defines.  This reads
 * the layout clang-format gives the tool: a definition at the start of a
 * line, or an indented "static" one, on a single line (moduleVariables() joins
 * an unindented definition which is split after its '=').  It does not see a
 * definition which spans lines otherwise or one made by a macro, and it passes
 * over a const object. */
inline std::vector<std::string> definedVariables(const std::string &line)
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
    const std::string declaration = text.substr(0, semicolon);
    std::string left = declaration.substr(0, declaration.find('='));
    for (const char *skip :
         {"typedef ", "extern ", "return ", "goto ", "const struct"})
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
        (star == std::string::npos || left.compare(star + 1, 6, "const ") == 0))
    {
        return {};
    }
    if (left.find('(') != std::string::npos ||
        left.find(' ') == std::string::npos)
    {
        return {};
    }
    std::vector<std::string> names;
    for (const std::string &part : declarators(declaration))
    {
        const std::string name = declaratorName(part);
        if (!name.empty())
        {
            names.push_back(name);
        }
    }
    return names;
}

/* The last of definedVariables(), or "" when the line defines none. */
inline std::string definedVariable(const std::string &line)
{
    const std::vector<std::string> names = definedVariables(line);
    return names.empty() ? std::string() : names.back();
}

/* The variables which the modules of the tool in @p dir define: those of
 * every C file there but main.c.  Finding no module, or failing to read
 * one, fails the test. */
inline std::set<std::string> moduleVariables(const std::string &dir)
{
    std::set<std::string> found;
    size_t modules = 0;
    for (const auto &entry : std::filesystem::directory_iterator(dir))
    {
        const std::filesystem::path &path = entry.path();
        if (path.extension() != ".c" || path.filename() == "main.c")
        {
            continue;
        }
        modules++;
        std::ifstream source(path);
        EXPECT_TRUE(source) << path;
        std::string line;
        while (std::getline(source, line))
        {
            /* A checkout on Windows may end its lines with CR LF. */
            const auto withoutReturn = [](std::string &text)
            {
                if (!text.empty() && text.back() == '\r')
                {
                    text.pop_back();
                }
            };
            withoutReturn(line);
            std::string next;
            /* A definition starts with a letter; a comment line does not. */
            while (!line.empty() &&
                   std::isalpha(static_cast<unsigned char>(line.front())) &&
                   line.back() == '=' && std::getline(source, next))
            {
                withoutReturn(next);
                line += ' ' + next;
            }
            for (const std::string &name : definedVariables(line))
            {
                found.insert(name);
            }
        }
    }
    EXPECT_GT(modules, 0U) << dir;
    return found;
}

/* The variables which the header @p header declares "extern".  A
 * declaration whose name cannot be read fails the test. */
inline std::set<std::string> declaredVariables(const std::string &header)
{
    std::ifstream source(header);
    EXPECT_TRUE(source) << header;
    std::set<std::string> declared;
    std::string line;
    while (std::getline(source, line))
    {
        const size_t at = line.find("extern ");
        if (at == std::string::npos || line.find(';') == std::string::npos)
        {
            continue;
        }
        const std::vector<std::string> names =
            definedVariables(line.substr(at + std::string("extern ").size()));
        EXPECT_FALSE(names.empty()) << line;
        declared.insert(names.begin(), names.end());
    }
    return declared;
}

} // namespace toolstate

#define TOOLSTATE_MEMBER(name, value)                                          \
    decltype(toolstate::valueOf(name)) member_##name = toolstate::valueOf(name);
#define TOOLSTATE_NAME(name, value) #name,
#define TOOLSTATE_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);

/*
 * The variables of a tool and their reset.  @p STATE is the tool's list of
 * X(name, start-up value), @p sourceDir the directory of its sources and
 * @p header its header there.  Any further arguments are the names, as
 * strings, of variables which the modules define and the list leaves out.
 *
 * Defines listedVariables(), the names in the list, and three tests of
 * @p suite: that the values listed are those at the start of the program,
 * and that every variable which the modules define, and every one which the
 * header declares, is listed, so that none carries over from one test to the
 * next.  Use it in an unnamed namespace of the file.
 */
#define TOOLSTATE_TESTS(suite, STATE, sourceDir, header, ...)                  \
    /* Each variable as it was when the program started:                       \
     * constant-initialised variables have their values before any dynamic     \
     * initialisation. */                                                      \
    struct Snapshot                                                            \
    {                                                                          \
        STATE(TOOLSTATE_MEMBER)                                                \
    };                                                                         \
    const Snapshot kAtStart;                                                   \
                                                                               \
    std::set<std::string> listedVariables()                                    \
    {                                                                          \
        return {STATE(TOOLSTATE_NAME)};                                        \
    }                                                                          \
                                                                               \
    TEST(suite, ListedValuesAreTheStartUpValues){STATE(TOOLSTATE_CHECK)}       \
                                                                               \
    TEST(suite, EveryVariableOfTheModulesIsReset)                              \
    {                                                                          \
        const std::string dir = sourceDir;                                     \
        if (!std::ifstream(dir + "/" header))                                  \
        {                                                                      \
            GTEST_SKIP() << "the sources are not at " << dir;                  \
        }                                                                      \
        std::set<std::string> expected = listedVariables();                    \
        const std::set<std::string> unlisted = {__VA_ARGS__};                  \
        expected.insert(unlisted.begin(), unlisted.end());                     \
        EXPECT_EQ(toolstate::moduleVariables(dir), expected);                  \
    }                                                                          \
                                                                               \
    TEST(suite, EveryDeclaredVariableIsReset)                                  \
    {                                                                          \
        const std::string dir = sourceDir;                                     \
        if (!std::ifstream(dir + "/" header))                                  \
        {                                                                      \
            GTEST_SKIP() << "the sources are not at " << dir;                  \
        }                                                                      \
        EXPECT_EQ(toolstate::declaredVariables(dir + "/" header),              \
                  listedVariables());                                          \
    }                                                                          \
    static_assert(true, "a semicolon follows the macro")

#endif /* TIFF_TEST_TOOL_STATE_SCAN_H */
