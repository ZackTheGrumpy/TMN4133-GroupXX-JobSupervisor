#define _POSIX_C_SOURCE 200809L

#include "supervisor.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static JobRecord job_table[MAX_JOBS];
static int job_count   = 0;
static int next_job_id = 1;

static const char *sig_name(int sig) {
    switch (sig) {
        case SIGTERM: return "SIGTERM";
        case SIGKILL: return "SIGKILL";
        case SIGSTOP: return "SIGSTOP";
        case SIGCONT: return "SIGCONT";
        case SIGINT:  return "SIGINT";
        default:      return "SIGNAL";
    }
}

static JobRecord *find_by_id(int job_id) {
    for (int i = 0; i < job_count; i++) {
        if (job_table[i].job_id == job_id) {
            return &job_table[i];
        }
    }
    return NULL;
}

static JobRecord *find_by_pid(pid_t pid) {
    for (int i = 0; i < job_count; i++) {
        if (job_table[i].pid == pid) {
            return &job_table[i];
        }
    }
    return NULL;
}

static int is_live_state(JobState st) {
    return st == JOB_RUNNING || st == JOB_PAUSED;
}

void jobs_init(void) {
    memset(job_table, 0, sizeof(job_table));
    job_count = 0;
    next_job_id = 1;
}

int jobs_active_count(void) {
    int active = 0;
    for (int i = 0; i < job_count; i++) {
        if (is_live_state(job_table[i].state)) {
            active++;
        }
    }
    return active;
}

void jobs_reap_pending(RunMode mode, int announce) {
    int status;
    pid_t pid;

    while (1) {
        pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED);
        if (pid == 0) {
            break;
        }
        if (pid < 0) {
            if (errno == EINTR) {
                continue;
            }
            break; /* ECHILD: no more children */
        }

        JobRecord *rec = find_by_pid(pid);
        if (!rec) {
            continue;
        }

        char details[128];
        if (WIFEXITED(status)) {
            rec->state = JOB_EXITED;
            rec->exit_code = WEXITSTATUS(status);
            snprintf(details, sizeof(details), "job=%d pid=%ld code=%d",
                     rec->job_id, (long)rec->pid, rec->exit_code);
            log_event(mode, "EXIT", details);
            if (announce) {
                printf("Job %d exited (code %d)\n", rec->job_id, rec->exit_code);
            }
        } else if (WIFSIGNALED(status)) {
            rec->state = JOB_SIGNALED;
            rec->term_sig = WTERMSIG(status);
            snprintf(details, sizeof(details), "job=%d pid=%ld signal=%s",
                     rec->job_id, (long)rec->pid, sig_name(rec->term_sig));
            log_event(mode, "EXIT", details);
            if (announce) {
                printf("Job %d terminated (%s)\n", rec->job_id, sig_name(rec->term_sig));
            }
        } else if (WIFSTOPPED(status)) {
            rec->state = JOB_PAUSED;
            snprintf(details, sizeof(details), "job=%d pid=%ld",
                     rec->job_id, (long)rec->pid);
            log_event(mode, "PAUSED", details);
            if (announce) {
                printf("Job %d paused\n", rec->job_id);
            }
        } else if (WIFCONTINUED(status)) {
            rec->state = JOB_RUNNING;
            snprintf(details, sizeof(details), "job=%d pid=%ld",
                     rec->job_id, (long)rec->pid);
            log_event(mode, "RESUMED", details);
            if (announce) {
                printf("Job %d continued\n", rec->job_id);
            }
        }
    }
}

