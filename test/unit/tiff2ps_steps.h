/*
 * The reading of the operators of PostScript text which place a page of
 * tiff2ps: the page size dictionary and the translate, scale and rotate
 * operators.  Both the child-process tests (tool_tiff2ps.h) and the
 * in-process tests (tiff2ps_internals.h) include this header, so it uses
 * neither the tool nor the runner.  Give these text without image data.
 */
#ifndef TIFF_TEST_TIFF2PS_STEPS_H
#define TIFF_TEST_TIFF2PS_STEPS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "tool_postscript.h"

namespace tiff2pstool
{

/* The width and height of each "/PageSize [w h]" of @p text.  The
 * "/PageSize 3" of the page policies is not one. */
inline std::vector<std::array<double, 2>> pageSizes(std::string_view text)
{
    const std::vector<std::string> all = pstool::tokens(text);
    std::vector<std::array<double, 2>> found;
    for (size_t i = 0; i + 4 < all.size(); i++)
    {
        if (all[i] != "/PageSize" || all[i + 1] != "[" || all[i + 4] != "]")
        {
            continue;
        }
        const std::optional<double> width = pstool::number(all[i + 2]);
        const std::optional<double> height = pstool::number(all[i + 3]);
        if (width && height)
        {
            found.push_back({*width, *height});
        }
    }
    return found;
}

/* One of the operators which place an image, and its operands. */
struct Step
{
    std::string name;
    std::vector<double> operands;
};

inline std::ostream &operator<<(std::ostream &out, const Step &step)
{
    for (const double operand : step.operands)
    {
        out << operand << ' ';
    }
    return out << step.name;
}

/* The translate, scale and rotate operators of @p text, in order. */
inline std::vector<Step> stepsOf(std::string_view text)
{
    const std::vector<std::string> all = pstool::tokens(text);
    std::vector<Step> found;
    for (size_t i = 0; i < all.size(); i++)
    {
        if (all[i] != "translate" && all[i] != "scale" && all[i] != "rotate")
        {
            continue;
        }
        size_t first = i;
        while (first > 0 && pstool::number(all[first - 1]))
        {
            first--;
        }
        std::vector<double> operands(i - first);
        for (size_t j = first; j < i; j++)
        {
            operands[j - first] = *pstool::number(all[j]);
        }
        found.push_back({all[i], operands});
    }
    return found;
}

inline Step translate(double x, double y) { return {"translate", {x, y}}; }
inline Step scale(double x, double y) { return {"scale", {x, y}}; }
inline Step rotate(double degrees) { return {"rotate", {degrees}}; }

/* The tool prints six decimals of values which it computes in float and
 * double; no expected value of these tests is closer to another than this. */
inline constexpr double kPointTolerance = 1e-3;

inline bool sameSteps(const std::vector<Step> &a, const std::vector<Step> &b)
{
    return std::equal(
        a.begin(), a.end(), b.begin(), b.end(),
        [](const Step &x, const Step &y)
        {
            return x.name == y.name &&
                   std::equal(x.operands.begin(), x.operands.end(),
                              y.operands.begin(), y.operands.end(),
                              [](double p, double q)
                              { return std::fabs(p - q) <= kPointTolerance; });
        });
}

} // namespace tiff2pstool

#endif /* TIFF_TEST_TIFF2PS_STEPS_H */
