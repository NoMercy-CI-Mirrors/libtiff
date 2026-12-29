/*
 * The reading of PostScript text for the tests of the tools which write it
 * (fax2ps and tiff2ps).  Header-only; it uses neither the tools nor libtiff.
 *
 * It is not a PostScript interpreter.  It reads the DSC comments and the
 * pages they mark, the tokens of a program and the numbers which they are, the
 * numbers of a line, the numbers before an operator, and the data of the
 * ASCIIHexDecode and ASCII85Decode filters, which are decoded as the
 * PostScript Language Reference defines them.  Lines may end with LF, CR LF or
 * CR, as a tool which writes its file in text mode gives them.
 *
 * A line of ASCII85 data may begin "%%", and tiff2ps does nothing to prevent
 * it, so over output which holds such data comments() and commentValues() may
 * list a line of data as a comment, and pages() may be misled by one.  Give
 * them withoutAscii85Data(text) instead of the output.
 */
#ifndef TIFF_TEST_TOOL_POSTSCRIPT_H
#define TIFF_TEST_TOOL_POSTSCRIPT_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pstool
{

/* One DSC comment, "%%name: value".  The value is empty for a comment
 * without one, and has no blanks at either end. */
struct Comment
{
    std::string name;
    std::string value;
};

/* One page: the value of its "%%Page:" comment, and the text between that
 * line and the next "%%Page:" or "%%Trailer" comment, or the end. */
struct Page
{
    std::string label;
    std::string body;
};

namespace internal
{

/* The white-space characters of PostScript. */
inline bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
           c == '\0';
}

inline bool isHexDigit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

/* A line of a text: its first character, the end of its contents, and the
 * start of the line which follows it. */
struct Line
{
    size_t begin;
    size_t end;
    size_t next;
};

/* The line of @p text which starts at @p begin, which is in the text. */
inline Line lineAt(std::string_view text, size_t begin)
{
    size_t end = text.find_first_of("\r\n", begin);
    if (end == std::string_view::npos)
    {
        return {begin, text.size(), text.size()};
    }
    size_t next = end + 1;
    if (text[end] == '\r' && next < text.size() && text[next] == '\n')
    {
        next++;
    }
    return {begin, end, next};
}

inline std::string_view contents(std::string_view text, const Line &line)
{
    return text.substr(line.begin, line.end - line.begin);
}

inline std::string trimmed(std::string_view text)
{
    const size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos)
    {
        return std::string();
    }
    const size_t last = text.find_last_not_of(" \t");
    return std::string(text.substr(first, last - first + 1));
}

/* The DSC comment which @p line is, if it is one. */
inline std::optional<Comment> asComment(std::string_view line)
{
    if (line.substr(0, 2) != "%%")
    {
        return std::nullopt;
    }
    line.remove_prefix(2);
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos)
    {
        return Comment{trimmed(line), std::string()};
    }
    return Comment{std::string(line.substr(0, colon)),
                   trimmed(line.substr(colon + 1))};
}

/* The position of the ')' which ends the string whose '(' is at @p open, if it
 * is on the same line, else npos.  Parentheses nest, and a backslash escapes
 * the character which follows it on that line. */
inline size_t endOfString(std::string_view text, size_t open)
{
    int depth = 0;
    for (size_t i = open; i < text.size(); i++)
    {
        const char c = text[i];
        if (c == '\n' || c == '\r')
        {
            break;
        }
        if (c == '\\' && i + 1 < text.size() && text[i + 1] != '\n' &&
            text[i + 1] != '\r')
        {
            i++;
        }
        else if (c == '(')
        {
            depth++;
        }
        else if (c == ')' && --depth == 0)
        {
            return i;
        }
    }
    return std::string_view::npos;
}

} // namespace internal

