#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "paths-clock-stack:%d: %s errno=%d\n", __LINE__, #x, errno);           \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
static volatile unsigned long         sum;
__attribute__((noinline)) static void recurse(unsigned depth) {
    volatile unsigned char page[4096];
    for (unsigned n = 0; n < sizeof(page); n += 128)
        page[n] = (unsigned char)(depth + n);
    if (depth)
        recurse(depth - 1);
    for (unsigned n = 0; n < sizeof(page); n += 128)
        sum += page[n];
}
static void paths(void) {
    CHECK(chdir("/tmp/abilities-path-fixtures") == 0);
    int fd = open("target", O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0);
    CHECK(write(fd, "target-data", 11) == 11);
    CHECK(close(fd) == 0);
    struct stat target, link;
    CHECK(stat("link", &target) == 0 && S_ISREG(target.st_mode) && target.st_size == 11);
    CHECK(lstat("link", &link) == 0 && S_ISLNK(link.st_mode) && link.st_size == 6);
    CHECK(lstat("dangling", &link) == 0 && S_ISLNK(link.st_mode));
    CHECK(lstat("loop", &link) == 0 && S_ISLNK(link.st_mode));
    errno = 0;
    CHECK(stat("loop", &link) == -1 && errno == ELOOP);
    fd = open(".", O_RDONLY | O_DIRECTORY);
    CHECK(fd >= 0);
    CHECK(fstatat(fd, "link", &link, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(link.st_mode));
    CHECK(fstatat(fd, "link", &link, 0) == 0 && S_ISREG(link.st_mode));
    errno = 0;
    CHECK(openat(fd, "link", O_RDONLY | O_NOFOLLOW) == -1 && errno == ELOOP);
    CHECK(close(fd) == 0);
    puts("paths: glibc lstat fstatat nofollow dangling loop passed");
}
static long long ns(struct timespec t) {
    return (long long)t.tv_sec * 1000000000 + t.tv_nsec;
}
static void clocks(void) {
    struct timespec before, after, t, delay = {0, 3000000};
    CHECK(clock_gettime(CLOCK_MONOTONIC, &before) == 0);
    clockid_t aliases[] = {CLOCK_MONOTONIC_RAW, CLOCK_BOOTTIME, CLOCK_MONOTONIC_COARSE};
    for (unsigned n = 0; n < sizeof(aliases) / sizeof(aliases[0]); n++) {
        CHECK(clock_gettime(aliases[n], &t) == 0);
        CHECK(ns(t) >= ns(before) - 10000000);
    }
    CHECK(clock_nanosleep(CLOCK_BOOTTIME, 0, &delay, NULL) == 0);
    CHECK(clock_gettime(CLOCK_BOOTTIME, &t) == 0);
    t.tv_nsec += 3000000;
    if (t.tv_nsec >= 1000000000) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000;
    }
    CHECK(clock_nanosleep(CLOCK_BOOTTIME, TIMER_ABSTIME, &t, NULL) == 0);
    CHECK(clock_gettime(CLOCK_MONOTONIC, &after) == 0 && ns(after) - ns(before) >= 6000000);
    clockid_t cpu[] = {CLOCK_PROCESS_CPUTIME_ID, CLOCK_THREAD_CPUTIME_ID};
    for (unsigned n = 0; n < 2; n++) {
        errno  = 0;
        int rc = clock_gettime(cpu[n], &t);
        CHECK(rc == 0 || (rc == -1 && errno == ENOTSUP));
        if (rc < 0)
            CHECK(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
        int unsupported = clock_nanosleep(cpu[n], 0, &delay, NULL);
        CHECK(unsupported == ENOTSUP || unsupported == EINVAL);
    }
    CHECK(clock_nanosleep(CLOCK_MONOTONIC_RAW, 0, &delay, NULL) == ENOTSUP);
    errno = 0;
    CHECK(clock_gettime(12345, &t) == -1 && errno == EINVAL);
    puts("clock: glibc aliases sleep CPU ENOTSUP monotonic fallback passed");
}
int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "overflow")) {
        recurse(512);
        return 99;
    }
    paths();
    clocks();
    struct rlimit limit;
    CHECK(getrlimit(RLIMIT_STACK, &limit) == 0);
    CHECK(limit.rlim_cur >= 2 * 1024 * 1024);
    recurse(256);
    CHECK(sum != 0);
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        limit.rlim_cur = 128 * 1024;
        CHECK(setrlimit(RLIMIT_STACK, &limit) == 0);
        execl("/bin/abilities-paths_clock_stack", "abilities-paths_clock_stack", "overflow", NULL);
        _exit(98);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    puts("stack: deep recursion demand growth and RLIMIT overflow SIGSEGV passed");
    puts("paths-clock-stack: all passed");
    return 0;
}
