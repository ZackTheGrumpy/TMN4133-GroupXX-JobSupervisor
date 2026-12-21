#define _POSIX_C_SOURCE 200809L

#include "supervisor.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void process_pending_signals(RunMode mode, int announce) {
    signals_drain_wake_fd();
    if (signals_sigchld_pending()) {
        signals_clear_sigchld();
        jobs_reap_pending(mode, announce);
    }
}

static int parse_positive_int(const char *s, int *out) {
    if (!s || s[0] == '\0') {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    long val = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || val <= 0 || val > 2147483647L) {
        return -1;
    }
    *out = (int)val;
    return 0;
}

static void trim_whitespace(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       isspace((unsigned char)s[len - 1]))) {
        s[--len] = '\0';
    }
    char *start = s;
    while (*start && isspace((unsigned char)*start)) {
        start++;
    }
    if (start != s) {
        memmove(s, start, strlen(start) + 1);
    }
}

/*
 * Wait up to `seconds` while remaining responsive to SIGCHLD and SIGINT
 * via the signal self-pipe.
 */
static int wait_interruptible(RunMode mode, int seconds) {
    struct timespec start_ts, now_ts;
    clock_gettime(CLOCK_MONOTONIC, &start_ts);
    long total_ms = (long)seconds * 1000L;

    while (1) {
        process_pending_signals(mode, 1);
        if (signals_sigint_pending()) {
            return 1;
        }

        clock_gettime(CLOCK_MONOTONIC, &now_ts);
        long elapsed_ms = (now_ts.tv_sec - start_ts.tv_sec) * 1000L +
                          (now_ts.tv_nsec - start_ts.tv_nsec) / 1000000L;
        long remaining_ms = total_ms - elapsed_ms;
        if (remaining_ms <= 0) {
            break;
        }

        struct pollfd pfd;
        pfd.fd = signals_get_wake_fd();
        pfd.events = POLLIN;
        pfd.revents = 0;

        int rc = poll(&pfd, 1, (int)remaining_ms);
        if (rc < 0 && errno != EINTR) {
            perror("poll");
            break;
        }
    }
    process_pending_signals(mode, 1);
    return signals_sigint_pending() ? 1 : 0;
}

/*
 * Read a line from stdin while keeping the supervisor responsive to SIGCHLD
 * and SIGINT while idle. Returns 1 on line read, 0 on EOF/SIGINT, -1 on error.
 */
static int read_menu_line(char *buf, size_t size) {
    while (1) {
        process_pending_signals(MODE_MENU, 1);
        if (signals_sigint_pending()) {
            return 0;
        }

        struct pollfd fds[2];
        fds[0].fd = STDIN_FILENO;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = signals_get_wake_fd();
        fds[1].events = POLLIN;
        fds[1].revents = 0;

        int rc = poll(fds, 2, -1);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll");
            return -1;
        }

        if (fds[1].revents & POLLIN) {
            process_pending_signals(MODE_MENU, 1);
            if (signals_sigint_pending()) {
                return 0;
            }
        }

        if (fds[0].revents & (POLLIN | POLLHUP)) {
            if (fgets(buf, (int)size, stdin) == NULL) {
                if (feof(stdin)) {
                    return 0;
                }
                if (errno == EINTR) {
                    clearerr(stdin);
                    continue;
                }
                return -1;
            }
            return 1;
        }
    }
}

static void print_menu(void) {
    printf("\n=== JobSupervisor Menu ===\n");
    printf("1. Start job\n");
    printf("2. List jobs\n");
    printf("3. Pause job\n");
    printf("4. Resume job\n");
    printf("5. Stop job\n");
    printf("6. Exit\n");
    printf("Select option: ");
    fflush(stdout);
}

static int run_menu_mode(void) {
    char line[256];

    while (1) {
        process_pending_signals(MODE_MENU, 1);
        if (signals_sigint_pending()) {
            break;
        }

        print_menu();
        int r = read_menu_line(line, sizeof(line));
        if (r <= 0) {
            printf("\n");
            break;
        }

        trim_whitespace(line);
        if (line[0] == '\0') {
            continue;
        }

        int choice = 0;
        if (parse_positive_int(line, &choice) != 0) {
            fprintf(stderr, "Error: invalid menu option '%s'\n", line);
            log_event(MODE_MENU, "ERROR", "reason=invalid_menu_option");
            continue;
        }

        if (choice == 1) {
            printf("Workload name (backup / report): ");
            fflush(stdout);
            if (read_menu_line(line, sizeof(line)) <= 0) {
                break;
            }
            trim_whitespace(line);
            jobs_start(MODE_MENU, line, NULL, NULL, 0);
        } else if (choice == 2) {
            jobs_reap_pending(MODE_MENU, 0);
            jobs_list();
        } else if (choice == 3) {
            printf("Job ID to pause: ");
            fflush(stdout);
            if (read_menu_line(line, sizeof(line)) <= 0) {
                break;
            }
            trim_whitespace(line);
            int id = 0;
            if (parse_positive_int(line, &id) != 0) {
                fprintf(stderr, "Error: invalid job ID '%s'\n", line);
                log_event(MODE_MENU, "ERROR", "reason=invalid_job_id");
            } else {
                jobs_pause(MODE_MENU, id);
            }
        } else if (choice == 4) {
            printf("Job ID to resume: ");
            fflush(stdout);
            if (read_menu_line(line, sizeof(line)) <= 0) {
                break;
            }
            trim_whitespace(line);
            int id = 0;
            if (parse_positive_int(line, &id) != 0) {
                fprintf(stderr, "Error: invalid job ID '%s'\n", line);
                log_event(MODE_MENU, "ERROR", "reason=invalid_job_id");
            } else {
                jobs_resume(MODE_MENU, id);
            }
        } else if (choice == 5) {
            printf("Job ID to stop: ");
            fflush(stdout);
            if (read_menu_line(line, sizeof(line)) <= 0) {
                break;
            }
            trim_whitespace(line);
            int id = 0;
            if (parse_positive_int(line, &id) != 0) {
                fprintf(stderr, "Error: invalid job ID '%s'\n", line);
                log_event(MODE_MENU, "ERROR", "reason=invalid_job_id");
            } else {
                jobs_stop(MODE_MENU, id);
            }
        } else if (choice == 6) {
            break;
        } else {
            fprintf(stderr, "Error: option %d out of range (1-6)\n", choice);
            log_event(MODE_MENU, "ERROR", "reason=menu_option_out_of_range");
        }
    }

    if (signals_sigint_pending()) {
        signals_clear_sigint();
        log_event(MODE_MENU, "SIGINT", "action=shutdown");
    }
    jobs_shutdown(MODE_MENU);
    return 0;
}

