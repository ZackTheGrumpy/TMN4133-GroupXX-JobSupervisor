#ifndef SUPERVISOR_H
#define SUPERVISOR_H

#include <sys/types.h>
#include <signal.h>

#define MAX_ACTIVE_JOBS 4
#define MAX_JOBS        64
#define LOG_FILE_PATH   "jobs.log"
#define GRACE_PERIOD_MS 2000
#define POLL_STEP_MS    100

typedef enum {
    MODE_MENU = 0,
    MODE_CLI  = 1
} RunMode;

typedef enum {
    JOB_RUNNING = 0,
    JOB_PAUSED,
    JOB_EXITED,
    JOB_SIGNALED
} JobState;

typedef struct {
    int       job_id;
    pid_t     pid;
    char      workload[32];
    JobState  state;
    int       exit_code;
    int       term_sig;
} JobRecord;

/* logger.c */
int  log_init(const char *path);
void log_event(RunMode mode, const char *event, const char *details);
void log_close(void);

/* signals.c */
int  signals_init(void);
void signals_cleanup(void);
int  signals_get_wake_fd(void);
void signals_drain_wake_fd(void);
int  signals_sigchld_pending(void);
void signals_clear_sigchld(void);
int  signals_sigint_pending(void);
void signals_clear_sigint(void);

/* jobs.c */
void jobs_init(void);
int  jobs_active_count(void);
int  jobs_start(RunMode mode, const char *workload, const char *arg_dur,
                const char *arg_exit, int ignore_term);
void jobs_list(void);
int  jobs_pause(RunMode mode, int job_id);
int  jobs_resume(RunMode mode, int job_id);
int  jobs_stop(RunMode mode, int job_id);
void jobs_reap_pending(RunMode mode, int announce);
void jobs_shutdown(RunMode mode);

#endif /* SUPERVISOR_H */
