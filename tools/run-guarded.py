"""Serialize Norn jobs on this machine and supervise their process group."""
import argparse
import collections
import fcntl
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time

POLL_SECONDS = 0.1
PROCESS_SECONDS = 180
JOB_SECONDS = 1800
PROCESS_RSS_KIB = 4_000_000_000 // 1024
JOB_RSS_KIB = 8_000_000_000 // 1024
SWAP_WINDOW_SECONDS = 10
SWAP_GROWTH_MIB = 256
WRAPPERS = {"env", "just", "sh", "bash", "zsh"}


def swap_mib():
    output = subprocess.check_output(["/usr/sbin/sysctl", "-n", "vm.swapusage"], text=True)
    match = re.search(r"used = ([0-9.]+)([BKMG])", output)
    if not match:
        raise RuntimeError(f"could not read swap usage: {output.strip()}")
    value, units = match.groups()
    return float(value) * {"B": 1 / 1024**2, "K": 1 / 1024, "M": 1, "G": 1024}[units]


def group_processes(group):
    columns = "pid=,pgid=,uid=,state=,rss=,comm="
    output = subprocess.check_output(["/bin/ps", "-axo", columns], text=True)
    owner = os.geteuid()
    processes = []
    for row in output.splitlines():
        pid, pgid, uid, state, rss, command = row.split(None, 5)
        if int(pgid) == group and int(uid) == owner and not state.startswith("Z"):
            processes.append((int(rss), int(pid), command))
    return processes


def stop_group(group):
    try:
        os.killpg(group, signal.SIGKILL)
    except ProcessLookupError:
        return
    except PermissionError:
        # macOS can leave a system-owned helper in a Rosetta job's group.
        # Signal remaining job-owned processes individually in that case.
        for _, pid, _ in group_processes(group):
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                continue


def interrupt(signum, _frame):
    raise InterruptedError(f"interrupted by signal {signum}")


def supervise(command, *, job_seconds=JOB_SECONDS):
    initial_swap = swap_mib()
    print(f"Starting swap: {initial_swap:.2f} MiB", flush=True)
    start = time.monotonic()
    process = subprocess.Popen(command, start_new_session=True)
    peak_group = 0
    peak_process = (0, 0, "-")
    peak_swap = initial_swap
    next_swap = start
    swap_samples = collections.deque([(start, initial_swap)])
    first_seen = {}
    reason = None
    status = 125
    try:
        while True:
            now = time.monotonic()
            members = group_processes(process.pid)
            largest = max(members, default=(0, 0, "-"))
            total = sum(rss for rss, _, _ in members)
            peak_group = max(peak_group, total)
            peak_process = max(peak_process, largest)
            if total > JOB_RSS_KIB or largest[0] > PROCESS_RSS_KIB:
                reason = f"memory limit crossed, largest process PID {largest[1]} {largest[2]}"
                break

            for _, pid, name in members:
                # Darwin ps can report an executable as "(bash)" instead of
                # its path when the process runs under Rosetta.
                if Path(name).name.strip("()") in WRAPPERS:
                    continue
                age = now - first_seen.setdefault(pid, now)
                if age >= PROCESS_SECONDS:
                    reason = f"process exceeded {PROCESS_SECONDS} seconds: PID {pid} {name}"
                    break
            if reason:
                break
            if now - start >= job_seconds:
                reason = f"job exceeded {job_seconds} seconds"
                break

            if now >= next_swap:
                used = swap_mib()
                peak_swap = max(peak_swap, used)
                swap_samples.append((now, used))
                while now - swap_samples[0][0] > SWAP_WINDOW_SECONDS:
                    swap_samples.popleft()
                if used - min(value for _, value in swap_samples) >= SWAP_GROWTH_MIB:
                    reason = (f"swap grew by at least {SWAP_GROWTH_MIB} MiB, "
                              f"largest process PID {largest[1]} {largest[2]}")
                    break
                next_swap = now + 1

            status = process.poll()
            if status is not None:
                for _ in range(10):
                    if not group_processes(process.pid):
                        break
                    time.sleep(POLL_SECONDS)
                else:
                    reason = "job exited with processes still running"
                break
            time.sleep(POLL_SECONDS)
    except (InterruptedError, OSError, RuntimeError, subprocess.SubprocessError) as error:
        reason = str(error)
    finally:
        if reason or process.poll() is None:
            try:
                stop_group(process.pid)
            except OSError as error:
                reason = f"{reason or 'job cleanup failed'} ({error})"
        process.wait()
        print(f"Peak job RSS: {peak_group / 1024:.1f} MiB. "
              f"Peak process RSS: {peak_process[0] / 1024:.1f} MiB "
              f"(PID {peak_process[1]} {peak_process[2]}). "
              f"Peak swap: {peak_swap:.2f} MiB.", flush=True)

    if reason:
        print(f"Norn job stopped: {reason}", file=sys.stderr)
        return 125
    return status if status >= 0 else 128 - status


def main(command):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--job-seconds", type=int, default=JOB_SECONDS)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args(command)
    if not args.command or args.job_seconds <= 0:
        parser.error("a command and a positive job limit are required")
    lock_path = f"/tmp/norn-jobs-{os.getuid()}.lock"
    fd = os.open(lock_path, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, "r+") as lock:
        if os.fstat(lock.fileno()).st_uid != os.getuid():
            raise SystemExit(f"Norn lock has an unexpected owner: {lock_path}")
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit("Another Norn build or suite holds the machine lock")
        for signum in (signal.SIGINT, signal.SIGTERM):
            signal.signal(signum, interrupt)
        return supervise(args.command, job_seconds=args.job_seconds)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
