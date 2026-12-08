// ServerConsole.cpp

#include "server/ServerConsole.h"

#include "logging/Log.h"
#include "tools/EngineProtocolScheduler.h"

#include <windows.h>

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <format>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    constexpr std::string_view ReadyText = "Server loading done. Players can join.";
    constexpr WORD Grey = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
    constexpr WORD Green = FOREGROUND_GREEN | FOREGROUND_INTENSITY;

    // The console's writes run on a thread of their own: a selection in the window (its menu's Edit > Mark) or its
    // Pause key holds every write to the console until it ends, and the game's thread, which logs, would stand still
    // with it. A full queue drops the newest lines (the log file has every line).
    constexpr std::size_t MaximumQueuedLines = 10000;
    constexpr DWORD StopMilliseconds = 1000;  // Close's wait for the queued lines
    std::mutex queueMutex;
    std::condition_variable queueChanged;
    std::deque<std::string> queuedLines;  // queueMutex
    std::size_t droppedLines = 0;         // queueMutex
    bool stopping = false;                // queueMutex
    HANDLE writer = nullptr;              // the writing thread; Open and Close only
    HANDLE output = INVALID_HANDLE_VALUE; // the writing thread's alone once it runs

    // Windows ends a process about 5 s after its console window closed, whatever its control handler does
    constexpr DWORD ClosingMilliseconds = 4000;
    std::mutex closeMutex;
    EngineProtocolScheduler* closeScheduler = nullptr;  // closeMutex
    std::function<void()> closeAction;                  // closeMutex

    void WriteToConsole(std::string_view line)
    {
        const bool ready = line.ends_with(ReadyText);
        if (ready)
        {
            SetConsoleTextAttribute(output, Green);
        }
        const std::string text = std::string(line) + "\r\n";
        DWORD written = 0;
        WriteConsoleA(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        if (ready)
        {
            SetConsoleTextAttribute(output, Grey);
        }
    }

    void Queue(std::string line)
    {
        {
            const std::lock_guard lock(queueMutex);
            if (queuedLines.size() >= MaximumQueuedLines)
            {
                ++droppedLines;
                return;
            }
            queuedLines.push_back(std::move(line));
        }
        queueChanged.notify_one();
    }

    void OnLogLine(std::string_view line)
    {
        Queue(std::string(line));
    }

    // The writing thread. It keeps this module loaded until it ends (FreeLibraryAndExitThread): the extension may be
    // unloaded while a held write still waits.
    DWORD WINAPI WriteLines(void* module)
    {
        std::unique_lock lock(queueMutex);
        while (true)
        {
            queueChanged.wait(lock, [] { return stopping || !queuedLines.empty() || droppedLines != 0; });
            if (queuedLines.empty() && droppedLines == 0)
            {
                break;  // stopping, and everything written
            }
            std::deque<std::string> lines;
            lines.swap(queuedLines);
            const std::size_t dropped = std::exchange(droppedLines, 0);
            lock.unlock();
            for (const std::string& line : lines)
            {
                WriteToConsole(line);
            }
            if (dropped != 0)
            {
                WriteToConsole(std::format("({} log lines not shown: the console was held; the log file has them)", dropped));
            }
            lock.lock();
        }
        lock.unlock();
        CloseHandle(output);
        FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
    }

    // Closing the window (or a logoff, a shutdown) comes here on a thread of its own. The close action runs on the game
    // thread and this thread waits for it. Then the process is ended at once, as a crash ends it (every log line is
    // already in its file): Windows would end it by ExitProcess once this returns, which unloads the game's modules
    // while its thread may be in the middle of a frame, an exit the game and EngineProtocol do not expect (they stop in
    // the game's own exit routine). Ctrl+C and Ctrl+Break in the window do nothing: only closing it ends the server.
    BOOL WINAPI OnConsoleControl(DWORD event)
    {
        if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT)
        {
            return TRUE;
        }
        Log::Write("the server's console was closed: the server closes");
        const HANDLE closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        bool posted = false;
        {
            const std::lock_guard lock(closeMutex);
            if (closed != nullptr && closeScheduler != nullptr && closeAction)
            {
                closeScheduler->Post([action = closeAction, closed] {
                    action();
                    SetEvent(closed);
                });
                posted = true;
            }
        }
        if (posted && WaitForSingleObject(closed, ClosingMilliseconds) != WAIT_OBJECT_0)
        {
            Log::Write("the server did not close within {} ms (its game thread ran no frame): it ends as it is",
                       ClosingMilliseconds);
        }
        TerminateProcess(GetCurrentProcess(), 0);
        return TRUE;
    }
}

bool ServerConsole::Open()
{
    if (!AllocConsole())
    {
        Log::Write("no server console (error {})", GetLastError());
        return false;
    }
    SetConsoleTitleW(L"Ex Machina server");
    SetConsoleOutputCP(1251);  // the log holds the game's texts (player and object names) as the game has them
    // a selection in the window holds the console's writes until it ends: quick edit off, a click does not start one
    const HANDLE input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                     OPEN_EXISTING, 0, nullptr);
    if (DWORD mode = 0; input != INVALID_HANDLE_VALUE && GetConsoleMode(input, &mode))
    {
        SetConsoleMode(input, (mode | ENABLE_EXTENDED_FLAGS) & ~ENABLE_QUICK_EDIT_MODE);
    }
    if (input != INVALID_HANDLE_VALUE)
    {
        CloseHandle(input);
    }
    SetConsoleCtrlHandler(&OnConsoleControl, TRUE);
    // the game that starts the server hides its windows (its start's show state): the console is shown without taking
    // the focus from that game
    if (const HWND window = GetConsoleWindow(); window != nullptr)
    {
        ShowWindow(window, SW_SHOWNOACTIVATE);
    }
    output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
    if (output == INVALID_HANDLE_VALUE)
    {
        FreeConsole();
        Log::Write("no server console: its output cannot be opened (error {})", GetLastError());
        return false;
    }
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&WriteLines), &module) ||
        (writer = CreateThread(nullptr, 0, &WriteLines, module, 0, nullptr)) == nullptr)
    {
        const DWORD error = GetLastError();
        if (module != nullptr)
        {
            FreeLibrary(module);
        }
        CloseHandle(output);
        output = INVALID_HANDLE_VALUE;
        FreeConsole();
        Log::Write("no server console: its writing thread cannot start (error {})", error);
        return false;
    }
    std::ifstream file(Log::GetFilePath());
    for (std::string line; std::getline(file, line);)
    {
        Queue(std::move(line));
    }
    Log::AddLineListener(&OnLogLine);
    return true;
}

void ServerConsole::Close()
{
    Log::RemoveLineListener(&OnLogLine);
    if (writer == nullptr)
    {
        return;
    }
    {
        const std::lock_guard lock(queueMutex);
        stopping = true;
    }
    queueChanged.notify_one();
    // a held console keeps the thread in its write: it ends with the process then
    WaitForSingleObject(writer, StopMilliseconds);
    CloseHandle(writer);
    writer = nullptr;
}

void ServerConsole::WriteReady()
{
    Log::Write("{}", ReadyText);
}

void ServerConsole::SetCloseAction(EngineProtocolScheduler* scheduler, std::function<void()> close)
{
    const std::lock_guard lock(closeMutex);
    closeScheduler = scheduler;
    closeAction = std::move(close);
}
