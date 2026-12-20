# logtimer host harness

Reusable host-only guard for log-timer parameter experiments. This directory is not firmware. It has no network, address, credential, deployment, or machine-specific path code; all I/O goes through the caller's existing runner.

## Files

- `wd_harness.py`: `HarnessConfig`, `SshBackend`, `MockBackend`, `WatchdogSession`, validation helpers.
- `test_wd_harness.py`: 28 offline cases (18 original + 10 review cases).

## Safety contract

- Baseline must read exactly `200`; anything else aborts before launch or writes. Only `200` and `1000` can be written.
- `remote_dir` is a fresh session directory of the form `/tmp/<safe-name>`: root, `/tmp` itself, dots, nested paths, existing directories, and symlinks are rejected. Launch uses `umask 077` and exclusive `mkdir "$D"` without creating parents, and never reuses a directory.
- No recursive delete exists in any emitted script. Cleanup verifies the session `token` file matches this session and that no watchdog process for this session is active, removes only the fixed session file list, then `rmdir`s the directory. Foreign files are kept, so the directory remains.
- Heartbeat writes an adjacent temp file, then renames; corrupt, missing, truncated, future, or stale heartbeats make the watchdog restore `200`, verify readback, and exit.
- Before every change and after every window the guard checks directory/token ownership, live PID, starttime, cmdline, armed token, timeout, safe value, and stop marker.
- Guard loss aborts. `may_have_written` is set immediately before the real `write_param`; a failed launch/arm/guard before any write performs zero host writes. If restore cannot confirm `200`, the error says the watchdog may still be active: heartbeat stops, stop/cleanup are skipped so it can self-restore. If stop fails, cleanup is skipped. Otherwise ownership-checked stop and cleanup run in `finally`.
- A real `SshBackend` is locked to `/sys/module/nss_wifi_drv/parameters/log_poll_us`; only offline tests use `MockBackend` or the test-only sandbox subclass.
- All emitted shell sleeps use whole seconds (`poll_s` integer 1..60) for BusyBox `sleep` compatibility.

## Caller integration

```python
from wd_harness import HarnessConfig, RUNTIME_PARAM_PATH, SshBackend, WatchdogSession

cfg = HarnessConfig(
    remote_dir="/tmp/logtimer-<fresh-unique-name>",  # new session dir per attempt
    param_path=RUNTIME_PARAM_PATH,
    safe_value="200",
    timeout_s=15.0,
)
backend = SshBackend(caller_runner, cfg)             # runner(script, timeout) -> {"rc", "out", "err"}

with WatchdogSession(backend, cfg) as session:
    session.set_param("1000")                        # only 200 or 1000
    with session.window("window-1", expect="1000"):
        do_existing_experiment_step()
        session.heartbeat()                          # keep gap well below timeout_s
```

Use only `session.set_param()` for changes and `session.window()` around each measurement window. Do not call `backend.write_param()` directly during the experiment. Do not run live without separate approval and the existing preflight/backup procedure.

## Offline tests

```sh
cd scripts/mx4200v1-custom/host/logtimer
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest -v test_wd_harness
```

Pure Python stdlib only. Shell cases require a POSIX `sh` on Linux (prefers `busybox sh` when available, otherwise `sh`; `WD_TEST_SH` may select a shell). Without a POSIX shell, the 18 Python cases run and the 10 shell cases skip.