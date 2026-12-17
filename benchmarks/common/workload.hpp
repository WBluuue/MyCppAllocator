#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <random>
#include <string>
#include <vector>
#include <stdexcept>
namespace lab
{
using std::size_t;
using std::string;
using std::vector;
struct Request
{
    size_t bytes, alignment;
    auto operator<=>(const Request &) const = default;
};
struct Live
{
    void *p;
    Request r;
};
constexpr size_t length = 4096;
inline const vector<string> names = {"Fixed8A8",    "Fixed24A8",   "Fixed64A8", "Fixed64A64",
                                     "Fixed256A16", "Fixed512A64", "Uniform",   "ShuffledUniform",
                                     "Random",      "Unpooled",    "Mixed"};
inline vector<Request> trace(const string &w)
{
    const Request uniform[] = {{8, 8},   {16, 16}, {24, 8},   {32, 32},
                               {64, 64}, {96, 32}, {256, 16}, {512, 64}};
    const Request large[] = {{513, 8}, {4096, 16}, {32, 128}};
    vector<Request> out(length);
    std::mt19937 rng(42);
    for (size_t i = 0; i < length; ++i)
    {
        if (w.starts_with("Fixed"))
        {
            auto a = w.find('A');
            out[i] = {std::stoul(w.substr(5, a - 5)), std::stoul(w.substr(a + 1))};
        }
        else if (w == "Uniform" || w == "ShuffledUniform")
            out[i] = uniform[i % 8];
        else if (w == "Unpooled")
            out[i] = {4096, 16};
        else if (w == "Random" || w == "Mixed")
        {
            if (w == "Mixed" && std::uniform_int_distribution<>(0, 9)(rng) == 0)
                out[i] = large[std::uniform_int_distribution<>(0, 2)(rng)];
            else
            {
                size_t bytes = std::uniform_int_distribution<>(1, 512)(rng);
                out[i] = {bytes, size_t{1} << std::uniform_int_distribution<>(0, 6)(rng)};
            }
        }
        else
            throw std::invalid_argument(w);
    }
    if (w == "ShuffledUniform")
        std::shuffle(out.begin(), out.end(), rng);
    return out;
}
inline vector<size_t> positions(size_t n)
{
    std::mt19937 rng(42);
    vector<size_t> result(length);
    for (auto &i : result)
        i = std::uniform_int_distribution<size_t>(0, n - 1)(rng);
    return result;
}
inline void check(bool valid, const char *message)
{
    if (!valid)
        throw std::runtime_error(message);
}
} // namespace lab
