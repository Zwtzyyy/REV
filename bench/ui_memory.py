"""Windows GUI benchmark. pip install psutil pywin32. Runs an isolated test instance."""
import argparse
import time
from pathlib import Path
import psutil
import win32api
import win32con as c
import win32gui as gui
import win32job as jobs
import win32process as proc

def measure(exe, clicks):
    job = jobs.CreateJobObject(None, "")
    info = jobs.QueryInformationJobObject(job, 9)
    info["BasicLimitInformation"]["LimitFlags"] = jobs.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    jobs.SetInformationJobObject(job, 9, info)
    startup = proc.STARTUPINFO()
    startup.dwFlags = c.STARTF_USESHOWWINDOW
    startup.wShowWindow = c.SW_HIDE
    process, thread, pid, _ = proc.CreateProcess(str(exe.resolve()), None, None, None, False,
        c.CREATE_SUSPENDED, None, None, startup)
    try:
        jobs.AssignProcessToJobObject(job, process)
    except Exception:
        win32api.TerminateProcess(process, 1)
        raise
    try:
        proc.ResumeThread(thread)
        start = time.monotonic()
        hwnd = peak = private = root_peak = 0
        next_action = start + 1
        actions = iter(clicks + ["resize", "close"])
        closing = False
        while time.monotonic()-start < 15:
            ids = jobs.QueryInformationJobObject(job, 3)
            if not ids:
                break
            rss = committed = 0
            for child in ids:
                try:
                    m = psutil.Process(child).memory_info()
                except psutil.NoSuchProcess:
                    continue
                rss += m.rss
                committed += m.private
                if child == pid:
                    root_peak = max(root_peak, m.peak_wset)
            peak = max(peak, rss, root_peak)
            private = max(private, committed)
            if not hwnd:
                wins = []
                def find(h, _):
                    if proc.GetWindowThreadProcessId(h)[1] == pid and gui.GetClassName(h) == "REV_WINDOW":
                        wins.append(h)
                gui.EnumWindows(find, None)
                if wins:
                    hwnd = wins[0]
                    gui.SetWindowPos(hwnd, 0, -6000, 0, 0, 0, c.SWP_NOSIZE | c.SWP_NOACTIVATE | c.SWP_NOZORDER)
                    gui.ShowWindow(hwnd, c.SW_SHOWNOACTIVATE)
                    next_action = time.monotonic()+1
            if hwnd and not closing and time.monotonic() >= next_action:
                action = next(actions)
                if action == "close":
                    gui.PostMessage(hwnd, c.WM_CLOSE, 0, 0)
                    closing = True
                elif action == "resize":
                    gui.MoveWindow(hwnd, -6000, 0, 1000, 700, True)
                else:
                    gui.PostMessage(gui.GetDlgItem(hwnd, int(action)), c.BM_CLICK, 0, 0)
                next_action = time.monotonic()+0.2
            time.sleep(.01)
        else:
            raise RuntimeError("test timed out")
        if not closing or proc.GetExitCodeProcess(process) != 0:
            raise RuntimeError("window closed unexpectedly")
        private = max(private, jobs.QueryInformationJobObject(job, 9)["PeakJobMemoryUsed"])
        count = jobs.QueryInformationJobObject(job, 1)["TotalProcesses"]
        print(f"{exe.name}: {count} processes, peak private commit {private/1e6:.2f} MB, "
              f"sampled peak total working set (including root high-water mark) {peak/1e6:.2f} MB")
        return max(private, peak) < 45_000_000
    finally:
        job.Close()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("clicks", nargs="*", help="button IDs in the test window")
    args = parser.parse_args()
    raise SystemExit(0 if measure(args.exe, args.clicks) else 1)