int jobs_start(RunMode mode, const char *workload, const char *arg_dur,
               const char *arg_exit, int ignore_term) {
    jobs_reap_pending(mode, 0);

    if (!workload || (strcmp(workload, "backup") != 0 && strcmp(workload, "report") != 0)) {
        fprintf(stderr, "Error: unknown workload '%s'. Supported: backup, report\n",
                workload ? workload : "");
        log_event(mode, "ERROR", "reason=unknown_workload");
        return -1;
    }

    if (jobs_active_count() >= MAX_ACTIVE_JOBS) {
        fprintf(stderr, "Error: maximum concurrent jobs (%d) reached\n", MAX_ACTIVE_JOBS);
        log_event(mode, "ERROR", "reason=max_active_jobs_reached");
        return -1;
    }

    if (job_count >= MAX_JOBS) {
        fprintf(stderr, "Error: session job history limit (%d) reached\n", MAX_JOBS);
        log_event(mode, "ERROR", "reason=job_history_full");
        return -1;
    }

    char exec_path[64];
    snprintf(exec_path, sizeof(exec_path), "./%s", workload);

    char *argv[5];
    int argc = 0;
    argv[argc++] = exec_path;
    if (arg_dur && arg_dur[0] != '\0') {
        argv[argc++] = (char *)arg_dur;
    }
    if (arg_exit && arg_exit[0] != '\0') {
        argv[argc++] = (char *)arg_exit;
    }
    if (ignore_term) {
        argv[argc++] = "--ignore-term";
    }
    argv[argc] = NULL;

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        log_event(mode, "ERROR", "reason=fork_failed");
        return -1;
    }

    if (pid == 0) {
        /* Isolate child into its own process group so terminal Ctrl+C targets only supervisor */
        setpgid(0, 0);

        /* Restore default signal dispositions before exec */
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_DFL;
        sigaction(SIGCHLD, &sa, NULL);
        sigaction(SIGINT, &sa, NULL);

        execv(exec_path, argv);
        fprintf(stderr, "Child execv('%s') failed: %s\n", exec_path, strerror(errno));
        _exit(127);
    }

    /* Parent: also set child pgid to avoid race with child */
    if (setpgid(pid, pid) < 0 && errno != EACCES && errno != ESRCH) {
        perror("setpgid");
    }

    JobRecord *rec = &job_table[job_count++];
    rec->job_id = next_job_id++;
    rec->pid = pid;
    snprintf(rec->workload, sizeof(rec->workload), "%s", workload);
    rec->state = JOB_RUNNING;
    rec->exit_code = 0;
    rec->term_sig = 0;

    printf("Started job %d (PID %ld)\n", rec->job_id, (long)rec->pid);

    char details[128];
    snprintf(details, sizeof(details), "job=%d pid=%ld workload=%s",
             rec->job_id, (long)rec->pid, rec->workload);
    log_event(mode, "START", details);

    return rec->job_id;
}

void jobs_list(void) {
    printf("%-4s %-8s %-10s %s\n", "ID", "PID", "WORKLOAD", "STATE");
    if (job_count == 0) {
        printf("(no jobs recorded)\n");
        return;
    }

    for (int i = 0; i < job_count; i++) {
        const JobRecord *rec = &job_table[i];
        char state_buf[48];
        switch (rec->state) {
            case JOB_RUNNING:
                snprintf(state_buf, sizeof(state_buf), "Running");
                break;
            case JOB_PAUSED:
                snprintf(state_buf, sizeof(state_buf), "Paused");
                break;
            case JOB_EXITED:
                snprintf(state_buf, sizeof(state_buf), "Exited (code %d)", rec->exit_code);
                break;
            case JOB_SIGNALED:
                snprintf(state_buf, sizeof(state_buf), "Terminated (%s)", sig_name(rec->term_sig));
                break;
        }
        printf("%-4d %-8ld %-10s %s\n",
               rec->job_id, (long)rec->pid, rec->workload, state_buf);
    }
}

int jobs_pause(RunMode mode, int job_id) {
    jobs_reap_pending(mode, 0);

    JobRecord *rec = find_by_id(job_id);
    if (!rec) {
        fprintf(stderr, "Error: unknown job ID %d\n", job_id);
        log_event(mode, "ERROR", "reason=unknown_job_id");
        return -1;
    }
    if (rec->state != JOB_RUNNING) {
        fprintf(stderr, "Error: job %d cannot be paused (not running)\n", job_id);
        log_event(mode, "ERROR", "reason=invalid_pause_transition");
        return -1;
    }

    if (kill(rec->pid, SIGSTOP) != 0) {
        if (errno == ESRCH) {
            jobs_reap_pending(mode, 1);
            fprintf(stderr, "Error: job %d already exited\n", job_id);
        } else {
            perror("kill(SIGSTOP)");
        }
        return -1;
    }

    char details[128];
    snprintf(details, sizeof(details), "job=%d pid=%ld", rec->job_id, (long)rec->pid);
    log_event(mode, "PAUSE_REQ", details);
    return 0;
}

