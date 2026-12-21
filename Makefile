CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2

SUPERVISOR_SRCS = main.c jobs.c signals.c logger.c
SUPERVISOR_OBJS = $(SUPERVISOR_SRCS:.c=.o)

all: jobsupervisor backup report

jobsupervisor: $(SUPERVISOR_OBJS)
	$(CC) $(CFLAGS) -o $@ $(SUPERVISOR_OBJS)

%.o: %.c supervisor.h
	$(CC) $(CFLAGS) -c -o $@ $<

backup: workload_backup.c
	$(CC) $(CFLAGS) -o $@ $<

report: workload_report.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(SUPERVISOR_OBJS) jobsupervisor backup report

.PHONY: all clean
