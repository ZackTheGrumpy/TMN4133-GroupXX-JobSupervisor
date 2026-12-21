#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Deterministic backup simulation workload.
 * Usage: ./backup [duration_sec] [exit_code] [--ignore-term]
 * Defaults: 5 seconds, exit code 0, honors SIGTERM.
 */
int main(int argc, char *argv[]) {
    int duration = 5;
    int exit_code = 0;
    int ignore_term = 0;

    if (argc >= 2 && strcmp(argv[1], "--ignore-term") != 0) {
        duration = atoi(argv[1]);
        if (duration <= 0) {
            duration = 5;
        }
    }
    if (argc >= 3 && strcmp(argv[2], "--ignore-term") != 0) {
        exit_code = atoi(argv[2]);
    }
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ignore-term") == 0) {
            ignore_term = 1;
        }
    }

    if (ignore_term) {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_IGN;
        sigaction(SIGTERM, &sa, NULL);
    }

    for (int step = 1; step <= duration; step++) {
        sleep(1);
    }

    return exit_code;
}
