# JobSupervisor (TMN4133 System Programming)

A Linux process supervision tool written in C demonstrating process lifecycle management (`fork`, `execv`, `waitpid`) and signal handling (`sigaction`, `SIGCHLD`, `SIGINT`, `SIGSTOP`, `SIGCONT`, `SIGTERM`, `SIGKILL`).

**Repository:** `https://github.com/ZackTheGrumpy/TMN4133-GroupXX-JobSupervisor`

---

## Project Structure

- `supervisor.h` — Shared data structures, constants (`MAX_ACTIVE_JOBS = 4`, `MAX_JOBS = 64`), and module interfaces
- `main.c` — Argument parsing, interactive menu loop, and `--script` CLI interpreter
- `jobs.c` — Job table, `fork()`/`execv()` launch, `kill()` state transitions, `waitpid()` reaping, and graceful shutdown
- `signals.c` — `sigaction()` setup for `SIGCHLD` and `SIGINT` with an async-signal-safe self-pipe wakeup mechanism
- `logger.c` — Timestamped append-only logging to `jobs.log`
- `workload_backup.c` — Deterministic backup simulation (`./backup`)
- `workload_report.c` — Deterministic report simulation (`./report`)
- `demo.jobs` — Reproducible CLI script demonstrating the full job lifecycle
- `Makefile` — Build rules for `jobsupervisor`, `backup`, and `report`

---

## Build Instructions (Linux)

Compile all binaries with GCC (`-Wall -Wextra`):

```bash
make
```

Or compile directly without `make`:

```bash
gcc -Wall -Wextra -std=c11 -O2 -o jobsupervisor main.c jobs.c signals.c logger.c
gcc -Wall -Wextra -std=c11 -O2 -o backup workload_backup.c
gcc -Wall -Wextra -std=c11 -O2 -o report workload_report.c
```

To remove build artifacts:

```bash
make clean
```

---

## Usage

Run from the directory containing `jobsupervisor`, `backup`, `report`, and `demo.jobs`:

### 1. Interactive Menu Mode

```bash
./jobsupervisor
```

Menu options:
1. **Start job** — Prompts for workload name (`backup` or `report`)
2. **List jobs** — Displays Job ID, PID, workload, and current state/outcome
3. **Pause job** — Sends `SIGSTOP` to a running job
4. **Resume job** — Sends `SIGCONT` to a paused job
5. **Stop job** — Sends `SIGTERM` (and `SIGCONT` first if paused) to terminate a live job
6. **Exit** — Terminates remaining live jobs, reaps all children, and exits

### 2. CLI Script Mode

```bash
./jobsupervisor --script demo.jobs
```

#### Script Syntax

| Command | Description |
| :--- | :--- |
| `start <workload> [duration] [exit_code] [--ignore-term]` | Launch `backup` (default 5s, exit 0) or `report` (default 3s, exit 0) |
| `list` | Print all recorded jobs and their current states |
| `pause <job_id>` | Send `SIGSTOP` to a running job |
| `resume <job_id>` | Send `SIGCONT` to a paused job |
| `stop <job_id>` | Send `SIGTERM` to a live job (resuming first if paused) |
| `wait <seconds>` | Wait up to `<seconds>` while remaining responsive to `SIGCHLD` and `SIGINT` |
| `exit` | Stop all remaining live jobs, reap them, and exit |

- Blank lines and lines starting with `#` are ignored.
- **Invalid lines:** Malformed commands or unknown command names print an error to `stderr`, log an `ERROR` entry to `jobs.log`, and are **skipped** so the rest of the script continues.
- **End-of-file (EOF)** or **`Ctrl+C` (`SIGINT`)** triggers the same graceful shutdown as `exit`.

---

## Workloads & Testing Notes

- `backup`: Runs for 5 seconds by default and exits with `0`.
- `report`: Runs for 3 seconds by default and exits with `0` (useful for testing idle child reaping while the menu waits for input).
- Optional arguments for testing:
  - Non-zero exit (T2): `start report 2 1`
  - `SIGKILL` fallback (T5): `start backup 10 0 --ignore-term` (ignores `SIGTERM`; after the 2-second shutdown grace period, the supervisor sends `SIGKILL` and logs `KILL_FALLBACK`).

---

## Logging (`jobs.log`)

Events are appended to `jobs.log` in the current working directory across runs:

```text
2026-12-21 15:30:01 CLI  START         job=1 pid=4120 workload=backup
2026-12-21 15:30:01 CLI  PAUSE_REQ     job=1 pid=4120
2026-12-21 15:30:01 CLI  PAUSED        job=1 pid=4120
2026-12-21 15:30:02 CLI  RESUME_REQ    job=1 pid=4120
2026-12-21 15:30:02 CLI  RESUMED       job=1 pid=4120
2026-12-21 15:30:03 CLI  STOP_REQ      job=1 pid=4120
2026-12-21 15:30:03 CLI  EXIT          job=1 pid=4120 signal=SIGTERM
2026-12-21 15:30:04 CLI  SHUTDOWN      remaining=0
```

---

## Known Limitations

- Maximum of **4** concurrent active jobs (`RUNNING` or `PAUSED`) and **64** total job records per session.
- `backup` and `report` executables must exist in the working directory (`./backup`, `./report`) when `jobsupervisor` is launched.
- Interactive menu prompts are single-line synchronous prompts; if a child exits while waiting at the main menu prompt, it is reaped immediately via `poll()` on the signal self-pipe.
