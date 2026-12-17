#pragma once
#include "size_class_allocator/common/pools.hpp"
namespace lab
{
template <class A> void warm(State &s, A &a, const string &mode, const vector<Request> &requests, size_t n)
{
    vector<Live> live(n);
    const auto pos = positions(n);
    auto fill = [&]
    {
        for (size_t i = 0; i < n; ++i)
            live[i] = get(a, requests[i]);
    };
    auto drain = [&]
    {
        for (auto x : live)
            put(a, x);
    };
    auto pairs = [&]
    {
        for (auto r : requests)
            put(a, get(a, r));
    };
    auto churn = [&]
    {
        for (size_t i = 0; i < length; ++i)
        {
            auto &x = live[pos[i]];
            put(a, x);
            x = get(a, requests[i]);
        }
    };
    if (mode == "Interleaved")
    {
        pairs();
        for (auto _ : s)
            pairs();
    }
    else if (mode == "Batch")
    {
        fill();
        drain();
        for (auto _ : s)
        {
            fill();
            drain();
        }
    }
    else
    {
        fill();
        churn();
        for (auto _ : s)
            churn();
        drain();
    }
    items(s, mode == "Batch" ? n : length);
}
// Pause outside each fresh instance; storage for the caller's records is reused.
template <class Factory> void cold(State &s, Factory make, const vector<Request> &requests, size_t n)
{
    vector<Live> live(n);
    for (auto _ : s)
    {
        s.PauseTiming();
        make(
            [&](auto &a)
            {
                s.ResumeTiming();
                for (size_t i = 0; i < n; ++i)
                    live[i] = get(a, requests[i]);
                for (auto x : live)
                    put(a, x);
                s.PauseTiming();
            });
        s.ResumeTiming();
    }
    items(s, n);
}
} // namespace lab
