#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "utimensat line %d: %s (errno %d)\n", __LINE__, #expr, errno); \
    exit(1); } } while (0)

static void stamps(const char *path, time_t atime, time_t mtime) {
    struct stat st;
    CHECK(stat(path, &st) == 0);
    CHECK(st.st_atim.tv_sec == atime);
    CHECK(st.st_mtim.tv_sec == mtime);
}

static void permissions(int fd, int readonly) {
    pid_t child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        CHECK(setgid(1234) == 0);
        CHECK(setuid(1234) == 0);
        struct timespec t[2] = {{123, 0}, {456, 0}};
        errno = 0;
        CHECK(futimens(fd, t) == -1 && errno == EPERM);
        t[0].tv_nsec = t[1].tv_nsec = UTIME_NOW;
        errno = 0;
        if (readonly) {
            CHECK(futimens(fd, t) == -1 && errno == EACCES);
        } else {
            CHECK(futimens(fd, t) == 0);
        }
        t[1].tv_nsec = UTIME_OMIT;
        errno = 0;
        CHECK(futimens(fd, t) == -1 && errno == EPERM);
        _exit(0);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

int main(int argc, char **argv) {
    (void)argv;
    const int reference = argc > 1;
    CHECK(reference || geteuid() == 0);
    char reference_dir[] = "/tmp/cinux-utimensat-XXXXXX";
    char reference_path[256];
    const char *path = "/utimensat-persist";
    if (reference) {
        CHECK(mkdtemp(reference_dir) != NULL);
        CHECK(snprintf(reference_path, sizeof(reference_path), "%s/utimensat-persist",
                       reference_dir) < (int)sizeof(reference_path));
        path = reference_path;
    } else {
        /* This fixed target exists only on the wrapper's private copied volume. */
        unlink(path);
    }
    int fd = open(path, O_CREAT | O_RDWR, 0666);
    CHECK(fd >= 0);
    CHECK(chmod(path, 0666) == 0);
    struct timespec t[2] = {{100, 999999999}, {200, 123456789}};
    CHECK(futimens(fd, t) == 0);
    stamps(path, 100, 200);
    t[0].tv_nsec = UTIME_OMIT;
    t[1] = (struct timespec){300, 0};
    CHECK(utimensat(AT_FDCWD, path, t, 0) == 0);
    stamps(path, 100, 300);
    struct stat before, after;
    CHECK(fstat(fd, &before) == 0);
    t[1].tv_nsec = UTIME_OMIT;
    CHECK(syscall(SYS_utimensat, -999, (void *)(uintptr_t)1, t, 0x200) == 0);
    CHECK(fstat(fd, &after) == 0);
    CHECK(before.st_ctim.tv_sec == after.st_ctim.tv_sec);
    t[0].tv_nsec = 1000000000;
    errno = 0;
    CHECK(futimens(fd, t) == -1 && errno == EINVAL);
    t[0] = (struct timespec){1, 0};
    errno = 0;
    CHECK(utimensat(AT_FDCWD, path, t, 0x200) == -1 && errno == EINVAL);
    errno = 0;
    CHECK(syscall(SYS_utimensat, fd, NULL, (void *)(uintptr_t)1, 0) == -1 && errno == EFAULT);
    int root = open(reference ? reference_dir : "/", O_RDONLY | O_DIRECTORY);
    CHECK(root >= 0);
    t[0] = (struct timespec){400, 0};
    t[1] = (struct timespec){500, 0};
    CHECK(utimensat(root, "utimensat-persist", t, 0) == 0);
    stamps(path, 400, 500);
    CHECK(utimensat(-999, path, t, 0) == 0);
    CHECK(close(root) == 0);
    if (geteuid() == 0) {
        permissions(fd, 0);
    }
    CHECK(chmod(path, 0444) == 0);
    if (geteuid() == 0) {
        permissions(fd, 1);
    }
    CHECK(chmod(path, 0666) == 0);
    CHECK(futimens(fd, NULL) == 0);
    CHECK(fstat(fd, &after) == 0);
    CHECK(after.st_mtim.tv_sec > 500);
    CHECK(after.st_atim.tv_sec == after.st_mtim.tv_sec);
    if (!reference) {
        CHECK(access("/utimensat-link", F_OK) == 0);
        t[0] = (struct timespec){600, 0};
        t[1] = (struct timespec){700, 0};
        CHECK(utimensat(AT_FDCWD, "/utimensat-link", t, AT_SYMLINK_NOFOLLOW) == 0);
        CHECK(lstat("/utimensat-link", &after) == 0);
        CHECK(after.st_mtim.tv_sec == 700);
        CHECK(stat("/utimensat-target", &before) == 0);
        CHECK(before.st_mtim.tv_sec != 700);
        t[1].tv_sec = 800;
        CHECK(utimensat(AT_FDCWD, "/utimensat-link", t, 0) == 0);
        stamps("/utimensat-target", 600, 800);
    }
    t[0] = (struct timespec){111111111, 0};
    t[1] = (struct timespec){222222222, 0};
    CHECK(futimens(fd, t) == 0);
    CHECK(fsync(fd) == 0);
    CHECK(close(fd) == 0);
    stamps(path, 111111111, 222222222);
    sync();
    if (reference) {
        CHECK(unlink(path) == 0);
        CHECK(rmdir(reference_dir) == 0);
        puts("Linux reference: nonroot mode skips identity-switch permission assertions");
    }
    puts("utimensat: explicit NOW OMIT dirfd permissions symlinks and disk timestamps passed");
    return 0;
}
