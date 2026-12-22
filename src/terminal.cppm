module;
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#ifdef _WIN32
#include <atomic>
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <poll.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#endif

export module bytr.terminal;
import bytr.model;

namespace bytr {
using std::runtime_error;

#ifdef _WIN32
// The Windows console invokes its control handler on a separate thread.
std::atomic_bool stopped = false;
BOOL WINAPI requestStop(DWORD) {
    stopped = true;
    return TRUE;
}
#else
volatile std::sig_atomic_t stopped = 0;
void requestStop(int) { stopped = 1; }
#endif

export bool interrupted() { return stopped; }

export void handleInterrupts() {
#ifdef _WIN32
    if (!SetConsoleCtrlHandler(requestStop, TRUE)) throw runtime_error("Cannot install console handler");
#else
    for (int sig : {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGTSTP}) std::signal(sig, requestStop);
#endif
}

export void waitForWatchPoll() {
#ifdef _WIN32
    Sleep(200);
#else
    ::poll(nullptr, 0, 200);
#endif
}

// Plain output and --help also contain UTF-8. Restore the console on process
// exit, including the early exit from --help. Redirected output stays untouched.
export void initializeOutput() {
#ifdef _WIN32
    struct Output {
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD saved{};
        UINT page{};
        bool changed = false;
        Output() {
            DWORD err;
            if (GetConsoleMode(out, &saved)) {
                changed = SetConsoleMode(out, saved | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
            } else if (!GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &err)) {
                return;
            }
            page = GetConsoleOutputCP();
            if (page) SetConsoleOutputCP(CP_UTF8);
        }
        ~Output() {
            std::cout.flush();
            if (page) SetConsoleOutputCP(page);
            if (changed) SetConsoleMode(out, saved);
        }
    };
    static Output output;
#endif
}

export enum Key { up = 256, down, left, right, pgup, pgdn, click, wheelUp, wheelDown };

export class Terminal {
public:
    int mouseX = 0, mouseY = 0;
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

#ifdef _WIN32
    static bool available() {
        DWORD mode;
        return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) &&
               GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode) &&
               (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    Terminal() {
        handleInterrupts();
        // Native input records preserve key repeats, resize and mouse events.
        // Disable Quick Edit so the console doesn't consume left clicks.
        DWORD mode = ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT | ENABLE_PROCESSED_INPUT;
        if (!GetConsoleMode(input, &saved) || !SetConsoleMode(input, mode))
            throw runtime_error("Cannot enter terminal mode");
        std::cout << "\033[?1049h\033[?25l\033[?7l\033[0m";
    }
    ~Terminal() {
        std::cout << "\033[0m\033[?7h\033[?25h\033[?1049l" << std::flush;
        SetConsoleMode(input, saved);
    }
    std::pair<int, int> size() {
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (!GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) return {80, 24};
        origin = {info.srWindow.Left, info.srWindow.Top};
        return {info.srWindow.Right - origin.X + 1, info.srWindow.Bottom - origin.Y + 1};
    }
    int readKey(int timeout) {
        if (!repeats) {
            DWORD wait = WaitForSingleObject(input, timeout);
            if (wait == WAIT_TIMEOUT) return -1;
            INPUT_RECORD record{};
            DWORD count = 0;
            if (wait != WAIT_OBJECT_0 || !ReadConsoleInputW(input, &record, 1, &count) || !count) {
                stopped = true;
                return -1;
            }
            if (record.EventType == MOUSE_EVENT) {
                const auto& mouse = record.Event.MouseEvent;
                if (mouse.dwEventFlags == MOUSE_WHEELED)
                    return static_cast<SHORT>(HIWORD(mouse.dwButtonState)) > 0 ? wheelUp : wheelDown;
                if (mouse.dwEventFlags || mouse.dwButtonState != FROM_LEFT_1ST_BUTTON_PRESSED) return -1;
                mouseX = mouse.dwMousePosition.X - origin.X;
                mouseY = mouse.dwMousePosition.Y - origin.Y;
                return click;
            }
            // Return to the size check for window changes and other events.
            if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) return -1;
            length = decode(record.Event.KeyEvent);
            if (!length) return -1;
            repeats = std::max<int>(1, record.Event.KeyEvent.wRepeatCount);
        }
        int c = keys[position++];
        if (position == length) { position = 0; --repeats; }
        return c;
    }
private:
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD saved{};
    COORD origin{};
    int keys[4]{}, length = 0, position = 0, repeats = 0;
    wchar_t lead = 0;

