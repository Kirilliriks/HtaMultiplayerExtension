// CoopServerProcess.cpp

#include "client/CoopServerProcess.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"

#include <windows.h>

#include <array>
#include <filesystem>
#include <format>
#include <random>
#include <string>

namespace
{
    constexpr DWORD EndWaitMilliseconds = 1500;  // a server's own end after its player left
    constexpr DWORD ExitWaitMilliseconds = 2000;  // a terminated server's exit (its port free again)
}

CoopServerProcess::~CoopServerProcess()
{
    CloseProcess();
    if (job != nullptr)
    {
        CloseHandle(job);  // (a server still running ends with it)
    }
}

bool CoopServerProcess::Start(int difficulty, const std::string& save, std::string& error)
{
    End("the server of the Host Cooperative before still ran");  // (it holds the port)
    std::array<wchar_t, MAX_PATH> executable{};
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (length == 0 || length >= executable.size())
    {
        error = std::format("the game's executable is not known (error {})", GetLastError());
        return false;
    }
    std::random_device random;
    hostRoleKey = std::format("{:08x}{:08x}", random(), random());
    std::wstring commandLine = std::format(L"\"{}\" -mode=coop -difficulty={} -host-key={}", executable.data(), difficulty,
                                           std::filesystem::path(hostRoleKey).wstring());
    if (!save.empty())
    {
        commandLine += L" -save=" + std::filesystem::path(save).wstring();
    }
    // the profile in use here: the server reads its own from data\config.cfg, which the game writes
    // only later after a change of profile. As hex of its bytes (a name may hold spaces)
    if (const std::string profile = EngineGame::GetProfileName(); !profile.empty())
    {
        commandLine += L" -profile=";
        for (const unsigned char byte : profile)
        {
            commandLine += std::format(L"{:02x}", byte);
        }
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;  // (the server hides its own window too: headless)
    PROCESS_INFORMATION started{};
    const std::wstring directory = EngineProtocol::GetGameDirectory().wstring();
    // suspended until it is in the job: none of its start runs outside it
    if (!CreateProcessW(executable.data(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr,
                        directory.c_str(), &startup, &started))
    {
        error = std::format("hta.exe -mode=coop did not start (error {})", GetLastError());
        return false;
    }
    if (job == nullptr)
    {
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (job != nullptr && !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        {
            CloseHandle(job);
            job = nullptr;
        }
    }
    if (job == nullptr || !AssignProcessToJobObject(job, started.hProcess))
    {
        Log::Write("co-op server: not in a job (error {}): it does not end with this game's process", GetLastError());
    }
    ResumeThread(started.hThread);
    CloseHandle(started.hThread);
    process = started.hProcess;
    Log::Write("co-op server started: hta.exe -mode=coop (process {}), {}", started.dwProcessId,
               save.empty() ? std::format("a new game of difficulty {}", difficulty) : "the saved game '" + save + "'");
    return true;
}

void CoopServerProcess::Terminate()
{
    End("its player never joined it");
}

bool CoopServerProcess::IsRunning() const
{
    return process != nullptr && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}

void CoopServerProcess::EndAfterLeaving()
{
    if (process != nullptr && WaitForSingleObject(process, EndWaitMilliseconds) == WAIT_OBJECT_0)
    {
        CloseProcess();  // it ended by itself
        return;
    }
    End("still running a moment after its player left (its game's exit hung)");
}

// A server still running is ended (and waited for: its port is free again).
void CoopServerProcess::End(const char* why)
{
    if (process != nullptr && WaitForSingleObject(process, 0) == WAIT_TIMEOUT)
    {
        TerminateProcess(process, 1);
        WaitForSingleObject(process, ExitWaitMilliseconds);
        Log::Write("co-op server ended: {}", why);
    }
    CloseProcess();
}

void CoopServerProcess::CloseProcess()
{
    if (process != nullptr)
    {
        CloseHandle(process);
        process = nullptr;
    }
}
