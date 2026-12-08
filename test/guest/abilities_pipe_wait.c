#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t signals_seen;
static void caught(int number) {
    signals_seen = number;
}
static void require(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "pipe/wait: %s (errno=%d)\n", what, errno);
        exit(1);
    }
}
static void action(int number, void (*handler)(int)) {
    struct sigaction sa = {0};
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    require(sigaction(number, &sa, NULL) == 0, "install handler");
}
static void suspend_roundtrip(void) {
    sigset_t blocked, old, temporary, after;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGUSR1);
    action(SIGUSR1, caught);
    require(sigprocmask(SIG_BLOCK, &blocked, &old) == 0, "block SIGUSR1");
    temporary = old;
    sigdelset(&temporary, SIGUSR1);
    for (int round = 0; round < 32; ++round) {
        signals_seen = 0;
        require(kill(getpid(), SIGUSR1) == 0, "queue blocked SIGUSR1");
        errno = 0;
        require(sigsuspend(&temporary) == -1 && errno == EINTR, "sigsuspend EINTR");
        require(signals_seen == SIGUSR1, "sigsuspend handler");
        require(sigprocmask(SIG_SETMASK, NULL, &after) == 0 &&
                sigismember(&after, SIGUSR1) == 1, "restore original mask");
    }
    require(sigprocmask(SIG_SETMASK, &old, NULL) == 0, "restore initial mask");
}
static void broken_writer(void) {
    int fd[2];
    char byte = 'x';
    require(pipe(fd) == 0, "create broken pipe");
    close(fd[0]);
    action(SIGPIPE, SIG_IGN);
    require(write(fd[1], &byte, 0) == 0, "zero write without reader");
    errno = 0;
    require(write(fd[1], &byte, 1) == -1 && errno == EPIPE, "ignored SIGPIPE returns EPIPE");
    action(SIGPIPE, caught);
    signals_seen = 0;
    errno = 0;
    require(write(fd[1], &byte, 1) == -1 && errno == EPIPE && signals_seen == SIGPIPE,
            "caught SIGPIPE returns EPIPE");
    close(fd[1]);
    require(pipe(fd) == 0, "create fatal pipe");
    close(fd[0]);
    pid_t child = fork();
    require(child >= 0, "fork fatal writer");
    if (child == 0) {
        action(SIGPIPE, SIG_DFL);
        write(fd[1], &byte, 1);
        _exit(90);
    }
    close(fd[1]);
    int status;
    require(waitpid(child, &status, 0) == child && WIFSIGNALED(status) &&
            WTERMSIG(status) == SIGPIPE, "default SIGPIPE terminates writer");
}
enum { pipe_buf_bytes = 4096, record_bytes = 1537, writer_rounds = 16 };

static size_t fill_pipe(int fd) {
    char bytes[1024] = {0};
    size_t total = 0;
    ssize_t put;
    while ((put = write(fd, bytes, sizeof(bytes))) > 0) {
        require(put == sizeof(bytes), "fill with complete writes");
        total += (size_t)put;
    }
    require(put == -1 && errno == EAGAIN && total > 0, "fill pipe to capacity");
    return total;
}

static void read_exact(int fd, char *bytes, size_t count) {
    while (count > 0) {
        ssize_t got = read(fd, bytes, count);
        require(got > 0, "read complete payload");
        bytes += got;
        count -= (size_t)got;
    }
}

static void partial_space(void) {
    int fd[2];
    char bytes[pipe_buf_bytes];
    require(pipe2(fd, O_NONBLOCK) == 0, "create nonblocking pipe");
    size_t remaining = fill_pipe(fd[1]);
    require(read(fd[0], bytes, 1) == 1, "free one byte");
    --remaining;
    memset(bytes, 'x', sizeof(bytes));
    require(write(fd[1], bytes, 2) == -1 && errno == EAGAIN, "reject two bytes with one free");
    require(write(fd[1], bytes, sizeof(bytes)) == -1 && errno == EAGAIN,
            "reject PIPE_BUF bytes with one free");
    char heard[pipe_buf_bytes];
    while (remaining != 0) {
        size_t chunk = remaining < sizeof(heard) ? remaining : sizeof(heard);
        read_exact(fd[0], heard, chunk);
        for (size_t i = 0; i < chunk; ++i) {
            require(heard[i] == 0, "original payload unchanged");
        }
        remaining -= chunk;
    }
    require(read(fd[0], heard, 1) == -1 && errno == EAGAIN, "no prefix from rejected writes");
    require(write(fd[1], bytes, sizeof(bytes)) == sizeof(bytes), "accept a PIPE_BUF write");
    read_exact(fd[0], heard, sizeof(heard));
    require(memcmp(bytes, heard, sizeof(bytes)) == 0, "preserve PIPE_BUF payload");
    close(fd[0]);
    close(fd[1]);
}

static pid_t spawn_writer(const int fd[2], char mark) {
    pid_t child = fork();
    require(child >= 0, "fork record writer");
    if (child == 0) {
        close(fd[0]);
        char record[record_bytes];
        memset(record, mark, sizeof(record));
        for (int i = 0; i < writer_rounds; ++i) {
            if (write(fd[1], record, sizeof(record)) != sizeof(record)) {
                _exit(1);
            }
        }
        _exit(0);
    }
    return child;
}

static void concurrent_records(void) {
    int fd[2];
    require(pipe(fd) == 0, "create pipe for two writers");
    pid_t first = spawn_writer(fd, 'a');
    pid_t second = spawn_writer(fd, 'b');
    close(fd[1]);
    int a_records = 0;
    for (int i = 0; i < 2 * writer_rounds; ++i) {
        char record[record_bytes];
        read_exact(fd[0], record, sizeof(record));
        char mark = record[0];
        require(mark == 'a' || mark == 'b', "known record marker");
        a_records += mark == 'a';
        for (size_t j = 1; j < sizeof(record); ++j) {
            require(record[j] == mark, "record bytes did not interleave");
        }
    }
    require(a_records == writer_rounds, "both writers delivered all records");
    char extra;
    require(read(fd[0], &extra, 1) == 0, "no extra bytes after records");
    close(fd[0]);
    int status;
    require(waitpid(first, &status, 0) == first && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "first writer completed");
    require(waitpid(second, &status, 0) == second && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "second writer completed");
}

static void interrupted_pipe(void) {
    int fd[2];
    char bytes[1024] = {0};
    require(pipe(fd) == 0, "create interruptible pipe");
    action(SIGALRM, caught);
    signals_seen = 0;
    alarm(1);
    errno = 0;
    require(read(fd[0], bytes, 1) == -1 && errno == EINTR && signals_seen == SIGALRM,
            "blocked read interrupted");
    int flags = fcntl(fd[1], F_GETFL);
    require(flags >= 0 && fcntl(fd[1], F_SETFL, flags | O_NONBLOCK) == 0, "nonblocking fill");
    fill_pipe(fd[1]);
    require(read(fd[0], bytes, 1) == 1, "free one byte before blocked write");
    require(fcntl(fd[1], F_SETFL, flags) == 0, "restore blocking write");
    signals_seen = 0;
    alarm(1);
    errno = 0;
    require(write(fd[1], bytes, 2) == -1 && errno == EINTR && signals_seen == SIGALRM,
            "blocked atomic write interrupted");
    alarm(0);
    close(fd[0]);
    close(fd[1]);
}
int main(void) {
    suspend_roundtrip();
    broken_writer();
    partial_space();
    concurrent_records();
    interrupted_pipe();
    puts("pipe/wait: sigsuspend masks SIGPIPE and interruptible reads/writes passed");
    return 0;
}