    int decode(const KEY_EVENT_RECORD& key) {
        switch (key.wVirtualKeyCode) {
            case VK_UP: keys[0] = up; return 1;
            case VK_DOWN: keys[0] = down; return 1;
            case VK_LEFT: keys[0] = left; return 1;
            case VK_RIGHT: keys[0] = right; return 1;
            case VK_PRIOR: keys[0] = pgup; return 1;
            case VK_NEXT: keys[0] = pgdn; return 1;
        }
        wchar_t c = key.uChar.UnicodeChar;
        if (!c) return 0;
        if (IS_HIGH_SURROGATE(c)) { lead = c; return 0; }
        wchar_t units[]{lead, c};
        bool pair = lead && IS_LOW_SURROGATE(c);
        lead = 0;
        char bytes[4];
        int n = WideCharToMultiByte(CP_UTF8, 0, pair ? units : &c, pair ? 2 : 1, bytes, 4, nullptr, nullptr);
        for (int i = 0; i < n; ++i) keys[i] = static_cast<unsigned char>(bytes[i]);
        return n;
    }
#else
    static bool available() { return isatty(0) && isatty(1); }
    Terminal() {
        if (tcgetattr(0, &saved)) throw runtime_error("Cannot read terminal settings");
        auto raw = saved;
        raw.c_lflag &= ~(ICANON | ECHO | IEXTEN);
        raw.c_iflag &= ~(IXON | ICRNL);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        handleInterrupts();
        if (tcsetattr(0, TCSANOW, &raw)) throw runtime_error("Cannot enter terminal mode");
        std::cout << "\033[?1049h\033[?25l\033[?7l\033[?1000h\033[?1006h\033[0m";
    }
    ~Terminal() {
        tcsetattr(0, TCSANOW, &saved);
        std::cout << "\033[0m\033[?1006l\033[?1000l\033[?7h\033[?25h\033[?1049l" << std::flush;
    }
    std::pair<int, int> size() const {
        winsize size{};
        ioctl(1, TIOCGWINSZ, &size);
        return {size.ws_col ? size.ws_col : 80, size.ws_row ? size.ws_row : 24};
    }
    int readKey(int timeout) {
        int c = readByte(timeout);
        if (c != 27) return c;
        int prefix = readByte(35);
        if (prefix != '[' && prefix != 'O') return 27;
        switch (readByte(35)) {
            case 'A': return up;
            case 'B': return down;
            case 'C': return right;
            case 'D': return left;
            case '5': readByte(35); return pgup;
            case '6': readByte(35); return pgdn;
            case '<': { // SGR mouse report: button;column;row followed by M or m
                int values[3]{}, i = 0;
                for (;;) {
                    int next = readByte(35);
                    if (next == ';' && i < 2) ++i;
                    else if (next >= '0' && next <= '9' && values[i] < 100000)
                        values[i] = values[i] * 10 + next - '0';
                    else if (next == 'M' && i == 2) {
                        if (values[0] == 64 || values[0] == 65) return values[0] == 64 ? wheelUp : wheelDown;
                        if (values[0]) return -1;
                        mouseX = values[1] - 1;
                        mouseY = values[2] - 1;
                        return click;
                    } else return -1;
                }
            }
        }
        return -1;
    }
private:
    termios saved{};
    int readByte(int ms) {
        pollfd pfd{0, POLLIN, 0};
        if (poll(&pfd, 1, ms) <= 0) return -1;
        unsigned char c;
        if (read(0, &c, 1) != 1) { stopped = 1; return -1; }
        return c;
    }
#endif
};

export void openDefinition(const Location& loc) {
#ifdef _WIN32
    // Search PATH explicitly to avoid launching zed.exe from the project.
    const auto* path = _wgetenv(L"PATH");
    std::wstring exe(32768, L'\0');
    DWORD n = path && *path ? SearchPathW(path, L"zed.exe", nullptr, DWORD(exe.size()), exe.data(), nullptr) : 0;
    if (!n || n >= exe.size()) throw runtime_error("Cannot find zed.exe; check PATH");
    exe.resize(n);
    auto file = nativePath(loc.file).make_preferred().wstring();
    if (file.find(L'"') != std::wstring::npos) throw runtime_error("Invalid file path");
    auto args = L"\"" + exe + L"\" \"" + file + L":" + std::to_wstring(loc.line) + L":" + std::to_wstring(loc.column) + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION proc{};
    if (!CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &proc))
        throw runtime_error("Cannot launch zed.exe");
    CloseHandle(proc.hThread);
    CloseHandle(proc.hProcess);
#else
    auto path = loc.file + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.column);
    char zed[] = "zed";
    char* args[] = {zed, path.data(), nullptr};
#ifdef __APPLE__
    char** env = *_NSGetEnviron();
#else
    char** env = environ;
#endif
    pid_t pid;
    if (posix_spawnp(&pid, zed, nullptr, nullptr, args, env)) throw runtime_error("Cannot launch zed; check PATH");
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (status) throw runtime_error("zed could not open " + path);
#endif
}
} // namespace bytr
