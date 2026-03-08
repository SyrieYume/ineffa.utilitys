module;

#include <format>
#include <cstdio>

export module ineffa.console;

#ifdef _WIN32
using HANDLE = void*;
using DWORD = unsigned long;
using BOOL = int;
using UINT = unsigned int;
using LONG_PTR = int64_t;

extern "C" {
    __declspec(dllimport) HANDLE __stdcall GetStdHandle(DWORD nStdHandle);
    __declspec(dllimport) BOOL __stdcall GetConsoleMode(HANDLE hConsoleHandle, DWORD* lpMode);
    __declspec(dllimport) BOOL __stdcall SetConsoleMode(HANDLE hConsoleHandle, DWORD dwMode);
    __declspec(dllimport) BOOL __stdcall SetConsoleOutputCP(UINT wCodePageID);
}

#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#define CP_UTF8 65001

#endif

export namespace ineffa::console {
    auto init() -> bool;

    template <class... Args>
    void print(const std::format_string<Args...> fmt, Args&&... args) {
        fputs(std::format(fmt, std::forward<Args>(args)...).c_str(), stdout);
    }

    template <class... Args>
    void println(const std::format_string<Args...> fmt, Args&&... args) {
        puts(std::format(fmt, std::forward<Args>(args)...).c_str());
    }
}


export namespace ineffa::console::ansi {
    constexpr std::string_view bold = "\x1b[1m";
    constexpr std::string_view reset = "\033[0m";
    constexpr std::string_view clean_line = "\r\033[K";
    
    #define rgb(R, G, B) "\x1b[38;2;" #R ";" #G ";" #B "m"
    constexpr std::string_view white = rgb(233, 233, 233);
    constexpr std::string_view green = rgb(96, 200, 135);
    constexpr std::string_view blue = rgb(76, 186, 250);
    constexpr std::string_view orange = rgb(241, 149, 88);
    constexpr std::string_view red = rgb(247, 101, 104);
    #undef rgb
}


auto ineffa::console::init() -> bool {
#ifdef _WIN32
    HANDLE hOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    if(hOutput == INVALID_HANDLE_VALUE)
        return false;

    // 开启 Windows 虚拟终端序列
    // https://learn.microsoft.com/zh-cn/windows/console/console-virtual-terminal-sequences
    DWORD dwMode = 0;
    if (!GetConsoleMode(hOutput, &dwMode))
        return false;

    if (!SetConsoleMode(hOutput, dwMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING))
        return false;

    // 设置控制台编码方式为utf-8
    SetConsoleOutputCP(CP_UTF8);
#endif
    return true;
}