/* The tokens of @p text, divided as PostScript divides them.  White space
 * separates tokens.  "[", "]", "{", "}", "<<", ">>", "<" and ">" are tokens of
 * their own.  "/" starts a literal name, which holds it.  A string in
 * parentheses is one token.  A '%' outside a string starts a comment, which
 * the end of its line ends and which is no token.
 *
 * A string is one only when it ends on the line where it starts: ASCII85 data
 * holds parentheses which do not pair, and one must not take in what follows
 * the data.  A '(' or ')' which is not part of such a string is a token of its
 * own, so what a string over several lines holds is divided as other text
 * is.  Image data is not excluded, and its lines can be operator names (a
 * hexadecimal line "def" or "add"), so give it only text which holds none. */
inline std::vector<std::string> tokens(std::string_view text)
{
    std::vector<std::string> found;
    std::string token;
    const auto finish = [&found, &token]
    {
        if (!token.empty())
        {
            found.push_back(token);
            token.clear();
        }
    };
    for (size_t i = 0; i < text.size(); i++)
    {
        const char c = text[i];
        if (internal::isSpace(c))
        {
            finish();
        }
        else if (c == '%')
        {
            finish();
            while (i + 1 < text.size() && text[i + 1] != '\n' &&
                   text[i + 1] != '\r' && text[i + 1] != '\f')
            {
                i++;
            }
        }
        else if (c == '/')
        {
            /* "//name" is one name. */
            if (token != "/")
            {
                finish();
            }
            token += c;
        }
        else if (c == '(')
        {
            finish();
            const size_t end = internal::endOfString(text, i);
            const size_t last = end == std::string_view::npos ? i : end;
            found.push_back(std::string(text.substr(i, last - i + 1)));
            i = last;
        }
        else if (c == '<' || c == '>')
        {
            finish();
            const bool twice = i + 1 < text.size() && text[i + 1] == c;
            found.push_back(std::string(twice ? 2U : 1U, c));
            if (twice)
            {
                i++;
            }
        }
        else if (c == ')' || c == '[' || c == ']' || c == '{' || c == '}')
        {
            finish();
            found.push_back(std::string(1, c));
        }
        else
        {
            token += c;
        }
    }
    finish();
    return found;
}

/* The number which the whole of @p token is, if it is one.  The test
 * programs do not call setlocale(), so strtod() reads the C locale's
 * numbers, whatever the locale of the environment. */
inline std::optional<double> number(const std::string &token)
{
    if (token.empty())
    {
        return std::nullopt;
    }
    char *end = nullptr;
    const double value = std::strtod(token.c_str(), &end);
    if (end != token.c_str() + token.size())
    {
        return std::nullopt;
    }
    return value;
}

namespace internal
{

/* The numbers among the tokens from @p first up to @p last, which are all
 * numbers if @p count, the number of them, is last - first. */
inline std::vector<double> values(const std::vector<std::string> &all,
                                  size_t first, size_t last, size_t count)
{
    std::vector<double> result(count);
    size_t at = 0;
    for (size_t i = first; i < last && at < count; i++)
    {
        if (const std::optional<double> value = number(all[i]))
        {
            result[at++] = *value;
        }
    }
    return result;
}

inline std::vector<uint8_t> bytesOf(const std::string &text)
{
    return std::vector<uint8_t>(text.begin(), text.end());
}

} // namespace internal

/* @p text with the ASCII85 data taken out, so that its comments can be
 * listed.  A run starts after "<~" or after a line which is "exec", as in the
 * image data of tiff2ps, and ends before the next "~>".  The marks and the
 * "exec" line stay; a start without a later "~>" takes nothing out. */
inline std::string withoutAscii85Data(std::string_view text)
{
    std::string result;
    size_t copied = 0;
    for (size_t at = 0; at < text.size();)
    {
        const internal::Line line = internal::lineAt(text, at);
        const std::string_view here = internal::contents(text, line);
        size_t start = std::string_view::npos;
        if (here == "exec")
        {
            start = line.next;
        }
        else if (const size_t mark = here.find("<~");
                 mark != std::string_view::npos)
        {
            start = line.begin + mark + 2;
        }
        const size_t end = start == std::string_view::npos
                               ? std::string_view::npos
                               : text.find("~>", start);
        if (end == std::string_view::npos)
        {
            at = line.next;
            continue;
        }
        result += text.substr(copied, start - copied);
        copied = end;
        /* What is left of the line of the end mark is read as other text. */
        at = end + 2;
    }
    result += text.substr(copied);
    return result;
}

