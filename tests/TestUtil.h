// Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
// SPDX-License-Identifier: GPL-3.0-only
// TinyV tests - minimal check macros and a heap-allocation counter (global operator new/delete replacement).
// Include from exactly ONE translation unit per test binary (it defines the replacement operators).
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECKF(cond, ...) do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("  FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// ---- allocation counter ----------------------------------------------------------------------------------------------
static volatile bool g_countAllocs = false;
static volatile long g_allocCount = 0;

static void* countedAlloc(std::size_t n)
{
    if (g_countAllocs) g_allocCount = g_allocCount + 1;
    void* p = std::malloc(n ? n : 1);
    if (!p) std::abort();
    return p;
}

void* operator new(std::size_t n) { return countedAlloc(n); }
void* operator new[](std::size_t n) { return countedAlloc(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return countedAlloc(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return countedAlloc(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

struct AllocWindow {
    long start;
    AllocWindow() : start(g_allocCount) { g_countAllocs = true; }
    ~AllocWindow() { g_countAllocs = false; }
    long count() const { return g_allocCount - start; }
};

static int testSummary(const char* name)
{
    std::printf("%s: %d checks, %d failures\n", name, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
