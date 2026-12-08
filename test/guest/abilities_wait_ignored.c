#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t alarm_seen;
static void handler(int signal_number) {
    alarm_seen = signal_number;
}
static void require(int condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "ignored wait: %s (errno=%d, alarm=%d)\n", message, errno, alarm_seen);
        exit(1);
    }
}
static pid_t start_wait(void) {
    alarm_seen = 0;
    pid_t parent = getpid();
    pid_t child = fork();
    require(child >= 0, "start signal sender");
    if (child == 0) {
        const struct timespec delay = {0, 100000000};
        if (nanosleep(&delay, NULL) != 0 || kill(parent, SIGWINCH) != 0) {
            _exit(2);
        }
        _exit(0); /* Also generates SIGCHLD while the parent waits. */
    }
    alarm(2);
    return child;
}
static void reap_sender(pid_t child) {
    int status;
    require(waitpid(child, &status, 0) == child && WIFEXITED(status) &&
            WEXITSTATUS(status) == 0, "signal sender completed");
}
int main(void) {
    struct sigaction action = {0};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    require(sigaction(SIGCHLD, &action, NULL) == 0, "default SIGCHLD");
    require(sigaction(SIGWINCH, &action, NULL) == 0, "default SIGWINCH");
    action.sa_handler = handler;
    require(sigaction(SIGALRM, &action, NULL) == 0, "catch SIGALRM");
    sigset_t mask;
    sigemptyset(&mask);
    require(sigprocmask(SIG_SETMASK, &mask, NULL) == 0, "unblock signals");
    pid_t sender = start_wait();
    errno = 0;
    require(sigsuspend(&mask) == -1 && errno == EINTR && alarm_seen == SIGALRM,
            "sigsuspend waits past default ignored signals");
    reap_sender(sender);
    int fd[2];
    char bytes[4096] = {0};
    require(pipe(fd) == 0, "create pipe");
    sender = start_wait();
    errno = 0;
    require(read(fd[0], bytes, 1) == -1 && errno == EINTR && alarm_seen == SIGALRM,
            "pipe read waits past default ignored signals");
    reap_sender(sender);
    int flags = fcntl(fd[1], F_GETFL);
    require(flags >= 0 && fcntl(fd[1], F_SETFL, flags | O_NONBLOCK) == 0, "set nonblock");
    while (write(fd[1], bytes, sizeof(bytes)) > 0) {}
    require(errno == EAGAIN, "fill pipe");
    require(fcntl(fd[1], F_SETFL, flags) == 0, "restore blocking");
    sender = start_wait();
    errno = 0;
    require(write(fd[1], bytes, 1) == -1 && errno == EINTR && alarm_seen == SIGALRM,
            "pipe write waits past default ignored signals");
    reap_sender(sender);
    alarm(0);
    close(fd[0]);
    close(fd[1]);
    puts("ignored wait: sigsuspend and pipe I/O ignore default SIGCHLD/SIGWINCH passed");
    return 0;
}
