#define _POSIX_C_SOURCE 200809L

#include "supervisor.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static FILE *log_fp = NULL;

int log_init(const char *path) {
    log_fp = fopen(path, "a");
    if (!log_fp) {
        fprintf(stderr, "Error: failed to open log file '%s': %s\n",
                path, strerror(errno));
        return -1;
    }
    return 0;
}

void log_event(RunMode mode, const char *event, const char *details) {
    if (!log_fp) {
        return;
    }

    time_t now = time(NULL);
    struct tm tm_now;
    char ts[32];

    if (localtime_r(&now, &tm_now) == NULL ||
        strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_now) == 0) {
        snprintf(ts, sizeof(ts), "0000-00-00 00:00:00");
    }

    const char *mode_str = (mode == MODE_CLI) ? "CLI" : "MENU";
    int rc;
    if (details && details[0] != '\0') {
        rc = fprintf(log_fp, "%s %-4s %-13s %s\n", ts, mode_str, event, details);
    } else {
        rc = fprintf(log_fp, "%s %-4s %s\n", ts, mode_str, event);
    }

    if (rc < 0 || fflush(log_fp) != 0) {
        fprintf(stderr, "Error: failed to write to log file: %s\n",
                strerror(errno));
    }
}

void log_close(void) {
    if (log_fp) {
        if (fclose(log_fp) != 0) {
            fprintf(stderr, "Error: failed to close log file: %s\n",
                    strerror(errno));
        }
        log_fp = NULL;
    }
}