int jobs_resume(RunMode mode, int job_id) {
    jobs_reap_pending(mode, 0);

    JobRecord *rec = find_by_id(job_id);
    if (!rec) {
        fprintf(stderr, "Error: unknown job ID %d\n", job_id);
        log_event(mode, "ERROR", "reason=unknown_job_id");
        return -1;
    }
    if (rec->state != JOB_PAUSED) {
        fprintf(stderr, "Error: job %d cannot be resumed (not paused)\n", job_id);
        log_event(mode, "ERROR", "reason=invalid_resume_transition");
        return -1;
    }

    if (kill(rec->pid, SIGCONT) != 0) {
        if (errno == ESRCH) {
            jobs_reap_pending(mode, 1);
            fprintf(stderr, "Error: job %d already exited\n", job_id);
        } else {
            perror("kill(SIGCONT)");
        }
        return -1;
    }

    char details[128];
    snprintf(details, sizeof(details), "job=%d pid=%ld", rec->job_id, (long)rec->pid);
    log_event(mode, "RESUME_REQ", details);
    return 0;
}

int jobs_stop(RunMode mode, int job_id) {
    jobs_reap_pending(mode, 0);

    JobRecord *rec = find_by_id(job_id);
    if (!rec) {
        fprintf(stderr, "Error: unknown job ID %d\n", job_id);
        log_event(mode, "ERROR", "reason=unknown_job_id");
        return -1;
    }
    if (!is_live_state(rec->state)) {
        fprintf(stderr, "Error: job %d is already completed\n", job_id);
        log_event(mode, "ERROR", "reason=invalid_stop_transition");
        return -1;
    }

    if (rec->state == JOB_PAUSED) {
        if (kill(rec->pid, SIGCONT) != 0 && errno != ESRCH) {
            perror("kill(SIGCONT)");
        }
    }

    if (kill(rec->pid, SIGTERM) != 0) {
        if (errno == ESRCH) {
            jobs_reap_pending(mode, 1);
            fprintf(stderr, "Error: job %d already exited\n", job_id);
        } else {
            perror("kill(SIGTERM)");
        }
        return -1;
    }

    char details[128];
    snprintf(details, sizeof(details), "job=%d pid=%ld", rec->job_id, (long)rec->pid);
    log_event(mode, "STOP_REQ", details);
    return 0;
}

void jobs_shutdown(RunMode mode) {
    jobs_reap_pending(mode, 0);

    for (int i = 0; i < job_count; i++) {
        JobRecord *rec = &job_table[i];
        if (!is_live_state(rec->state)) {
            continue;
        }
        if (rec->state == JOB_PAUSED) {
            if (kill(rec->pid, SIGCONT) != 0 && errno != ESRCH) {
                perror("kill(SIGCONT)");
            }
        }
        if (kill(rec->pid, SIGTERM) == 0) {
            char details[128];
            snprintf(details, sizeof(details), "job=%d pid=%ld",
                     rec->job_id, (long)rec->pid);
            log_event(mode, "STOP_REQ", details);
        }
    }

    int elapsed_ms = 0;
    struct timespec step = { 0, POLL_STEP_MS * 1000000L };
    while (jobs_active_count() > 0 && elapsed_ms < GRACE_PERIOD_MS) {
        nanosleep(&step, NULL);
        jobs_reap_pending(mode, 0);
        elapsed_ms += POLL_STEP_MS;
    }

    if (jobs_active_count() > 0) {
        for (int i = 0; i < job_count; i++) {
            JobRecord *rec = &job_table[i];
            if (!is_live_state(rec->state)) {
                continue;
            }
            if (kill(rec->pid, SIGKILL) == 0) {
                char details[128];
                snprintf(details, sizeof(details), "job=%d pid=%ld",
                         rec->job_id, (long)rec->pid);
                log_event(mode, "KILL_FALLBACK", details);
            }
        }
        while (jobs_active_count() > 0) {
            nanosleep(&step, NULL);
            jobs_reap_pending(mode, 0);
        }
    }

    char details[64];
    snprintf(details, sizeof(details), "remaining=%d", jobs_active_count());
    log_event(mode, "SHUTDOWN", details);
    printf("Shutdown complete. Remaining jobs: %d.\n", jobs_active_count());
}
