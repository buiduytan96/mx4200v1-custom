import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import wd_harness as wh  # noqa: E402


IS_POSIX = os.name == "posix"
TMP_ROOT = "/tmp"


def find_posix_shell():
    override = os.environ.get("WD_TEST_SH")
    if override:
        return shlex.split(override)
    if not IS_POSIX:
        return None
    busybox = shutil.which("busybox")
    if busybox:
        probe = subprocess.run(
            [busybox, "sh", "-c", "exit 0"],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if probe.returncode == 0:
            return [busybox, "sh"]
    sh = shutil.which("sh")
    if sh:
        return [sh]
    return None


POSIX_SHELL = find_posix_shell() if IS_POSIX else None


def make_cfg(**overrides):
    base = dict(
        remote_dir="/tmp/wd-safe-mock",
        param_path="/sys/module/example/parameters/value",
        safe_value="200",
        timeout_s=3.0,
        arm_wait_s=0.05,
        guard_poll_s=0.005,
        restore_attempts=3,
        restore_delay_s=0.0,
    )
    base.update(overrides)
    return wh.HarnessConfig(**base)


def new_tmp_path(tag):
    return Path(TMP_ROOT) / ("logtimer-%s-%d-%s" % (tag, os.getpid(), os.urandom(4).hex()))


class _SandboxSshBackend(wh.SshBackend):
    """Offline-only test backend; permits sandbox param path."""

    _sandbox_for_tests = True


class HarnessLogicTests(unittest.TestCase):
    def test_arm_requires_safe_baseline_without_touching_param(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg, initial_param="1000")
        with self.assertRaises(wh.SafetyAbort) as cm:
            with wh.WatchdogSession(m, cfg):
                self.fail("session must not open on unsafe baseline")
        self.assertIn("baseline", str(cm.exception))
        self.assertFalse(m.launched)
        self.assertEqual(m.param, "1000")
        self.assertEqual(m.write_values, [])
        with self.assertRaises(ValueError):
            wh.HarnessConfig(remote_dir="/tmp/ok", param_path="/sys/example/value", safe_value="1000")
        with self.assertRaises(ValueError):
            wh.HarnessConfig(remote_dir="/tmp/ok", param_path="/sys/example/value", timeout_s=0)
        for bad_token in ("deadbeef", "ABCDEF0123456789", "0123456789abcde\n", "zzzzzzzzzzzzzzzz"):
            with self.subTest(bad_token=bad_token):
                with self.assertRaises(ValueError):
                    wh.validate_token(bad_token)
        with self.assertRaises(ValueError):
            wh.launch_watchdog_script("/tmp/wd", "/sys/example/value", "bad", 3, "200")
        with self.assertRaises(ValueError):
            m.write_param("1500")

    def test_interleaved_heartbeat_keeps_guard_armed_past_timeout(self):
        cfg = make_cfg(timeout_s=3.0)
        m = wh.MockBackend(cfg)
        with wh.WatchdogSession(m, cfg) as s:
            s.set_param("1000")
            self.assertEqual(m.param, "1000")
            with s.window("arm01_A_idle", expect="1000"):
                for _ in range(6):
                    m.tick(1.0)
                    s.heartbeat()
                    self.assertIsNone(s.guard_problem())
                self.assertGreater(m.now - m.launch_time, cfg.timeout_s)
                self.assertEqual(m.param, "1000")
            self.assertTrue(m.watchdog_alive)
            self.assertEqual(m.restore_trigger_count, 0)
        self.assertEqual(m.param, "200")
        self.assertFalse(m.watchdog_alive)
        self.assertGreaterEqual(m.stop_calls, 1)
        self.assertEqual(m.cleanup_calls, 1)

    def test_guard_checked_before_every_change_and_after_window(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        with wh.WatchdogSession(m, cfg) as s:
            before_invalid = len(m.write_values)
            for bad in ("0", "300", "999", "2000", "1000\n", " 1000", "01000"):
                with self.assertRaises(ValueError):
                    s.set_param(bad)
            self.assertEqual(len(m.write_values), before_invalid)
            start = len(m.events)
            s.set_param("1000")
            with s.window("w1", expect="1000"):
                s.heartbeat()
            seg = [e["kind"] for e in m.events[start:]]
            self.assertIn("write", seg)
            seen_inspect = False
            for kind in seg:
                if kind == "inspect":
                    seen_inspect = True
                elif kind in ("hb", "write"):
                    self.assertTrue(seen_inspect, "change without guard check before it: %r" % (seg,))
                    seen_inspect = False
            self.assertTrue(seen_inspect, "no guard check after last change: %r" % (seg,))
            self.assertGreaterEqual(seg.count("inspect"), 6)
        self.assertTrue(all(e.get("guarded", True) for e in m.events if e["kind"] in ("hb", "write")))

    def test_watchdog_crash_before_change_aborts_and_restores_baseline(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        with self.assertRaises(wh.GuardLost) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                s.set_param("1000")
                m.crash_watchdog()
                s.set_param("1000")
                self.fail("guard loss must abort before change")
        self.assertEqual(cm.exception.reason, "not_alive")
        self.assertEqual(m.write_values, ["1000", "200"])
        self.assertEqual(m.param, "200")
        self.assertEqual(m.cleanup_calls, 1)
        self.assertGreaterEqual(m.stop_calls, 1)

    def test_atomic_heartbeat_failure_aborts_and_restores_baseline(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        with self.assertRaises(wh.HeartbeatError):
            with wh.WatchdogSession(m, cfg) as s:
                s.set_param("1000")
                m.heartbeat_failures_remaining = 1
                s.heartbeat()
        self.assertEqual(m.param, "200")
        self.assertFalse(m.watchdog_alive)
        self.assertEqual(m.cleanup_calls, 1)

    def test_timeout_expiry_fail_safe_restores_safe_then_session_aborts(self):
        cfg = make_cfg(timeout_s=3.0)
        m = wh.MockBackend(cfg)
        with self.assertRaises(wh.GuardLost) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                s.set_param("1000")
                m.tick(3.1)
                self.assertEqual(m.param, "200")
                self.assertFalse(m.watchdog_alive)
                self.assertEqual(m.last_restore_reason, "hb_expired")
                s.heartbeat()
        self.assertEqual(cm.exception.reason, "armed_missing")
        self.assertEqual(m.param, "200")
        self.assertIn("restored_200", "\n".join(m.restore_log))

    def test_corrupt_truncated_missing_and_future_heartbeat_fail_safe(self):
        cases = [
            (None, "hb_missing_or_corrupt"),
            ("", "hb_missing_or_corrupt"),
            ("12.", "hb_missing_or_corrupt"),
            (".5", "hb_missing_or_corrupt"),
            ("1.2.3", "hb_missing_or_corrupt"),
            ("abc", "hb_missing_or_corrupt"),
            ("12 34", "hb_missing_or_corrupt"),
            ("12\n34", "hb_multiline"),
            ("9999.0", "hb_future"),
        ]
        for raw, expected_reason in cases:
            with self.subTest(raw=raw):
                cfg = make_cfg(timeout_s=3.0)
                m = wh.MockBackend(cfg)
                with self.assertRaises(wh.GuardLost):
                    with wh.WatchdogSession(m, cfg) as s:
                        s.set_param("1000")
                        m.set_heartbeat_raw(raw)
                        m.tick(0.01)
                        self.assertEqual(m.param, "200")
                        self.assertEqual(m.last_restore_reason, expected_reason)
                        self.assertFalse(m.watchdog_alive)
                        s.heartbeat()
                self.assertEqual(m.param, "200")
                self.assertEqual(m.cleanup_calls, 1)

    def test_guard_rejects_wrong_process_or_armed_state(self):
        cases = {
            "cmdline_mismatch": lambda m: m.process.update(cmdline="sh /tmp/other/watchdog.sh"),
            "start_mismatch": lambda m: m.process.update(start="999999"),
            "token_mismatch": lambda m: m.armed.update(token="deadbeef"),
            "timeout_mismatch": lambda m: m.armed.update(timeout="99"),
            "safe_mismatch": lambda m: m.armed.update(safe="1000"),
            "zombie": lambda m: m.process.update(state="Z"),
            "stop_present": lambda m: setattr(m, "stop_present", True),
            "armed_missing": lambda m: setattr(m, "armed", None),
            "pid_mismatch": lambda m: setattr(m, "pidfile_pid", 777777),
        }
        cases["owner_token_mismatch"] = lambda m: setattr(m, "token_file", "0" * 16)
        expected_reason = {"owner_token_mismatch": "token_mismatch"}
        for reason, mutate in cases.items():
            with self.subTest(reason=reason):
                cfg = make_cfg()
                m = wh.MockBackend(cfg)
                with self.assertRaises(wh.GuardLost) as cm:
                    with wh.WatchdogSession(m, cfg) as s:
                        s.set_param("1000")
                        mutate(m)
                        s.check_guard("guard_test")
                self.assertEqual(cm.exception.reason, expected_reason.get(reason, reason))
                self.assertEqual(m.param, "200")

    def test_arm_failure_on_bad_guard_restores_and_stops(self):
        cfg = make_cfg(arm_wait_s=0.03, guard_poll_s=0.005)
        m = wh.MockBackend(cfg, break_arming=True)
        with self.assertRaises(wh.GuardLost) as cm:
            with wh.WatchdogSession(m, cfg):
                self.fail("must not enter")
        self.assertEqual(cm.exception.stage, "arm")
        self.assertEqual(m.param, "200")
        self.assertEqual(m.write_values, [])
        self.assertGreaterEqual(m.stop_calls, 1)
        self.assertEqual(m.cleanup_calls, 1)

    def test_action_exception_and_keyboard_interrupt_restore_in_finally(self):
        for exc in (RuntimeError("boom"), KeyboardInterrupt("ctrl-c")):
            with self.subTest(exc=type(exc).__name__):
                cfg = make_cfg()
                m = wh.MockBackend(cfg)
                with self.assertRaises(type(exc)):
                    with wh.WatchdogSession(m, cfg) as s:
                        s.set_param("1000")
                        with s.window("win", expect="1000"):
                            raise exc
                self.assertEqual(m.param, "200")
                self.assertFalse(m.watchdog_alive)
                self.assertEqual(m.cleanup_calls, 1)

    def test_signal_handler_aborts_restores_and_is_uninstalled(self):
        if not hasattr(signal, "SIGTERM"):
            self.skipTest("SIGTERM unavailable")
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        old = signal.getsignal(signal.SIGTERM)
        with self.assertRaises(wh.SessionInterrupted) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                s.set_param("1000")
                handler = signal.getsignal(signal.SIGTERM)
                self.assertIsNot(handler, old)
                handler(signal.SIGTERM, None)
        self.assertEqual(cm.exception.signum, signal.SIGTERM)
        self.assertEqual(m.param, "200")
        self.assertFalse(m.watchdog_alive)
        self.assertEqual(signal.getsignal(signal.SIGTERM), old)

    def test_baseline_restore_retries_transient_failure(self):
        cfg = make_cfg(restore_attempts=3)
        m = wh.MockBackend(cfg)
        m.restore_failures_remaining = 1
        with wh.WatchdogSession(m, cfg) as s:
            s.set_param("1000")
        self.assertEqual(m.param, "200")
        self.assertFalse(m.watchdog_alive)
        self.assertEqual(s.restore_attempts_used, 2)

    def test_baseline_restore_failure_leaves_guard_active_to_self_restore(self):
        cfg = make_cfg(timeout_s=3.0, restore_attempts=2)
        m = wh.MockBackend(cfg)
        m.restore_failures_remaining = 99
        with self.assertRaises(wh.BaselineRestoreError) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                s.set_param("1000")
                m.put_foreign_file("sentinel.txt", "keep")
                saved_token = s.token
        msg = str(cm.exception)
        self.assertIn("watchdog may still be active", msg)
        self.assertIn("heartbeat stopped", msg)
        self.assertIn("stop/cleanup skipped", msg)
        self.assertEqual(m.param, "1000")
        self.assertTrue(m.watchdog_alive)
        self.assertIsNotNone(m.armed)
        self.assertEqual(m.stop_calls, 0)
        self.assertEqual(m.cleanup_calls, 0)
        self.assertEqual(m.stop_refusals, 0)
        self.assertEqual(m.cleanup_refusals, 0)
        self.assertEqual(m.foreign_files.get("sentinel.txt"), "keep")
        self.assertTrue(m.session_dir_exists)
        hb_events = sum(1 for e in m.events if e["kind"] == "hb")
        m.tick(3.1)
        self.assertEqual(m.param, "200")
        self.assertFalse(m.watchdog_alive)
        self.assertIsNone(m.armed)
        self.assertEqual(m.stop_calls, 0)
        self.assertEqual(m.cleanup_calls, 0)
        self.assertEqual(sum(1 for e in m.events if e["kind"] == "hb"), hb_events)
        self.assertIn("restored_200", "\n".join(m.restore_log))
        self.assertEqual(m.foreign_files.get("sentinel.txt"), "keep")
        self.assertTrue(m.session_dir_exists)
        self.assertEqual(saved_token, m.token_file)

    def test_runtime_backend_lock_and_safe_session_script_guards(self):
        self.assertEqual(wh.RUNTIME_PARAM_PATH, "/sys/module/nss_wifi_drv/parameters/log_poll_us")
        calls = []

        def runner(script, timeout):
            calls.append(script)
            return {"rc": 0, "out": "", "err": ""}

        with self.assertRaises(ValueError):
            wh.SshBackend(runner, make_cfg(param_path="/sys/module/example/parameters/value"))
        real_cfg = make_cfg(param_path=wh.RUNTIME_PARAM_PATH)
        wh.SshBackend(runner, real_cfg)
        self.assertEqual(calls, [])
        for bad in (
            "/",
            "/tmp",
            "/tmp/",
            "/tmp/.",
            "/tmp/..",
            "/tmp/../x",
            "/tmp/a.b",
            "/tmp/a b",
            "/tmp/a/b",
            "tmp/abc",
            "/var/tmp/abc",
            "/tmp//abc",
            "/tmp/abc\n",
            "/tmp/" + "a" * 65,
        ):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    wh.HarnessConfig(remote_dir=bad, param_path="/sys/module/example/parameters/value")
        safe_dir = "/tmp/logtimer-abc_123"
        safe_param = "/sys/module/example/parameters/value"
        token = "0123456789abcdef"
        script = wh.watchdog_script(remote_dir=safe_dir, param_path=safe_param, poll_s="1")
        self.assertNotIn("sleep 0.", script)
        self.assertIn('sleep "$POLL_S"', script)
        with self.assertRaises(ValueError):
            wh.watchdog_script(remote_dir=safe_dir, param_path=safe_param, poll_s="0.2")
        launch = wh.launch_watchdog_script(safe_dir, safe_param, token, 3, "200")
        stop = wh.stop_watchdog_script(safe_dir, token)
        cleanup = wh.cleanup_script(safe_dir, token)
        banned_recursive = "rm " + "-rf"
        banned_rm_r = "rm " + "-r"
        banned_mkdir_parents = "mkdir " + "-p"
        for text in (script, launch, stop, cleanup):
            self.assertNotIn(banned_recursive, text)
            self.assertNotIn(banned_rm_r, text)
            self.assertNotIn(banned_mkdir_parents, text)
            self.assertNotRegex(text, r"sleep\s+0\.")
        self.assertIn("umask 077", launch)
        self.assertIn('mkdir "$D"', launch)
        self.assertIn("rmdir", cleanup)

    def test_cleanup_ownership_and_foreign_sentinel(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        good_token = None
        with self.assertRaises(wh.GuardLost) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                s.set_param("1000")
                m.put_foreign_file("sentinel.txt", "keep")
                good_token = s.token
                self.assertFalse(m.cleanup("0" * 16))
                self.assertFalse(m.stop_watchdog("0" * 16))
                self.assertFalse(m.cleanup(good_token))
                self.assertTrue(m.watchdog_alive)
                self.assertEqual(m.foreign_files.get("sentinel.txt"), "keep")
                m.token_file = "0" * 16
                s.check_guard("owner_test")
        self.assertEqual(cm.exception.reason, "token_mismatch")
        self.assertEqual(m.param, "200")
        self.assertTrue(m.watchdog_alive)
        self.assertEqual(m.foreign_files.get("sentinel.txt"), "keep")
        self.assertGreater(m.cleanup_refusals, 0)
        self.assertGreater(m.stop_refusals, 0)
        m.token_file = good_token
        self.assertTrue(m.stop_watchdog(good_token))
        self.assertTrue(m.cleanup(good_token))
        self.assertEqual(m.foreign_files.get("sentinel.txt"), "keep")
        self.assertTrue(m.session_dir_exists)
        self.assertFalse(m.watchdog_alive)


    def test_launch_or_guard_failure_before_write_makes_zero_host_writes(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg, break_arming=True)
        with self.assertRaises(wh.GuardLost):
            with wh.WatchdogSession(m, cfg):
                self.fail("arm must fail")
        self.assertEqual(m.write_values, [])
        self.assertEqual(m.param, "200")

        m2 = wh.MockBackend(cfg)
        with self.assertRaises(wh.GuardLost):
            with wh.WatchdogSession(m2, cfg) as s:
                m2.crash_watchdog()
                s.set_param("1000")
        self.assertEqual(m2.write_values, [])
        self.assertEqual(m2.param, "200")
        self.assertEqual(m2.stop_calls, 1)
        self.assertEqual(m2.cleanup_calls, 1)

    def test_stop_failure_skips_cleanup(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        token = None
        with self.assertRaises(wh.CloseError) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                token = s.token
                s.set_param("1000")
                m.stop_failures_remaining = 1
        self.assertIn("cleanup skipped", str(cm.exception))
        self.assertIn("guard may still be active", str(cm.exception))
        self.assertEqual(m.param, "200")
        self.assertTrue(m.watchdog_alive)
        self.assertEqual(m.stop_calls, 0)
        self.assertEqual(m.cleanup_calls, 0)
        self.assertGreater(m.stop_refusals, 0)
        self.assertTrue(m.session_dir_exists)
        self.assertTrue(m.stop_watchdog(token))
        self.assertTrue(m.cleanup(token))

    def test_post_write_error_still_restores_baseline_and_cleans_up(self):
        cfg = make_cfg()
        m = wh.MockBackend(cfg)
        with self.assertRaises(wh.SafetyAbort) as cm:
            with wh.WatchdogSession(m, cfg) as s:
                m.post_write_error_remaining = 1
                s.set_param("1000")
        self.assertIn("param write failed", str(cm.exception))
        self.assertEqual(m.param, "200")
        self.assertEqual(m.write_values, ["1000", "200"])
        self.assertGreaterEqual(m.stop_calls, 1)
        self.assertEqual(m.cleanup_calls, 1)
        self.assertFalse(m.watchdog_alive)


@unittest.skipUnless(IS_POSIX and POSIX_SHELL, "POSIX sh required for shell mock tests")
class ShellMockTests(unittest.TestCase):
    shell = POSIX_SHELL or []

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="wd-safe-shell-", dir=TMP_ROOT))
        self.extra = []

    def tearDown(self):
        for item in self.extra:
            self._remove(item)
        self._remove(self.tmp)

    def _remove(self, item):
        item = Path(item)
        if item.is_symlink() or item.is_file():
            item.unlink(missing_ok=True)
        elif item.exists():
            shutil.rmtree(item, ignore_errors=True)

    def write(self, name, text):
        target = self.tmp / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(text.encode("utf-8"))
        return target

    def _new_session_dir(self):
        work = new_tmp_path("case")
        self.extra.append(work)
        work.mkdir(mode=0o700)
        return work

    def test_atomic_heartbeat_concurrent_reader_never_sees_empty_or_corrupt(self):
        uptime = self.write("uptime", "123.45 999.00\n")
        hb = self.tmp / "hb"
        fn = wh.atomic_hb_function(str(hb), uptime_path=str(uptime))
        script = """set -u
HB='%s'
UPTIME='%s'
%s
write_hb || exit 2
( i=0; while [ "$i" -lt 60 ]; do write_hb || exit 3; i=$((i+1)); done ) &
w=$!
bad=0; reads=0
while kill -0 "$w" 2>/dev/null; do
  v=$(cat "$HB" 2>/dev/null) || v=""
  case "$v" in
    ''|*[!0-9.]*|*.*.*|.*|*.) bad=$((bad+1));;
  esac
  reads=$((reads+1))
done
wait "$w"
wrc=$?
left=$(ls "$HB".*.tmp 2>/dev/null | wc -l)
echo "READS=$reads BAD=$bad WRC=$wrc LEFT=$left"
[ "$wrc" -eq 0 ] && [ "$bad" -eq 0 ] && [ "$left" -eq 0 ]
""" % (str(hb), str(uptime), fn)
        r = subprocess.run(self.shell + ["-c", script], capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        m = re.search(r"READS=(\d+) BAD=(\d+) WRC=(\d+) LEFT=(\d+)", r.stdout)
        self.assertIsNotNone(m, r.stdout + r.stderr)
        self.assertGreater(int(m.group(1)), 0)
        self.assertEqual(int(m.group(2)), 0)
        self.assertEqual(int(m.group(3)), 0)
        self.assertEqual(int(m.group(4)), 0)

    def _run_watchdog(self, hb_text, hb_present=True, timeout_s="3", precreate_stop=False):
        work = self._new_session_dir()
        param = work / "param"
        param.write_text("1000\n", encoding="utf-8")
        uptime = self.write("uptime-%s" % work.name, "100.0 0.0\n")
        script = wh.watchdog_script(
            remote_dir=str(work),
            param_path=str(param),
            uptime_path=str(uptime),
            poll_s="1",
        )
        wd = work / "watchdog.sh"
        wd.write_bytes(script.encode("utf-8"))
        (work / "wd.conf").write_bytes(
            ("token=0123456789abcdef\ntimeout=%s\nsafe=200\n" % timeout_s).encode("utf-8")
        )
        if hb_present:
            (work / "hb").write_bytes(hb_text.encode("utf-8"))
        if precreate_stop:
            (work / "stop").write_bytes(b"1\n")
        r = subprocess.run(self.shell + [str(wd)], capture_output=True, text=True, timeout=15)
        log_path = work / "restore.log"
        log = log_path.read_text(encoding="utf-8", errors="replace") if log_path.exists() else ""
        return r, param.read_text(encoding="utf-8").strip(), log, work

    def test_watchdog_fail_safe_on_expiry_corrupt_truncated_missing_future(self):
        cases = [
            ("90.0\n", True, "hb_expired"),
            ("", True, "hb_missing_or_corrupt"),
            ("12.\n", True, "hb_missing_or_corrupt"),
            ("abc\n", True, "hb_missing_or_corrupt"),
            ("100.0\n99.0\n", True, "hb_multiline"),
            ("200.0\n", True, "hb_future"),
            ("", False, "hb_missing_or_corrupt"),
        ]
        for hb_text, present, reason in cases:
            with self.subTest(reason=reason, hb=hb_text):
                r, param, log, work = self._run_watchdog(hb_text, hb_present=present)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertEqual(param, "200")
                self.assertIn("restored_200", log)
                self.assertIn("reason=" + reason, log)
                self.assertFalse((work / "armed").exists())

    def test_watchdog_stop_exits_without_restore_and_removes_armed(self):
        r, param, log, work = self._run_watchdog(
            "100.0\n", timeout_s="3", precreate_stop=True
        )
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(param, "1000")
        self.assertEqual(log, "")
        self.assertFalse((work / "armed").exists())


@unittest.skipUnless(IS_POSIX and POSIX_SHELL, "POSIX sh required for local shell sandbox")
class LocalShellBackendTests(unittest.TestCase):
    shell = POSIX_SHELL or []

    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="wd-safe-local-", dir=TMP_ROOT))
        self.param = self.root / "param"
        self.param.write_text("200\n", encoding="utf-8")
        self.paths = [self.root]
        self.scripts = []

    def tearDown(self):
        for item in reversed(self.paths):
            self._remove(item)

    def _remove(self, item):
        item = Path(item)
        if item.is_symlink() or item.is_file():
            item.unlink(missing_ok=True)
        elif item.exists():
            shutil.rmtree(item, ignore_errors=True)

    def _new_session_dir(self):
        session_dir = new_tmp_path("live")
        self.paths.append(session_dir)
        return session_dir

    def _backend(self, session_dir=None, **cfg_overrides):
        if session_dir is None:
            session_dir = self._new_session_dir()
        cfg = make_cfg(
            remote_dir=str(session_dir),
            param_path=str(self.param),
            arm_wait_s=2.0,
            guard_poll_s=0.05,
            restore_delay_s=0.05,
            **cfg_overrides,
        )

        self.scripts = []

        def runner(script, timeout):
            self.scripts.append(script)
            r = subprocess.run(
                self.shell + ["-s"],
                input=script,
                capture_output=True,
                text=True,
                encoding="utf-8",
                timeout=timeout,
            )
            return {"rc": r.returncode, "out": r.stdout, "err": r.stderr}

        return cfg, _SandboxSshBackend(runner, cfg, use_setsid=False, poll_s="1")

    def test_local_sandbox_heartbeats_interleaved_and_baseline_restore(self):
        cfg, backend = self._backend(timeout_s=2.0)
        session_dir = Path(cfg.remote_dir)
        with wh.WatchdogSession(backend, cfg) as s:
            s.set_param("1000")
            with s.window("local", expect="1000"):
                for _ in range(5):
                    time.sleep(0.45)
                    s.heartbeat()
                self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "1000")
            self.assertIsNone(s.guard_problem())
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
        self.assertFalse(session_dir.exists())

    def test_local_sandbox_expiry_fail_safe_restores_and_guard_aborts(self):
        cfg, backend = self._backend(timeout_s=0.6)
        session_dir = Path(cfg.remote_dir)
        with self.assertRaises(wh.GuardLost):
            with wh.WatchdogSession(backend, cfg) as s:
                s.set_param("1000")
                time.sleep(2.0)
                self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
                s.heartbeat()
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
        self.assertFalse(session_dir.exists())

    def test_existing_dir_and_symlink_preserved_on_launch_failure(self):
        sibling = new_tmp_path("sibling")
        self.paths.append(sibling)
        sibling.write_text("keep-sibling", encoding="utf-8")

        existing = self._new_session_dir()
        existing.mkdir(mode=0o700)
        sentinel = existing / "sentinel.txt"
        sentinel.write_text("keep-existing", encoding="utf-8")
        cfg, backend = self._backend(session_dir=existing)
        with self.assertRaises(wh.SafetyAbort):
            with wh.WatchdogSession(backend, cfg):
                self.fail("existing session dir must not be reused")
        self.assertEqual(sentinel.read_text(encoding="utf-8"), "keep-existing")
        self.assertTrue(existing.is_dir())
        self.assertFalse((existing / "token").exists())
        self.assertFalse((existing / "stop").exists())
        self.assertFalse(any("PARAM_BEFORE=" in sc for sc in self.scripts))
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
        self.assertEqual(sibling.read_text(encoding="utf-8"), "keep-sibling")

        target = self._new_session_dir()
        target.mkdir(mode=0o700)
        target_sentinel = target / "sentinel.txt"
        target_sentinel.write_text("keep-target", encoding="utf-8")
        link = self._new_session_dir()
        os.symlink(target, link)
        cfg2, backend2 = self._backend(session_dir=link)
        with self.assertRaises(wh.SafetyAbort):
            with wh.WatchdogSession(backend2, cfg2):
                self.fail("symlink session dir must not be reused")
        self.assertTrue(link.is_symlink())
        self.assertEqual(target_sentinel.read_text(encoding="utf-8"), "keep-target")
        self.assertFalse((target / "token").exists())
        self.assertFalse((target / "stop").exists())
        self.assertFalse(any("PARAM_BEFORE=" in sc for sc in self.scripts))
        self.assertEqual(sibling.read_text(encoding="utf-8"), "keep-sibling")

    def test_cleanup_preserves_foreign_sentinel_and_directory(self):
        for raise_error in (False, True):
            with self.subTest(raise_error=raise_error):
                session_dir = self._new_session_dir()
                cfg, backend = self._backend(session_dir=session_dir)
                if raise_error:
                    with self.assertRaises(RuntimeError):
                        with wh.WatchdogSession(backend, cfg) as s:
                            s.set_param("1000")
                            (session_dir / "foreign.txt").write_text("keep-foreign", encoding="utf-8")
                            raise RuntimeError("boom")
                else:
                    with wh.WatchdogSession(backend, cfg) as s:
                        s.set_param("1000")
                        (session_dir / "foreign.txt").write_text("keep-foreign", encoding="utf-8")
                self.assertEqual((session_dir / "foreign.txt").read_text(encoding="utf-8"), "keep-foreign")
                self.assertTrue(session_dir.is_dir())
                for own_name in (
                    "token", "wd.conf", "watchdog.sh", "hb", "armed", "watchdog.pid",
                    "stop", "watchdog.out", "watchdog.err", "restore.log",
                ):
                    self.assertFalse((session_dir / own_name).exists(), own_name)
                self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")

    def test_cleanup_refuses_live_watchdog_and_wrong_token(self):
        cfg, backend = self._backend(timeout_s=3.0)
        session_dir = Path(cfg.remote_dir)
        with wh.WatchdogSession(backend, cfg) as s:
            s.set_param("1000")
            rc, out, err = backend._run(wh.cleanup_script(cfg.remote_dir, "0" * 16), 15)
            self.assertEqual(rc, 0, out + err)
            self.assertIn("CLEANUP_REFUSED=token_mismatch", out)
            self.assertIn("CLEANUP_OK=no", out)
            rc, out, err = backend._run(wh.cleanup_script(cfg.remote_dir, s.token), 15)
            self.assertEqual(rc, 0, out + err)
            self.assertIn("CLEANUP_REFUSED=watchdog_active", out)
            self.assertIn("CLEANUP_OK=no", out)
            for own in ("token", "armed", "watchdog.sh", "wd.conf"):
                self.assertTrue((session_dir / own).exists(), own)
            self.assertIsNone(s.guard_problem())
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
        self.assertFalse(session_dir.exists())

    def test_failed_launch_does_not_touch_other_session_guard(self):
        session_dir = self._new_session_dir()
        cfg_a, backend_a = self._backend(session_dir=session_dir, timeout_s=3.0)
        with wh.WatchdogSession(backend_a, cfg_a) as session_a:
            (session_dir / "foreign.txt").write_text("keep-shared", encoding="utf-8")
            cfg_b, backend_b = self._backend(session_dir=session_dir, timeout_s=3.0)
            with self.assertRaises(wh.SafetyAbort):
                with wh.WatchdogSession(backend_b, cfg_b):
                    self.fail("second launch must not reuse session dir")
            self.assertIsNone(session_a.guard_problem())
            self.assertTrue((session_dir / "foreign.txt").is_file())
            self.assertTrue((session_dir / "token").is_file())
            self.assertTrue((session_dir / "armed").is_file())
            self.assertFalse((session_dir / "stop").exists())
            session_a.set_param("1000")
            self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "1000")
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
        self.assertEqual((session_dir / "foreign.txt").read_text(encoding="utf-8"), "keep-shared")
        self.assertTrue(session_dir.is_dir())


    def test_sandbox_restore_failure_leaves_guard_to_self_restore(self):
        session_dir = self._new_session_dir()
        cfg = make_cfg(
            remote_dir=str(session_dir),
            param_path=str(self.param),
            arm_wait_s=2.0,
            guard_poll_s=0.05,
            restore_attempts=2,
            restore_delay_s=0.05,
            timeout_s=2.0,
        )
        state = {"fail_restore": False}

        def runner(script, timeout):
            if state["fail_restore"] and "PARAM_BEFORE=" in script and "V=200" in script:
                return {"rc": 1, "out": "", "err": "injected restore failure"}
            r = subprocess.run(
                self.shell + ["-s"],
                input=script,
                capture_output=True,
                text=True,
                encoding="utf-8",
                timeout=timeout,
            )
            return {"rc": r.returncode, "out": r.stdout, "err": r.stderr}

        backend = _SandboxSshBackend(runner, cfg, use_setsid=False, poll_s="1")
        token = None
        with self.assertRaises(wh.BaselineRestoreError) as cm:
            with wh.WatchdogSession(backend, cfg) as s:
                token = s.token
                s.set_param("1000")
                state["fail_restore"] = True
                raise RuntimeError("body failure before host restore")
        self.assertIn("watchdog may still be active", str(cm.exception))
        self.assertIn("stop/cleanup skipped", str(cm.exception))
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "1000")
        self.assertTrue(session_dir.is_dir())
        self.assertTrue((session_dir / "token").is_file())
        self.assertTrue((session_dir / "watchdog.sh").is_file())
        self.assertTrue((session_dir / "armed").is_file())
        self.assertFalse((session_dir / "stop").exists())
        snap = backend.inspect_guard(token)
        self.assertEqual(snap.get("OWNER_TOKEN_MATCH"), "yes")
        self.assertEqual(snap.get("PID_ALIVE"), "yes")
        deadline = time.monotonic() + 8.0
        while time.monotonic() < deadline:
            if self.param.read_text(encoding="utf-8").strip() == "200":
                break
            time.sleep(0.2)
        self.assertEqual(self.param.read_text(encoding="utf-8").strip(), "200")
        deadline_armed = time.monotonic() + 2.0
        while (session_dir / "armed").exists() and time.monotonic() < deadline_armed:
            time.sleep(0.05)
        self.assertFalse((session_dir / "armed").exists())
        self.assertIn(
            "restored_200",
            (session_dir / "restore.log").read_text(encoding="utf-8", errors="replace"),
        )
        self.assertTrue(session_dir.is_dir())
        self.assertTrue((session_dir / "token").is_file())
        self.assertFalse((session_dir / "stop").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
