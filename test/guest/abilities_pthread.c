#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <gnu/libc-version.h>
#include <sys/syscall.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "pthread:%d: %s errno=%d\n", __LINE__, #x, errno);                     \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
#define N      4
#define ROUNDS 80
static pthread_mutex_t   gate         = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t    turn_changed = PTHREAD_COND_INITIALIZER;
static pthread_barrier_t start;
static pthread_rwlock_t  rw = PTHREAD_RWLOCK_INITIALIZER;
static sem_t             done;
static unsigned          turn, total;
static void*             table(void* argument) {
    unsigned id = (unsigned)(size_t)argument;
    int      b  = pthread_barrier_wait(&start);
    CHECK(b == 0 || b == PTHREAD_BARRIER_SERIAL_THREAD);
    for (unsigned round = 0; round < ROUNDS; round++) {
        CHECK(pthread_mutex_lock(&gate) == 0);
        while (turn != id)
            CHECK(pthread_cond_wait(&turn_changed, &gate) == 0);
        CHECK(pthread_rwlock_wrlock(&rw) == 0);
        total++;
        CHECK(pthread_rwlock_unlock(&rw) == 0);
        turn = (turn + 1) % N;
        CHECK(pthread_cond_broadcast(&turn_changed) == 0);
        CHECK(pthread_mutex_unlock(&gate) == 0);
        CHECK(pthread_rwlock_rdlock(&rw) == 0);
        CHECK(total > 0);
        CHECK(pthread_rwlock_unlock(&rw) == 0);
    }
    CHECK(sem_post(&done) == 0);
    return argument;
}
static pthread_mutex_t robust;
static sem_t           owned;
static void*           abandon_waited(void* unused) {
    (void)unused;
    CHECK(pthread_mutex_lock(&robust) == 0);
    CHECK(sem_post(&owned) == 0);
    CHECK(usleep(20000) == 0);
    return NULL;
}
struct robust_node {
    struct robust_node* next;
    unsigned            word;
};
struct robust_head {
    struct robust_node* next;
    long                offset;
    struct robust_node* pending;
};
static struct robust_node pending_node;
static struct robust_head pending_head;
static void*              abandon_pending(void* unused) {
    (void)unused;
    pending_node.word    = (unsigned)syscall(SYS_gettid);
    pending_head.next    = (struct robust_node*)&pending_head;
    pending_head.offset  = (long)((char*)&pending_node.word - (char*)&pending_node);
    pending_head.pending = &pending_node;
    errno                = 0;
    CHECK(syscall(SYS_set_robust_list, &pending_head, sizeof(pending_head) - 1) == -1 &&
          errno == EINVAL);
    CHECK(syscall(SYS_set_robust_list, &pending_head, sizeof(pending_head)) == 0);
    return NULL;
}

static void* abandon(void* unused) {
    (void)unused;
    CHECK(pthread_mutex_lock(&robust) == 0);
    return NULL;
}
int main(void) {
    printf("pthread: glibc %s\n", gnu_get_libc_version());
    CHECK(pthread_barrier_init(&start, NULL, N + 1) == 0);
    CHECK(sem_init(&done, 0, 0) == 0);
    pthread_t threads[N];
    for (unsigned n = 0; n < N; n++) {
        int rc = pthread_create(&threads[n], NULL, table, (void*)(size_t)n);
        if (rc)
            fprintf(stderr, "pthread_create rc=%d at %u\n", rc, n);
        CHECK(rc == 0);
    }
    int b = pthread_barrier_wait(&start);
    CHECK(b == 0 || b == PTHREAD_BARRIER_SERIAL_THREAD);
    for (unsigned n = 0; n < N; n++) {
        CHECK(sem_wait(&done) == 0);
        void* result;
        CHECK(pthread_join(threads[n], &result) == 0);
        CHECK((size_t)result == n);
    }
    CHECK(total == N * ROUNDS);
    CHECK(sem_destroy(&done) == 0);
    CHECK(pthread_barrier_destroy(&start) == 0);
    pthread_condattr_t attr;
    CHECK(pthread_condattr_init(&attr) == 0);
    CHECK(pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0);
    pthread_cond_t timed;
    CHECK(pthread_cond_init(&timed, &attr) == 0);
    CHECK(pthread_condattr_destroy(&attr) == 0);
    CHECK(pthread_mutex_lock(&gate) == 0);
    struct timespec deadline;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &deadline) == 0);
    deadline.tv_nsec += 10000000;
    if (deadline.tv_nsec >= 1000000000) {
        deadline.tv_nsec -= 1000000000;
        deadline.tv_sec++;
    }
    CHECK(pthread_cond_timedwait(&timed, &gate, &deadline) == ETIMEDOUT);
    CHECK(pthread_mutex_unlock(&gate) == 0);
    CHECK(pthread_cond_destroy(&timed) == 0);
    puts("pthread: roundtable mutex condition barrier rwlock semaphore join timeout passed");
    pthread_mutexattr_t ma;
    CHECK(pthread_mutexattr_init(&ma) == 0);
    CHECK(pthread_mutexattr_setrobust(&ma, PTHREAD_MUTEX_ROBUST) == 0);
    CHECK(pthread_mutex_init(&robust, &ma) == 0);
    CHECK(pthread_mutexattr_destroy(&ma) == 0);
    pthread_t owner;
    CHECK(pthread_create(&owner, NULL, abandon, NULL) == 0);
    CHECK(pthread_join(owner, NULL) == 0);
    CHECK(clock_gettime(CLOCK_REALTIME, &deadline) == 0);
    deadline.tv_sec += 2;
    int recovered = pthread_mutex_timedlock(&robust, &deadline);
    if (recovered != EOWNERDEAD)
        fprintf(stderr, "robust result=%d\n", recovered);
    CHECK(recovered == EOWNERDEAD);
    CHECK(pthread_mutex_consistent(&robust) == 0);
    CHECK(pthread_mutex_unlock(&robust) == 0);
    CHECK(pthread_mutex_lock(&robust) == 0);
    CHECK(pthread_mutex_unlock(&robust) == 0);
    CHECK(pthread_mutex_destroy(&robust) == 0);
    CHECK(sem_init(&owned, 0, 0) == 0);
    CHECK(pthread_mutexattr_init(&ma) == 0);
    CHECK(pthread_mutexattr_setrobust(&ma, PTHREAD_MUTEX_ROBUST) == 0);
    CHECK(pthread_mutex_init(&robust, &ma) == 0);
    CHECK(pthread_mutexattr_destroy(&ma) == 0);
    CHECK(pthread_create(&owner, NULL, abandon_waited, NULL) == 0);
    CHECK(sem_wait(&owned) == 0);
    CHECK(clock_gettime(CLOCK_REALTIME, &deadline) == 0);
    deadline.tv_sec += 2;
    CHECK(pthread_mutex_timedlock(&robust, &deadline) == EOWNERDEAD);
    CHECK(pthread_join(owner, NULL) == 0);
    // Unlocking without consistent makes the lock permanently unrecoverable.
    CHECK(pthread_mutex_unlock(&robust) == 0);
    CHECK(pthread_mutex_lock(&robust) == ENOTRECOVERABLE);
    CHECK(pthread_mutex_destroy(&robust) == 0);
    CHECK(sem_destroy(&owned) == 0);
    CHECK(pthread_create(&owner, NULL, abandon_pending, NULL) == 0);
    CHECK(pthread_join(owner, NULL) == 0);
    CHECK(pending_node.word == 0x40000000U);
    puts("pthread: glibc roundtable and robust owner death passed");
    return 0;
}
