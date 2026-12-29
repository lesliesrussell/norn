"""Exercise the guard's stop decisions with lightweight processes."""
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import fcntl
import os
from pathlib import Path
import runpy
import signal
import subprocess
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

GUARD_PATH = Path(__file__).resolve().parents[1] / "tools" / "run-guarded.py"
supervise = runpy.run_path(str(GUARD_PATH))["supervise"]
guard = supervise.__globals__


class GuardLimits(unittest.TestCase):
    def assert_stopped(self, rows, times, swaps, expected, **limits):
        proc = Mock(pid=100)
        proc.poll.return_value = None
        clock = SimpleNamespace(monotonic=Mock(side_effect=times), sleep=Mock())
        err = StringIO()
        with patch.dict(guard, {"group_processes": Mock(return_value=rows),
                                "swap_mib": Mock(side_effect=swaps), "time": clock}):
            with patch.object(subprocess, "Popen", return_value=proc) as launch, \
                 patch.object(os, "killpg") as kill, \
                 redirect_stdout(StringIO()), redirect_stderr(err):
                self.assertEqual(supervise(["test-job"], **limits), 125)
        launch.assert_called_once_with(["test-job"], start_new_session=True)
        kill.assert_called_once_with(100, signal.SIGKILL)
        proc.wait.assert_called_once_with()
        self.assertIn(expected, err.getvalue())

    def test_lock_contention_prevents_launch(self):
        with patch.object(fcntl, "flock", side_effect=BlockingIOError()) as acquire, \
             patch.object(subprocess, "Popen") as launch:
            with self.assertRaisesRegex(SystemExit, "holds the machine lock"):
                guard["main"](["test-job"])
        self.assertEqual(acquire.call_args.args[1], fcntl.LOCK_EX | fcntl.LOCK_NB)
        launch.assert_not_called()

    def test_only_live_owned_processes_are_counted(self):
        owner = os.geteuid()
        rows = (f"101 100 {owner} S 1024 /tmp/active test\n"
                f"102 100 {owner} Z 2048 /tmp/finished-test\n"
                f"103 100 {owner + 1} S 4096 /tmp/system-helper\n"
                f"104 200 {owner} S 8192 /tmp/unrelated-test\n")
        with patch.object(subprocess, "check_output", return_value=rows):
            self.assertEqual(guard["group_processes"](100), [(1024, 101, "/tmp/active test")])

    def test_group_signal_permission_falls_back_to_owned_processes(self):
        with patch.dict(guard, {"group_processes": Mock(return_value=[(1024, 101, "/tmp/test")])}):
            with patch.object(os, "killpg", side_effect=PermissionError), patch.object(os, "kill") as kill:
                guard["stop_group"](100)
        kill.assert_called_once_with(101, signal.SIGKILL)

    def test_process_rss_limit(self):
        rows = [(guard["PROCESS_RSS_KIB"] + 1, 101, "/tmp/large-test")]
        self.assert_stopped(rows, [0, 0], [0], "memory limit crossed, largest process PID 101")

    def test_combined_rss_limit(self):
        rss = guard["JOB_RSS_KIB"] // 3 + 1
        rows = [(rss, pid, "/tmp/test") for pid in (101, 102, 103)]
        self.assert_stopped(rows, [0, 0], [0], "memory limit crossed, largest process PID 103")

    def test_direct_test_process_timeout(self):
        rows = [(1024, 100, "/tmp/stalled-test")]
        self.assert_stopped(rows, [0, 0, 180], [0, 0], "process exceeded 180 seconds: PID 100")

    def test_suite_timeout(self):
        rows = [(1024, 100, "(bash)")]
        self.assert_stopped(rows, [0, 0, 840], [0, 0], "job exceeded 840 seconds",
                            job_seconds=840)

    def test_suite_can_run_several_short_steps(self):
        command = ["bash", "-ec", "for i in 1 2 3 4 5; do sleep 0.2; done"]
        with patch.dict(guard, {"swap_mib": Mock(return_value=0),
                                "PROCESS_SECONDS": 0.5, "POLL_SECONDS": 0.02}), \
             redirect_stdout(StringIO()):
            self.assertEqual(supervise(command, job_seconds=5), 0)

    def test_fast_swap_growth(self):
        rows = [(1024, 101, "/tmp/test")]
        self.assert_stopped(rows, [0, 0, 5], [0, 0, 256],
                            "swap grew by at least 256 MiB, largest process PID 101")


if __name__ == "__main__":
    unittest.main()