/* The DSC comments of @p text, in order: every line which starts "%%". */
inline std::vector<Comment> comments(std::string_view text)
{
    std::vector<Comment> found;
    for (size_t at = 0; at < text.size();)
    {
        const internal::Line line = internal::lineAt(text, at);
        if (const std::optional<Comment> comment =
                internal::asComment(internal::contents(text, line)))
        {
            found.push_back(*comment);
        }
        at = line.next;
    }
    return found;
}

/* The values of the comments of @p text called @p name, in order. */
inline std::vector<std::string> commentValues(std::string_view text,
                                              std::string_view name)
{
    std::vector<std::string> found;
    for (const Comment &comment : comments(text))
    {
        if (comment.name == name)
        {
            found.push_back(comment.value);
        }
    }
    return found;
}

/* The pages of @p text, in order. */
inline std::vector<Page> pages(std::string_view text)
{
    std::vector<Page> found;
    bool open = false;
    size_t start = 0;
    const auto close = [&found, &open, &start, text](size_t end)
    {
        if (open)
        {
            found.back().body = std::string(text.substr(start, end - start));
            open = false;
        }
    };
    for (size_t at = 0; at < text.size();)
    {
        const internal::Line line = internal::lineAt(text, at);
        const std::optional<Comment> comment =
            internal::asComment(internal::contents(text, line));
        if (comment && comment->name == "Page")
        {
            close(line.begin);
            found.push_back({comment->value, std::string()});
            open = true;
            start = line.next;
        }
        else if (comment && comment->name == "Trailer")
        {
            close(line.begin);
        }
        at = line.next;
    }
    close(text.size());
    return found;
}

/* The tokens of @p line which are numbers, in order: of "%%BoundingBox"'s
 * value "0 0 612 792", say. */
inline std::vector<double> numbers(std::string_view line)
{
    const std::vector<std::string> all = tokens(line);
    size_t count = 0;
    for (const std::string &token : all)
    {
        if (number(token))
        {
            count++;
        }
    }
    return internal::values(all, 0, all.size(), count);
}

/* The numbers which come just before the token @p at of @p all. */
inline std::vector<double> operandsAt(const std::vector<std::string> &all,
                                      size_t at)
{
    size_t first = at;
    while (first > 0 && number(all[first - 1]))
    {
        first--;
    }
    return internal::values(all, first, at, at - first);
}

/* For each occurrence of the operator @p name in @p text, in order, the
 * numbers which come just before it: {{72, 144}} for "72 144 scale". */
inline std::vector<std::vector<double>> operands(std::string_view text,
                                                 std::string_view name)
{
    const std::vector<std::string> all = tokens(text);
    std::vector<std::vector<double>> found;
    for (size_t i = 0; i < all.size(); i++)
    {
        if (all[i] == name)
        {
            found.push_back(operandsAt(all, i));
        }
    }
    return found;
}

/* The text which follows the first line of @p text which is @p line; empty
 * when there is no such line. */
inline std::optional<std::string_view> after(std::string_view text,
                                             std::string_view line)
{
    for (size_t at = 0; at < text.size();)
    {
        const internal::Line here = internal::lineAt(text, at);
        if (internal::contents(text, here) == line)
        {
            return text.substr(here.next);
        }
        at = here.next;
    }
    return std::nullopt;
}

/* The lines at the start of @p text which hold nothing but hexadecimal
 * digits and white space, up to and with a '>': the data which follows an
 * operator which reads with readhexstring, or an ASCIIHexDecode filter.  A
 * line of an operator whose name is all hexadecimal digits, as "def" is,
 * would be taken for data. */
inline std::string_view hexLines(std::string_view text)
{
    size_t at = 0;
    while (at < text.size())
    {
        const internal::Line line = internal::lineAt(text, at);
        for (size_t i = line.begin; i < line.end; i++)
        {
            if (text[i] == '>')
            {
                return text.substr(0, i + 1);
            }
            if (!internal::isHexDigit(text[i]) && !internal::isSpace(text[i]))
            {
                return text.substr(0, at);
            }
        }
        at = line.next;
    }
    return text;
}

