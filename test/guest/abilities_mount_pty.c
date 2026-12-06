#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <readline/readline.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "mount-pty:%d: %s errno=%d\n", __LINE__, #x, errno);                   \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
static void mounts(void) {
    char base[128], missing[160], file[160];
    sprintf(base, "/tmp/mount-probe-%ld", (long)getpid());
    CHECK(mkdir(base, 0755) == 0);
    sprintf(missing, "%s/absent", base);
    sprintf(file, "%s/file", base);
    errno = 0;
    CHECK(mount("none", missing, "tmpfs", 0, NULL) == -1 && errno == ENOENT);
    int fd = open(file, O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0);
    CHECK(close(fd) == 0);
    errno = 0;
    CHECK(mount("none", file, "tmpfs", 0, NULL) == -1 && errno == ENOTDIR);
    CHECK(mount("none", base, "tmpfs", 0, NULL) == 0);
    fd = open(file, O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0);
    CHECK(write(fd, "busy", 4) == 4);
    errno = 0;
    CHECK(umount(base) == -1 && errno == EBUSY);
    CHECK(lseek(fd, 0, SEEK_SET) == 0);
    char bytes[5] = {0};
    CHECK(read(fd, bytes, 4) == 4 && !strcmp(bytes, "busy"));
    CHECK(close(fd) == 0);
    CHECK(umount(base) == 0);
    puts("mount: absent non-directory and busy descriptor rejection passed");
}
static void widths(void) {
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(master >= 0);
    CHECK(grantpt(master) == 0);
    CHECK(unlockpt(master) == 0);
    char* name = ptsname(master);
    CHECK(name);
    int slave = open(name, O_RDWR | O_NOCTTY);
    CHECK(slave >= 0);
    CHECK(setenv("TERM", "dumb", 1) == 0);
    CHECK(unsetenv("COLUMNS") == 0);
    CHECK(unsetenv("LINES") == 0);
    struct winsize size = {.ws_row = 24, .ws_col = 40}, back;
    CHECK(ioctl(master, TIOCSWINSZ, &size) == 0);
    CHECK(ioctl(master, TIOCGWINSZ, &back) == 0);
    CHECK(back.ws_row == 24 && back.ws_col == 40);
    CHECK(ioctl(slave, TIOCGWINSZ, &back) == 0 && back.ws_col == 40);
    rl_instream  = fdopen(dup(slave), "r");
    rl_outstream = fdopen(dup(slave), "w");
    CHECK(rl_instream && rl_outstream);
    CHECK(rl_initialize() == 0);
    rl_resize_terminal();
    int rows, cols;
    rl_get_screen_size(&rows, &cols);
    CHECK(rows == 24 && (cols == 40 || cols == 39));
    size.ws_row = 33;
    size.ws_col = 73;
    CHECK(ioctl(slave, TIOCSWINSZ, &size) == 0);
    CHECK(ioctl(master, TIOCGWINSZ, &back) == 0 && back.ws_col == 73);
    rl_resize_terminal();
    rl_get_screen_size(&rows, &cols);
    CHECK(rows == 33 && (cols == 73 || cols == 72));
    CHECK(fclose(rl_instream) == 0);
    CHECK(fclose(rl_outstream) == 0);
    CHECK(close(slave) == 0);
    CHECK(close(master) == 0);
    printf("pty: GNU Readline %s resized from 40 to 73 columns\n", rl_library_version);
}
int main(void) {
    mounts();
    widths();
    puts("mount-pty: all passed");
    return 0;
}
