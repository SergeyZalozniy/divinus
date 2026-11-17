/* Host test of the RTSP server (src/rtsp) with a client that stops reading.

   A healthy interleaved (RTP over the RTSP TCP connection) client A plays the
   main stream the whole time. In each round a second client B plays, then
   stops reading, so its socket send buffer on the server fills up; the test
   checks that A keeps receiving media without a long gap, that the frame
   feeder (the encoder thread on the camera) is never held for long, that B
   is disconnected, and that a new client C gets media afterwards. The pool
   has 3 connection slots, so a slot that is not released exactly once makes
   a later round fail.

   With RTSP_STALL_BLACKHOLE=1 (root in a throwaway network namespace, e.g.
   docker run --cap-add NET_ADMIN, iptables installed) B does not just stop
   reading: all its packets are dropped both ways, as when the peer loses power
   or the cable is cut, so the server gets no ACKs at all.

   Linux only (SO_SNDBUFFORCE, CLOCK_MONOTONIC_COARSE, MSG_NOSIGNAL). */
#define _GNU_SOURCE
#include "check.h"
#include "rtsp/rtsp_server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

void request_idr_stream(int stream) { (void)stream; }

static unsigned long long ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(unsigned int n) { usleep(n * 1000); }

/* ---------- frame feeder: 30 fps of 40 KB H.264 slices ---------- */

static rtsp_handle rtsp;
static unsigned char frame[4 + 40000];
static unsigned long long feedLongest, feedCalls;
static unsigned long long feedStart; /* start of the call in progress, 0 if none */

static void *feeder(void *arg) {
    (void)arg;
    hal_vidpack pack = {0};
    hal_vidstream stream = {0};

    frame[0] = frame[1] = frame[2] = 0;
    frame[3] = 1;
    frame[4] = 0x41; /* non-IDR slice */
    for (size_t i = 5; i < sizeof(frame); i++)
        frame[i] = (unsigned char)(i * 7 + 3) | 0x10; /* no start codes */
    pack.data = frame;
    pack.length = sizeof(frame);
    stream.pack = &pack;
    stream.count = 1;

    for (;;) {
        unsigned long long t = ms();
        __atomic_store_n(&feedStart, t, __ATOMIC_RELAXED);
        pack.timestamp = t * 1000;
        rtp_send_h26x(rtsp, 0, &stream, 0);
        unsigned long long d = ms() - t;
        __atomic_store_n(&feedStart, 0, __ATOMIC_RELAXED);
        if (d > __atomic_load_n(&feedLongest, __ATOMIC_RELAXED))
            __atomic_store_n(&feedLongest, d, __ATOMIC_RELAXED);
        __atomic_add_fetch(&feedCalls, 1, __ATOMIC_RELAXED);
        if (d < 33) sleep_ms(33 - d);
    }
    return NULL;
}

/* how long the feeder has been inside the current call */
static unsigned long long feed_busy(void) {
    unsigned long long s = __atomic_load_n(&feedStart, __ATOMIC_RELAXED);
    return s ? ms() - s : 0;
}

/* ---------- clients ---------- */

typedef struct {
    int fd;
    pthread_t th;
    int paused;                  /* reader stops calling recv() */
    int done;                    /* EOF or error seen */
    int err;                     /* errno of the error, 0 for EOF */
    unsigned long long bytes, lastRx;
} client;

