"""Test helper for two local clients: places the windows side by side and opts each
game process out of Windows background throttling and raises its CPU and GPU priority and its
game thread's priority. It never changes focus and sends no key presses.

usage: python test_windows.py <game dir> [<game dir> ...]
"""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time


user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)


def exe_path(pid):
    h = kernel32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return ""
    buf = ctypes.create_unicode_buffer(1024)
    n = wt.DWORD(1024)
    ok = kernel32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n))
    kernel32.CloseHandle(h)
    return buf.value if ok else ""


def find_window(game_dir):
    game_dir = os.path.normcase(os.path.abspath(game_dir)) + os.sep
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if os.path.normcase(exe_path(pid.value)).startswith(game_dir):
            found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found[0] if found else None


class POWER_THROTTLING_STATE(ctypes.Structure):
    _fields_ = [("Version", wt.ULONG), ("ControlMask", wt.ULONG), ("StateMask", wt.ULONG)]


def no_throttling(hwnd):
    """Opt the game's process out of Windows background throttling (EcoQoS execution speed
    and timer-resolution throttling), so an unfocused client keeps its normal frame rate.
    The game relies on timeBeginPeriod/timeGetTime, which Windows 11 coarsens for
    background processes. Returns a short status string."""
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    h = kernel32.OpenProcess(0x0200 | 0x0400, False, pid.value)  # PROCESS_SET_INFORMATION | QUERY_INFORMATION
    if not h:
        return f"pid {pid.value}: OpenProcess failed ({ctypes.get_last_error()})"
    st = POWER_THROTTLING_STATE(1, 0x1 | 0x4, 0)  # EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION, both off
    ok = kernel32.SetProcessInformation(h, 4, ctypes.byref(st), ctypes.sizeof(st))  # ProcessPowerThrottling
    err = ctypes.get_last_error()
    out = [f"pid {pid.value}: " + ("throttling off" if ok else f"SetProcessInformation failed ({err})")]
    # Windows favours the foreground window for CPU and GPU time. Two games on one PC must
    # compete as equals, otherwise the unfocused one falls behind (in a level it ran its
    # world at ~0.4 ticks/s while the focused one ran 19/s), so raise both to HIGH.
    ok = kernel32.SetPriorityClass(h, 0x80)  # HIGH_PRIORITY_CLASS
    out.append("cpu priority high" if ok else f"SetPriorityClass failed ({ctypes.get_last_error()})")
    try:
        gdi32 = ctypes.WinDLL("gdi32")
        st = gdi32.D3DKMTSetProcessSchedulingPriorityClass(wt.HANDLE(h), 4)  # D3DKMT_SCHEDULINGPRIORITYCLASS_HIGH
        out.append("gpu priority high" if st == 0 else f"gpu priority failed (NTSTATUS {st & 0xFFFFFFFF:#x})")
    except (OSError, AttributeError) as e:
        out.append(f"gpu priority unavailable ({e})")
    kernel32.CloseHandle(h)
    out.append(game_thread_priority(hwnd))
    return ", ".join(out)


def game_thread_priority(hwnd):
    """Raise the game's thread (the one owning its window, which runs the game loop) above the
    process's other threads. While one game loads, the other game's thread got almost no CPU for
    seconds (frame stall samples in its own code), probably taken by the loading game's video
    driver worker threads, which run at the process's HIGH priority like the game thread; at
    HIGHEST the game thread wins over them. Returns a short status string."""
    thread_id = user32.GetWindowThreadProcessId(hwnd, None)
    h = kernel32.OpenThread(0x0400, False, thread_id)  # THREAD_SET_LIMITED_INFORMATION
    if not h:
        return f"game thread {thread_id}: OpenThread failed ({ctypes.get_last_error()})"
    ok = kernel32.SetThreadPriority(h, 2)  # THREAD_PRIORITY_HIGHEST
    err = ctypes.get_last_error()
    kernel32.CloseHandle(h)
    return f"game thread {thread_id} priority highest" if ok else f"SetThreadPriority failed ({err})"


def main():
    dirs = sys.argv[1:]
    log = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "test_windows.log"), "a")

    def say(m):
        line = time.strftime("%H:%M:%S ") + m
        print(line, flush=True)
        log.write(line + "\n")
        log.flush()

    say("watching " + ", ".join(dirs))
    placed = set()
    while True:
        sw = user32.GetSystemMetrics(0)
        for i, d in enumerate(dirs):
            hwnd = find_window(d)
            if not hwnd:
                continue
            if hwnd not in placed:
                say(f"{d}: " + no_throttling(hwnd))
                w = max(640, sw // len(dirs))
                user32.SetWindowPos(hwnd, 0, i * w, 0, 0, 0, 0x0001 | 0x0004)  # NOSIZE|NOZORDER
                placed.add(hwnd)
                say(f"window of {d} placed at x={i * w}")
        time.sleep(0.5)


if __name__ == "__main__":
    main()
