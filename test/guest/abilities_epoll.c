#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>

#define REQUIRE(expression)                                                                        \
    do {                                                                                           \
        if (!(expression)) {                                                                       \
            fprintf(stderr, "epoll probe line %d: %s errno=%d\n", __LINE__, #expression, errno);   \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static void watch(int loop, int fd, unsigned events, int operation) {
    struct epoll_event event = {.events = events, .data.fd = fd};
    REQUIRE(epoll_ctl(loop, operation, fd, &event) == 0);
}
static unsigned scan(int loop, int count, unsigned mask, int timeout) {
    struct epoll_event event;
    int                result = epoll_wait(loop, &event, 1, timeout);
    static unsigned    sequence;
    ++sequence;
    if (result != count)
        fprintf(stderr, "scan %u loop=%d got=%d expected=%d events=%x mask=%x timeout=%d\n",
                sequence, loop, result, count, result > 0 ? event.events : 0, mask, timeout);
    REQUIRE(result == count);
    if (count)
        REQUIRE((event.events & mask) == mask);
    return count ? event.events : 0;
}
static void oneshot(void) {
    int pair[2], loop = epoll_create1(EPOLL_CLOEXEC);
    REQUIRE(loop >= 0 && socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) == 0);
    watch(loop, pair[1], EPOLLIN | EPOLLET | EPOLLONESHOT, EPOLL_CTL_ADD);
    REQUIRE(write(pair[0], "a", 1) == 1);
    scan(loop, 1, EPOLLIN, 0);
    char byte;
    REQUIRE(read(pair[1], &byte, 1) == 1);
    REQUIRE(write(pair[0], "b", 1) == 1);
    scan(loop, 0, 0, 0);
    watch(loop, pair[1], EPOLLIN | EPOLLET | EPOLLONESHOT, EPOLL_CTL_MOD);
    scan(loop, 1, EPOLLIN, 0);
    scan(loop, 0, 0, 0);
    close(pair[0]);
    close(pair[1]);
    close(loop);
}
static void pair_edges(int type) {
    int pair[2];
    if (type == 0)
        REQUIRE(pipe2(pair, O_NONBLOCK) == 0);
    else
        REQUIRE(socketpair(AF_UNIX, type | SOCK_NONBLOCK, 0, pair) == 0);
    int writer = type == 0 ? pair[1] : pair[0];
    int reader = type == 0 ? pair[0] : pair[1];
    int input = epoll_create1(EPOLL_CLOEXEC), output = epoll_create1(EPOLL_CLOEXEC);
    REQUIRE(input >= 0 && output >= 0);
    watch(input, reader, EPOLLIN | EPOLLRDHUP | EPOLLET, EPOLL_CTL_ADD);
    watch(output, writer, EPOLLOUT | EPOLLET, EPOLL_CTL_ADD);
    scan(input, 0, 0, 0);
    scan(output, 1, EPOLLOUT, 0);
    scan(output, 0, 0, 0);
    REQUIRE(write(writer, "a", 1) == 1);
    scan(input, 1, EPOLLIN, 0);
    scan(input, 0, 0, 0);
    char bytes[1024] = {0};
    REQUIRE(read(reader, bytes, sizeof(bytes)) == 1);
    REQUIRE(write(writer, "b", 1) == 1);
    scan(input, 1, EPOLLIN, 0);  // No scan while the endpoint was empty.
    scan(input, 0, 0, 0);
    REQUIRE(read(reader, bytes, sizeof(bytes)) == 1);
    unsigned writes = 0;
    for (;;) {
        ssize_t put = write(writer, bytes, sizeof(bytes));
        if (put < 0) {
            REQUIRE(errno == EAGAIN);
            break;
        }
        REQUIRE(put > 0 && ++writes < 65536);
    }
    REQUIRE(writes != 0);
    for (;;) {
        ssize_t got = read(reader, bytes, sizeof(bytes));
        if (got < 0) {
            REQUIRE(errno == EAGAIN);
            break;
        }
        REQUIRE(got > 0);
    }
    scan(output, 1, EPOLLOUT, 0);  // Full/drained entirely between scans.
    scan(output, 0, 0, 0);
    if (type == SOCK_STREAM) {
        REQUIRE(shutdown(writer, SHUT_WR) == 0);
        scan(input, 1, EPOLLIN | EPOLLRDHUP, 0);
        scan(input, 0, 0, 0);
    }
    close(writer);
    if (type == 0 || type == SOCK_STREAM) {
        scan(input, 1, EPOLLHUP, 0);
        scan(input, 0, 0, 0);
    }
    close(reader);
    close(input);
    close(output);
}
static void counter_edges(void) {
    int fd = eventfd(0, EFD_NONBLOCK), loop = epoll_create1(EPOLL_CLOEXEC);
    REQUIRE(fd >= 0 && loop >= 0);
    watch(loop, fd, EPOLLOUT | EPOLLET, EPOLL_CTL_ADD);
    scan(loop, 1, EPOLLOUT, 0);
    scan(loop, 0, 0, 0);
    unsigned long long value = ~0ULL - 1;
    REQUIRE(write(fd, &value, 8) == 8);
    REQUIRE(read(fd, &value, 8) == 8);
    scan(loop, 1, EPOLLOUT, 0);
    scan(loop, 0, 0, 0);
    watch(loop, fd, EPOLLIN | EPOLLET, EPOLL_CTL_MOD);
    value = 1;
    REQUIRE(write(fd, &value, 8) == 8);
    scan(loop, 1, EPOLLIN, 0);
    scan(loop, 0, 0, 0);
    REQUIRE(write(fd, &value, 8) == 8);  // eventfd writes notify even without a drain.
    scan(loop, 1, EPOLLIN, 0);
    scan(loop, 0, 0, 0);
    close(fd);
    close(loop);
}
static void udp_edges(void) {
    int receiver = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    int sender   = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    REQUIRE(receiver >= 0 && sender >= 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    REQUIRE(bind(receiver, (void*)&address, sizeof(address)) == 0);
    socklen_t length = sizeof(address);
    REQUIRE(getsockname(receiver, (void*)&address, &length) == 0);
    int loop = epoll_create1(EPOLL_CLOEXEC);
    REQUIRE(loop >= 0);
    watch(loop, receiver, EPOLLIN | EPOLLET, EPOLL_CTL_ADD);
    scan(loop, 0, 0, 0);
    for (int cycle = 0; cycle < 3; ++cycle) {
        REQUIRE(sendto(sender, "u", 1, 0, (void*)&address, sizeof(address)) == 1);
        scan(loop, 1, EPOLLIN, 5000);
        scan(loop, 0, 0, 0);
        char byte;
        REQUIRE(read(receiver, &byte, 1) == 1 && byte == 'u');
    }
    close(receiver);
    close(sender);
    close(loop);
}
static void tcp_edges(void) {
    int listener = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    int client   = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    REQUIRE(listener >= 0 && client >= 0);
    struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(4461), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    REQUIRE(bind(listener, (void*)&address, sizeof(address)) == 0);
    REQUIRE(listen(listener, 2) == 0);
    int incoming = epoll_create1(EPOLL_CLOEXEC), outgoing = epoll_create1(EPOLL_CLOEXEC);
    REQUIRE(incoming >= 0 && outgoing >= 0);
    watch(incoming, listener, EPOLLIN | EPOLLET, EPOLL_CTL_ADD);
    int connected = connect(client, (void*)&address, sizeof(address));
    REQUIRE(connected == 0 || errno == EINPROGRESS);
    watch(outgoing, client, EPOLLOUT | EPOLLET, EPOLL_CTL_ADD);
    scan(outgoing, 1, EPOLLOUT, 5000);
    scan(incoming, 1, EPOLLIN, 5000);
    int server = accept4(listener, NULL, NULL, SOCK_NONBLOCK);
    REQUIRE(server >= 0);
    scan(incoming, 0, 0, 0);
    watch(incoming, listener, 0, EPOLL_CTL_DEL);
    watch(incoming, server, EPOLLIN | EPOLLRDHUP | EPOLLET, EPOLL_CTL_ADD);
    for (int cycle = 0; cycle < 3; ++cycle) {
        REQUIRE(write(client, "t", 1) == 1);
        scan(incoming, 1, EPOLLIN, 5000);
        scan(incoming, 0, 0, 0);
        char byte;
        REQUIRE(read(server, &byte, 1) == 1 && byte == 't');
    }
    char   payload[1024] = {0};
    size_t sent = 0, received = 0;
    for (;;) {
        ssize_t put = write(client, payload, sizeof(payload));
        if (put < 0) {
            REQUIRE(errno == EAGAIN);
            break;
        }
        REQUIRE(put > 0);
        sent += put;
        REQUIRE(sent < 64UL * 1024 * 1024);
    }
    REQUIRE(sent != 0);
    while (received < sent) {
        ssize_t got = read(server, payload, sizeof(payload));
        if (got < 0) {
            REQUIRE(errno == EAGAIN);
            scan(incoming, 1, EPOLLIN, 5000);
        } else {
            REQUIRE(got > 0);
            received += got;
        }
    }
    scan(outgoing, 1, EPOLLOUT, 5000);
    scan(outgoing, 0, 0, 0);
    scan(incoming, 0, 0, 0);
    REQUIRE(shutdown(client, SHUT_WR) == 0);
    scan(incoming, 1, EPOLLIN | EPOLLRDHUP, 5000);
    scan(incoming, 0, 0, 0);
    close(client);
    close(server);
    close(listener);
    close(incoming);
    close(outgoing);
}
int main(void) {
    pair_edges(0);
    puts("epoll: pipe edges passed");
    pair_edges(SOCK_STREAM);
    puts("epoll: local stream edges passed");
    pair_edges(SOCK_DGRAM);
    puts("epoll: local datagram edges passed");
    oneshot();
    puts("epoll: oneshot passed");
    counter_edges();
    puts("epoll: counter edges passed");
    udp_edges();
    puts("epoll: UDP edges passed");
    tcp_edges();
    puts("epoll: TCP edges passed");
    puts("epoll: glibc pipe local UDP TCP ET ONESHOT roundtrip passed");
    return 0;
}
