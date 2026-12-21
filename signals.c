#define _POSIX_C_SOURCE 200809L

#include "supervisor.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int wake_pipe[2] = { -1, -1 };
static volatile sig_atomic_t sigchld_flag = 0;
static volatile sig_atomic_t sigint_flag  = 0;

static void set_nonblock_cloexec(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags != -1) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    int fd_flags = fcntl(fd, F_GETFD, 0);
    if (fd_flags != -1) {
        fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC);
    }
}

static void sigchld_handler(int sig) {
    (void)sig;
    int saved_errno = errno;
    sigchld_flag = 1;
    if (wake_pipe[1] != -1) {
        char b = 'C';
        ssize_t ignored = write(wake_pipe[1], &b, 1);
        (void)ignored;
    }
    errno = saved_errno;
}

static void sigint_handler(int sig) {
    (void)sig;
    int saved_errno = errno;
    sigint_flag = 1;
    if (wake_pipe[1] != -1) {
        char b = 'I';
        ssize_t ignored = write(wake_pipe[1], &b, 1);
        (void)ignored;
    }
    errno = saved_errno;
}

int signals_init(void) {
    if (pipe(wake_pipe) != 0) {
        perror("pipe");
        return -1;
    }
    set_nonblock_cloexec(wake_pipe[0]);
    set_nonblock_cloexec(wake_pipe[1]);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* Do not set SA_RESTART so blocking I/O wakes cleanly */

    sa.sa_handler = sigchld_handler;
    if (sigaction(SIGCHLD, &sa, NULL) != 0) {
        perror("sigaction(SIGCHLD)");
        signals_cleanup();
        return -1;
    }

    sa.sa_handler = sigint_handler;
    if (sigaction(SIGINT, &sa, NULL) != 0) {
        perror("sigaction(SIGINT)");
        signals_cleanup();
        return -1;
    }

    return 0;
}

void signals_cleanup(void) {
    if (wake_pipe[0] != -1) {
        close(wake_pipe[0]);
        wake_pipe[0] = -1;
    }
    if (wake_pipe[1] != -1) {
        close(wake_pipe[1]);
        wake_pipe[1] = -1;
    }
}

int signals_get_wake_fd(void) {
    return wake_pipe[0];
}

void signals_drain_wake_fd(void) {
    if (wake_pipe[0] == -1) {
        return;
    }
    char buf[64];
    while (read(wake_pipe[0], buf, sizeof(buf)) > 0) {
        /* drain all pending wake bytes */
    }
}

int signals_sigchld_pending(void) {
    return sigchld_flag != 0;
}

void signals_clear_sigchld(void) {
    sigchld_flag = 0;
}

int signals_sigint_pending(void) {
    return sigint_flag != 0;
}

void signals_clear_sigint(void) {
    sigint_flag = 0;
}
