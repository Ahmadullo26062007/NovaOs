// mgcpp.exe — Phase 9.5: C++ built with mingw-w64 g++ (-static: libstdc++
// and libgcc linked in). Exceptions use GCC's SEH-based unwinder
// (_GCC_specific_handler -> RaiseException / RtlUnwindEx /
// RtlVirtualUnwind), so this exercises the NovaOS ntdll unwinder with
// code it did not come with. Nothing here knows about NovaOS.
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

static int checks, failed;

static void check(bool ok, const std::string &what)
{
    checks++;
    if (!ok)
        failed++;
    std::cout << "mgcpp: " << (ok ? "ok" : "FAILED") << ": " << what << std::endl;
}

static int live_objects;

struct Tracker {
    std::string name;
    explicit Tracker(std::string n) : name(std::move(n)) { live_objects++; }
    ~Tracker() { live_objects--; }
};

struct ParseError : std::runtime_error {
    int line;
    ParseError(const std::string &m, int l) : std::runtime_error(m), line(l) {}
};

// Throws from a few frames down, with destructors to run on the way out.
static __attribute__((noinline)) int parse(const std::string &text, int depth)
{
    Tracker t("parse" + std::to_string(depth));
    if (depth > 0)
        return parse(text, depth - 1) + 1;
    std::istringstream in(text);
    int value;
    if (!(in >> value))
        throw ParseError("not a number: " + text, 7);
    return value;
}

static void test_exceptions()
{
    int r = parse("40", 2);
    check(r == 42 && live_objects == 0, "no exception: parse(\"40\") + 2 = " + std::to_string(r));

    try {
        parse("forty", 5);
        check(false, "exception not thrown");
    } catch (const ParseError &e) {
        check(e.line == 7 && std::string(e.what()) == "not a number: forty" && live_objects == 0,
              std::string("caught ParseError(\"") + e.what() + "\"), 6 destructors ran");
    }

    try {
        std::vector<int> v(3);
        (void)v.at(10);
    } catch (const std::out_of_range &) {
        check(true, "std::out_of_range from vector::at");
    }

    try {
        try {
            throw 17;
        } catch (int x) {
            throw std::string("rethrown " + std::to_string(x));
        }
    } catch (const std::string &s) {
        check(s == "rethrown 17", "nested throw: " + s);
    }

    bool caught_all = false;
    try {
        throw std::logic_error("x");
    } catch (...) {
        caught_all = true;
    }
    check(caught_all, "catch (...)");

    try {
        auto p = std::make_unique<Tracker>("owned");
        throw std::bad_alloc();
    } catch (const std::bad_alloc &) {
        check(live_objects == 0, "unique_ptr released during unwinding");
    }
}

static void test_library()
{
    std::map<std::string, int> words;
    std::istringstream text("the quick brown fox jumps over the lazy dog the end");
    for (std::string w; text >> w;)
        words[w]++;
    check(words["the"] == 3 && words.size() == 9, "std::map word count");

    std::vector<int> v;
    for (int i = 0; i < 1000; i++)
        v.push_back((i * 7919) % 1000);
    std::sort(v.begin(), v.end());
    check(std::is_sorted(v.begin(), v.end()) && v.front() == 0 && v.back() == 999, "std::sort");

    std::ostringstream os;
    os.precision(4);
    os << 3.14159265 << " " << std::hex << 255;
    check(os.str() == "3.142 ff", "ostringstream: " + os.str());
}

int main()
{
    // Each line reaches the console in one write (std::endl flushes).
    std::setvbuf(stdout, nullptr, _IOFBF, 4096);
    std::cout << "mgcpp: built by mingw-w64 g++ " << __GNUC__ << "." << __GNUC_MINOR__ << std::endl;
    test_exceptions();
    test_library();
    if (failed)
        std::cout << "mgcpp: " << failed << " of " << checks << " checks FAILED" << std::endl;
    else
        std::cout << "mgcpp: all " << checks << " checks passed" << std::endl;
    return failed ? 1 : 0;
}