static int run_script_mode(const char *script_path) {
    FILE *fp = fopen(script_path, "r");
    if (!fp) {
        fprintf(stderr, "Error: cannot open script '%s': %s\n",
                script_path, strerror(errno));
        log_event(MODE_CLI, "ERROR", "reason=script_open_failed");
        return 1;
    }

    char line[256];
    while (fgets(line, sizeof(line), fp) != NULL) {
        process_pending_signals(MODE_CLI, 1);
        if (signals_sigint_pending()) {
            break;
        }

        trim_whitespace(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }

        printf("> %s\n", line);

        char *tokens[6] = { NULL, NULL, NULL, NULL, NULL, NULL };
        int ntok = 0;
        char *saveptr = NULL;
        char *tok = strtok_r(line, " \t", &saveptr);
        while (tok && ntok < 6) {
            tokens[ntok++] = tok;
            tok = strtok_r(NULL, " \t", &saveptr);
        }

        const char *cmd = tokens[0];
        if (strcmp(cmd, "start") == 0) {
            if (ntok < 2) {
                fprintf(stderr, "Error: usage: start <workload> [duration] [exit_code] [--ignore-term]\n");
                log_event(MODE_CLI, "ERROR", "reason=malformed_start_command");
                continue;
            }
            const char *arg_dur = NULL;
            const char *arg_exit = NULL;
            int ignore_term = 0;
            for (int i = 2; i < ntok; i++) {
                if (strcmp(tokens[i], "--ignore-term") == 0) {
                    ignore_term = 1;
                } else if (!arg_dur) {
                    arg_dur = tokens[i];
                } else if (!arg_exit) {
                    arg_exit = tokens[i];
                }
            }
            jobs_start(MODE_CLI, tokens[1], arg_dur, arg_exit, ignore_term);
        } else if (strcmp(cmd, "list") == 0) {
            jobs_reap_pending(MODE_CLI, 0);
            jobs_list();
        } else if (strcmp(cmd, "pause") == 0) {
            int id = 0;
            if (ntok != 2 || parse_positive_int(tokens[1], &id) != 0) {
                fprintf(stderr, "Error: usage: pause <job_id>\n");
                log_event(MODE_CLI, "ERROR", "reason=malformed_pause_command");
            } else {
                jobs_pause(MODE_CLI, id);
            }
        } else if (strcmp(cmd, "resume") == 0) {
            int id = 0;
            if (ntok != 2 || parse_positive_int(tokens[1], &id) != 0) {
                fprintf(stderr, "Error: usage: resume <job_id>\n");
                log_event(MODE_CLI, "ERROR", "reason=malformed_resume_command");
            } else {
                jobs_resume(MODE_CLI, id);
            }
        } else if (strcmp(cmd, "stop") == 0) {
            int id = 0;
            if (ntok != 2 || parse_positive_int(tokens[1], &id) != 0) {
                fprintf(stderr, "Error: usage: stop <job_id>\n");
                log_event(MODE_CLI, "ERROR", "reason=malformed_stop_command");
            } else {
                jobs_stop(MODE_CLI, id);
            }
        } else if (strcmp(cmd, "wait") == 0) {
            int sec = 0;
            if (ntok != 2 || parse_positive_int(tokens[1], &sec) != 0) {
                fprintf(stderr, "Error: usage: wait <seconds>\n");
                log_event(MODE_CLI, "ERROR", "reason=malformed_wait_command");
            } else {
                if (wait_interruptible(MODE_CLI, sec) != 0) {
                    break;
                }
            }
        } else if (strcmp(cmd, "exit") == 0) {
            break;
        } else {
            fprintf(stderr, "Error: unknown command '%s' (skipping)\n", cmd);
            log_event(MODE_CLI, "ERROR", "reason=unknown_script_command");
        }
    }

    fclose(fp);

    if (signals_sigint_pending()) {
        signals_clear_sigint();
        log_event(MODE_CLI, "SIGINT", "action=shutdown");
    }
    jobs_shutdown(MODE_CLI);
    return 0;
}

int main(int argc, char *argv[]) {
    RunMode mode = MODE_MENU;
    const char *script_path = NULL;

    if (argc == 1) {
        mode = MODE_MENU;
    } else if (argc == 3 && strcmp(argv[1], "--script") == 0) {
        mode = MODE_CLI;
        script_path = argv[2];
    } else {
        fprintf(stderr, "Usage: %s [--script <file>]\n", argv[0]);
        return 1;
    }

    if (log_init(LOG_FILE_PATH) != 0) {
        return 1;
    }
    if (signals_init() != 0) {
        log_close();
        return 1;
    }
    jobs_init();

    int rc = (mode == MODE_CLI) ? run_script_mode(script_path) : run_menu_mode();

    signals_cleanup();
    log_close();
    return rc;
}
