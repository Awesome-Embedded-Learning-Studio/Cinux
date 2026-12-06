#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "permissions:%d: %s (errno=%d)\n", __LINE__, #x, errno);               \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
#define DENIED(x, e)                                                                               \
    do {                                                                                           \
        errno = 0;                                                                                 \
        CHECK((x) == -1 && errno == (e));                                                          \
    } while (0)
static char base[160];
static void path(char* out, const char* leaf) {
    sprintf(out, "%s/%s", base, leaf);
}
static void identity(unsigned uid, int group) {
    gid_t extra = 1001;
    CHECK(setgroups(group ? 1 : 0, group ? &extra : NULL) == 0);
    CHECK(setgid(uid) == 0);
    CHECK(setuid(uid) == 0);
    CHECK(getuid() == uid && geteuid() == uid && getgid() == uid && getegid() == uid);
}
static void done(pid_t pid) {
    int s;
    CHECK(waitpid(pid, &s, 0) == pid);
    CHECK(WIFEXITED(s) && WEXITSTATUS(s) == 0);
}
static void owner(void) {
    identity(1001, 0);
    CHECK(umask(0027) == 0022);
    char p[256];
    path(p, "private");
    int fd = open(p, O_CREAT | O_RDWR | O_EXCL, 0666);
    CHECK(fd >= 0);
    struct stat s;
    CHECK(fstat(fd, &s) == 0);
    CHECK(s.st_uid == 1001 && s.st_gid == 1001 && (s.st_mode & 0777) == 0640);
    CHECK(write(fd, "owner", 5) == 5);
    CHECK(chmod(p, 0600) == 0);
    CHECK(chmod(p, 0000) == 0);
    CHECK(pwrite(fd, "O", 1, 0) == 1);
    CHECK(chmod(p, 0640) == 0);
    CHECK(close(fd) == 0);
    path(p, "private-dir");
    CHECK(mkdir(p, 0777) == 0);
    CHECK(stat(p, &s) == 0 && (s.st_mode & 0777) == 0750 && s.st_uid == 1001);
    path(p, "private-dir/public");
    fd = open(p, O_CREAT | O_WRONLY, 0666);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
    CHECK(chmod(p, 0666) == 0);
    path(p, "private-dir");
    CHECK(chmod(p, 0700) == 0);
    path(p, "write-only");
    fd = open(p, O_CREAT | O_WRONLY, 0666);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
    CHECK(chmod(p, 0222) == 0);
    path(p, "shared");
    fd = open(p, O_CREAT | O_RDWR, 0666);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
    CHECK(chmod(p, 0666) == 0);
    path(p, "sticky/victim");
    fd = open(p, O_CREAT | O_WRONLY, 0666);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
    CHECK(umask(0077) == 0027);
    pid_t child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        CHECK(getuid() == 1001 && getgid() == 1001);
        CHECK(umask(0077) == 0077);
        execl("/bin/abilities-permissions", "abilities-permissions", "exec", base, NULL);
        CHECK(0);
    }
    done(child);
    exit(0);
}
static void stranger(int group) {
    identity(1002, group);
    char p[256];
    path(p, "private");
    if (group) {
        int fd = open(p, O_RDONLY);
        CHECK(fd >= 0);
        CHECK(close(fd) == 0);
        CHECK(access(p, R_OK) == 0);
    } else {
        DENIED(open(p, O_RDONLY), EACCES);
        DENIED(access(p, R_OK), EACCES);
    }
    int dir = open(base, O_RDONLY | O_DIRECTORY);
    CHECK(dir >= 0);
    if (group) {
        CHECK(faccessat(dir, "private", R_OK, 0) == 0);
    } else {
        DENIED(faccessat(dir, "private", R_OK, 0), EACCES);
    }
    DENIED(faccessat(dir, "private", W_OK, AT_EACCESS), EACCES);
    DENIED(openat(dir, "private", O_WRONLY), EACCES);
    CHECK(close(dir) == 0);
    DENIED(open(p, O_WRONLY), EACCES);
    DENIED(truncate(p, 0), EACCES);
    DENIED(chmod(p, 0777), EPERM);
    path(p, "private-dir/public");
    DENIED(open(p, O_RDONLY), EACCES);
    DENIED(access(p, F_OK), EACCES);
    path(p, "private-dir/../shared");
    DENIED(open(p, O_RDONLY), EACCES);
    path(p, "private-dir/./public");
    DENIED(open(p, O_RDONLY), EACCES);
    path(p, "private-dir/new");
    DENIED(open(p, O_CREAT | O_WRONLY, 0666), EACCES);
    path(p, "shared");
    int fd = open(p, O_RDWR);
    CHECK(fd >= 0);
    CHECK(write(fd, "peer", 4) == 4);
    CHECK(close(fd) == 0);
    path(p, "write-only");
    fd = open(p, O_WRONLY);
    CHECK(fd >= 0);
    errno = 0;
    CHECK(mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED && errno == EACCES);
    CHECK(close(fd) == 0);
    path(p, "sticky/victim");
    DENIED(unlink(p), EPERM);
    path(p, "readonly/new");
    DENIED(open(p, O_CREAT | O_WRONLY, 0666), EACCES);
    path(p, "noexec");
    execl(p, p, NULL);
    CHECK(errno == EACCES);
    path(p, "hidden/mounted/public");
    DENIED(open(p, O_RDONLY), EACCES);
    DENIED(setgid(0), EPERM);
    DENIED(setuid(0), EPERM);
    exit(0);
}
int main(int argc, char** argv) {
    if (argc == 3 && !strcmp(argv[1], "exec")) {
        CHECK(getuid() == 1001 && geteuid() == 1001 && getgid() == 1001 && getegid() == 1001);
        CHECK(umask(0077) == 0077);
        strcpy(base, argv[2]);
        char p[256];
        path(p, "after-exec");
        int fd = open(p, O_CREAT | O_WRONLY, 0666);
        CHECK(fd >= 0);
        struct stat s;
        CHECK(fstat(fd, &s) == 0);
        CHECK(s.st_uid == 1001 && s.st_gid == 1001 && (s.st_mode & 0777) == 0600);
        CHECK(close(fd) == 0);
        return 0;
    }
    printf("permissions: initial uid=%u euid=%u gid=%u egid=%u\n", getuid(), geteuid(), getgid(),
           getegid());
    CHECK(getuid() == 0);
    CHECK(umask(0022) == 0022);
    for (int ram = 0; ram < 2; ram++) {
        sprintf(base, "/tmp/permissions-%ld-%d", (long)getpid(), ram);
        CHECK(mkdir(base, 0777) == 0);
        if (ram)
            CHECK(mount("none", base, "tmpfs", 0, NULL) == 0);
        CHECK(chmod(base, 0777) == 0);
        char p[256];
        path(p, "sticky");
        CHECK(mkdir(p, 01777) == 0);
        CHECK(chmod(p, 01777) == 0);
        path(p, "readonly");
        CHECK(mkdir(p, 0555) == 0);
        path(p, "noexec");
        int fd = open(p, O_CREAT | O_WRONLY, 0644);
        CHECK(fd >= 0);
        CHECK(write(fd, "bad", 3) == 3);
        CHECK(close(fd) == 0);
        path(p, "hidden");
        CHECK(mkdir(p, 0700) == 0);
        path(p, "hidden/mounted");
        CHECK(mkdir(p, 0777) == 0);
        CHECK(mount("none", p, "tmpfs", 0, NULL) == 0);
        CHECK(chmod(p, 0777) == 0);
        path(p, "hidden/mounted/public");
        fd = open(p, O_CREAT | O_WRONLY, 0666);
        CHECK(fd >= 0);
        CHECK(close(fd) == 0);
        pid_t child = fork();
        CHECK(child >= 0);
        if (!child)
            owner();
        done(child);
        child = fork();
        CHECK(child >= 0);
        if (!child) {
            identity(70001, 0);
            path(p, "wide-owner");
            int wide = open(p, O_CREAT | O_WRONLY, 0600);
            CHECK(wide >= 0);
            struct stat st;
            CHECK(fstat(wide, &st) == 0 && st.st_uid == 70001 && st.st_gid == 70001);
            CHECK(close(wide) == 0);
            exit(0);
        }
        done(child);
        path(p, "wide-owner");
        struct stat wide_stat;
        CHECK(stat(p, &wide_stat) == 0 && wide_stat.st_uid == 70001 && wide_stat.st_gid == 70001);
        for (int group = 0; group < 2; group++) {
            child = fork();
            CHECK(child >= 0);
            if (!child)
                stranger(group);
            done(child);
        }
        printf("permissions: %s two identities passed\n", ram ? "tmpfs" : "ext2");
        path(p, "hidden/mounted");
        CHECK(umount(p) == 0);
        if (ram)
            CHECK(umount(base) == 0);
    }
    puts("permissions: glibc two identities DAC umask fork exec passed");
    return 0;
}