static void *reader(void *arg) {
    client *c = arg;
    static __thread char buf[65536];
    for (;;) {
        if (__atomic_load_n(&c->paused, __ATOMIC_RELAXED)) {
            sleep_ms(10);
            continue;
        }
        ssize_t r = recv(c->fd, buf, sizeof(buf), 0);
        if (r > 0) {
            __atomic_add_fetch(&c->bytes, (unsigned long long)r, __ATOMIC_RELAXED);
            __atomic_store_n(&c->lastRx, ms(), __ATOMIC_RELAXED);
            continue;
        }
        if (r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        __atomic_store_n(&c->err, r < 0 ? errno : 0, __ATOMIC_RELAXED);
        __atomic_store_n(&c->done, 1, __ATOMIC_RELEASE);
        return NULL;
    }
}

static int read_reply(int fd, char *out, size_t max) {
    size_t n = 0;
    while (n + 1 < max) {
        ssize_t r = recv(fd, out + n, 1, 0);
        if (r <= 0) return -1;
        n++;
        if (n >= 4 && !memcmp(out + n - 4, "\r\n\r\n", 4)) break;
    }
    out[n] = 0;
    return strncmp(out, "RTSP/1.0 200", 12) ? -1 : 0;
}

/* SETUP + PLAY over interleaved TCP, then a reader thread counts the bytes.
   Returns 0 and fills c, -1 if the server refused or did not answer. */
static int client_play(client *c, unsigned short port, int rcvbuf) {
    struct sockaddr_in a = {0};
    struct timeval tv = {3, 0};
    char req[512], rep[2048], *s;
    unsigned long long session = 0;

    memset(c, 0, sizeof(*c));
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (c->fd < 0) return -1;
    if (rcvbuf) setsockopt(c->fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(c->fd, (struct sockaddr *)&a, sizeof(a))) goto fail;

    snprintf(req, sizeof(req), "SETUP rtsp://127.0.0.1:%u/ RTSP/1.0\r\nCSeq: 1\r\n"
        "Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n\r\n", port);
    if (send(c->fd, req, strlen(req), MSG_NOSIGNAL) < 0 || read_reply(c->fd, rep, sizeof(rep)))
        goto fail;
    if (!(s = strcasestr(rep, "Session: ")) || sscanf(s + 9, "%llx", &session) != 1)
        goto fail;

    snprintf(req, sizeof(req), "PLAY rtsp://127.0.0.1:%u/ RTSP/1.0\r\nCSeq: 2\r\n"
        "Session: %llx\r\n\r\n", port, session);
    if (send(c->fd, req, strlen(req), MSG_NOSIGNAL) < 0 || read_reply(c->fd, rep, sizeof(rep)))
        goto fail;

    c->lastRx = ms();
    pthread_create(&c->th, NULL, reader, c);
    return 0;
fail:
    close(c->fd);
    c->fd = -1;
    return -1;
}

static void client_close(client *c) {
    shutdown(c->fd, SHUT_RDWR);
    pthread_join(c->th, NULL);
    close(c->fd);
    c->fd = -1;
}

/* drop every packet between the server port and the client's port */
static int blackhole(int add, unsigned short port, int fd) {
    struct sockaddr_in a;
    socklen_t l = sizeof(a);
    char cmd[256];
    if (getsockname(fd, (struct sockaddr *)&a, &l)) return -1;
    snprintf(cmd, sizeof(cmd),
        "iptables -%c INPUT -i lo -p tcp --sport %u --dport %u -j DROP && "
        "iptables -%c INPUT -i lo -p tcp --sport %u --dport %u -j DROP",
        add ? 'I' : 'D', port, ntohs(a.sin_port), add ? 'I' : 'D', ntohs(a.sin_port), port);
    return system(cmd);
}

static unsigned long long rx(client *c) {
    return __atomic_load_n(&c->bytes, __ATOMIC_RELAXED);
}

static int done(client *c) {
    return __atomic_load_n(&c->done, __ATOMIC_ACQUIRE);
}

static unsigned long long gap(client *c) {
    return ms() - __atomic_load_n(&c->lastRx, __ATOMIC_RELAXED);
}

/* ---------- test ---------- */

#define ROUNDS 4
#define STALL_WINDOW_MS 8000
/* B may hold the feeder (and so A) once for the server's stall limit plus
   scheduling slack; it must never be the kernel's retransmission timeout */
#define MAX_GAP_MS 3500

int main(void) {
    unsigned short port = 20000 + getpid() % 20000;
    pthread_t feed;
    static client A, B, C; /* A's reader still runs when main returns */
    const char *bh = getenv("RTSP_STALL_BLACKHOLE");
    int hole = bh && *bh == '1';

    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IONBF, 0);

    /* priority 1 as in main.c: the RTSP thread is SCHED_FIFO (needs root or
       CAP_SYS_NICE, e.g. docker run --cap-add SYS_NICE) */
    rtsp = rtsp_create(3, port, 1);
    CHECK(rtsp != NULL);
    if (!rtsp) CHECK_DONE();
    sleep_ms(200);
    pthread_create(&feed, NULL, feeder, NULL);
    pthread_detach(feed);

    CHECK(client_play(&A, port, 0) == 0);
    if (A.fd < 0) CHECK_DONE();
    sleep_ms(1000);
    CHECK(rx(&A) > 100000);

    for (int round = 0; round < ROUNDS; round++) {
        unsigned long long maxGapA = 0, maxBusy = 0, t0;

        printf("round %d: B plays, then %s\n", round,
            hole ? "all its packets are dropped" : "stops reading");
        CHECK(client_play(&B, port, 4096) == 0);
        if (B.fd < 0) break;
        sleep_ms(500);
        CHECK(rx(&B) > 0);
        if (hole) CHECK(blackhole(1, port, B.fd) == 0);
        else __atomic_store_n(&B.paused, 1, __ATOMIC_RELAXED);

        for (t0 = ms(); ms() - t0 < STALL_WINDOW_MS; sleep_ms(50)) {
            unsigned long long g = gap(&A), b = feed_busy();
            if (g > maxGapA) maxGapA = g;
            if (b > maxBusy) maxBusy = b;
            if (g > 3 * MAX_GAP_MS) break; /* the old server never recovers */
        }
        printf("  A: longest gap %llu ms, feeder longest call %llu ms (now %llu)\n",
            maxGapA, __atomic_load_n(&feedLongest, __ATOMIC_RELAXED), maxBusy);
        CHECK(maxGapA < MAX_GAP_MS);
        CHECK(maxBusy < MAX_GAP_MS);
        if (maxGapA >= MAX_GAP_MS) break;

        if (hole) {
            /* the server's reset was dropped too, B cannot tell; that its
               slot came back shows in the next rounds (3 slots) */
            CHECK(blackhole(0, port, B.fd) == 0);
        } else {
            /* B must have been dropped by the server: reading again ends in
               a reset (or EOF after the queued data) */
            __atomic_store_n(&B.paused, 0, __ATOMIC_RELAXED);
            for (t0 = ms(); !done(&B) && ms() - t0 < 3000; sleep_ms(20));
            printf("  B: %s (%s)\n", done(&B) ? "disconnected by the server" : "still connected",
                done(&B) ? (B.err ? strerror(B.err) : "EOF") : "-");
            CHECK(done(&B));
        }
        client_close(&B);

        printf("  C: new session\n");
        CHECK(client_play(&C, port, 0) == 0);
        if (C.fd < 0) break;
        sleep_ms(1500);
        printf("  C: %llu bytes in 1.5 s\n", rx(&C));
        CHECK(rx(&C) > 100000);
        CHECK(!done(&C));
        client_close(&C);
        sleep_ms(1200); /* the RTSP thread reaps C (select timeout 1 s) */
    }

    CHECK(!done(&A));
    CHECK(gap(&A) < 1000);
    printf("A received %llu bytes, %llu frames fed\n", rx(&A),
        __atomic_load_n(&feedCalls, __ATOMIC_RELAXED));
    CHECK_DONE();
}