/* The bytes of the ASCIIHexDecode data @p data: white space is ignored, '>'
 * ends the data, and what follows it is not read; without one the data ends
 * with the text.  A last digit without a second one is followed by 0.  Empty
 * optional for any other character. */
inline std::optional<std::vector<uint8_t>> decodeHex(std::string_view data)
{
    std::string bytes;
    int high = -1;
    for (const char c : data)
    {
        if (c == '>')
        {
            break;
        }
        if (internal::isSpace(c))
        {
            continue;
        }
        if (!internal::isHexDigit(c))
        {
            return std::nullopt;
        }
        const int digit = c <= '9'   ? c - '0'
                          : c <= 'F' ? c - 'A' + 10
                                     : c - 'a' + 10;
        if (high < 0)
        {
            high = digit;
        }
        else
        {
            bytes += static_cast<char>(high * 16 + digit);
            high = -1;
        }
    }
    if (high >= 0)
    {
        bytes += static_cast<char>(high * 16);
    }
    return internal::bytesOf(bytes);
}

/* The bytes of the ASCII85Decode data @p data, which ends at "~>"; what
 * follows that is not read.  A "<~" before the data, after white space only,
 * is skipped: tiff2ps writes its palette so.  Five characters '!' to 'u' are a
 * number in base 85 which is four bytes, the most significant first; 'z' alone
 * stands for four zero bytes; a last group of n characters, of at least 2, is n
 * - 1 bytes; white space is ignored.  Empty optional when there is no "~>", or
 * for anything which the filter refuses. */
inline std::optional<std::vector<uint8_t>> decodeAscii85(std::string_view data)
{
    std::string bytes;
    uint64_t value = 0;
    int count = 0;
    /* Append the first @p used of the four bytes of the group. */
    const auto emit = [&bytes, &value](int used)
    {
        for (int i = 0; i < used; i++)
        {
            bytes += static_cast<char>((value >> (24 - 8 * i)) & 0xFF);
        }
    };
    size_t first = 0;
    while (first < data.size() && internal::isSpace(data[first]))
    {
        first++;
    }
    first = data.substr(first, 2) == "<~" ? first + 2 : 0;
    for (size_t i = first; i < data.size(); i++)
    {
        const char c = data[i];
        if (internal::isSpace(c))
        {
            continue;
        }
        if (c == '~')
        {
            if (i + 1 >= data.size() || data[i + 1] != '>' || count == 1)
            {
                return std::nullopt;
            }
            if (count > 1)
            {
                /* The characters which are missing count as 'u'. */
                for (int k = count; k < 5; k++)
                {
                    value = value * 85 + 84;
                }
                if (value > 0xFFFFFFFFU)
                {
                    return std::nullopt;
                }
                emit(count - 1);
            }
            return internal::bytesOf(bytes);
        }
        if (c == 'z' && count == 0)
        {
            bytes.append(4, '\0');
            continue;
        }
        if (c < '!' || c > 'u')
        {
            return std::nullopt;
        }
        value = value * 85 + static_cast<uint64_t>(c - '!');
        if (++count == 5)
        {
            if (value > 0xFFFFFFFFU)
            {
                return std::nullopt;
            }
            emit(4);
            value = 0;
            count = 0;
        }
    }
    return std::nullopt;
}

/* @p text with the value of each "%%CreationDate" comment taken out, so that
 * two runs can be compared.  The line ends are kept. */
inline std::string withoutCreationDate(std::string_view text)
{
    std::string result;
    for (size_t at = 0; at < text.size();)
    {
        const internal::Line line = internal::lineAt(text, at);
        const std::string_view here = internal::contents(text, line);
        const std::string_view date = "%%CreationDate:";
        result += here.substr(0, date.size()) == date ? date : here;
        result += text.substr(line.end, line.next - line.end);
        at = line.next;
    }
    return result;
}

} // namespace pstool

#endif /* TIFF_TEST_TOOL_POSTSCRIPT_H */
