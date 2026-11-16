/* Host test of the speaker/talkback engine (src/talk.c, src/g711.c) with a
   fake audio output and a fake sysfs GPIO tree. */
#include "check.h"
#include "g711.h"
#include "talk.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---------- fake output ---------- */

#define REC_MAX (8000 * 30)
static pthread_mutex_t fbMtx = PTHREAD_MUTEX_INITIALIZER;
static short rec[REC_MAX];
static unsigned int recLen, fbOpens, fbCloses, fbClears, fbVolume = 999, fbRate = 8000;
static int fbOpen, fbFailOpen, fbErrors;
static unsigned long long fbBusyUntil, fbOpenedAt;
static int fbPaced;            /* accept only as fast as real time (+ 4 frames) */

static unsigned long long ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void msleep(int m) { usleep(m * 1000); }

static int fb_open(unsigned int *rate, unsigned int *frame) {
    pthread_mutex_lock(&fbMtx);
    if (fbFailOpen) { pthread_mutex_unlock(&fbMtx); return -1; }
    fbOpens++;
    fbOpen = 1;
    fbOpenedAt = ms();
    *rate = fbRate;
    *frame = 320;
    pthread_mutex_unlock(&fbMtx);
    return 0;
}

static int fb_write(const short *pcm, unsigned int n, int timeoutMs) {
    int ret = 0;
    pthread_mutex_lock(&fbMtx);
    if (!fbOpen) ret = -1;
    else if (fbErrors) { fbErrors--; ret = -1; }
    else if (ms() < fbBusyUntil) ret = 1;
    else if (fbPaced && recLen > (ms() - fbOpenedAt) * fbRate / 1000 + 4 * 320) ret = 1;
    else {
        for (unsigned int i = 0; i < n && recLen < REC_MAX; i++) rec[recLen++] = pcm[i];
    }
    pthread_mutex_unlock(&fbMtx);
    return ret;
}

static void fb_clear(void) { pthread_mutex_lock(&fbMtx); fbClears++; pthread_mutex_unlock(&fbMtx); }
static void fb_close(void) { pthread_mutex_lock(&fbMtx); fbCloses++; fbOpen = 0; pthread_mutex_unlock(&fbMtx); }
static int fb_volume(unsigned int p) { pthread_mutex_lock(&fbMtx); fbVolume = p; pthread_mutex_unlock(&fbMtx); return 0; }

static const talk_backend fake = { fb_open, fb_write, fb_clear, fb_close, fb_volume };

static void fb_reset(void) {
    pthread_mutex_lock(&fbMtx);
    recLen = fbOpens = fbCloses = fbClears = 0;
    fbVolume = 999;
    fbBusyUntil = 0;
    fbPaced = fbFailOpen = fbErrors = 0;
    fbRate = 8000;
    pthread_mutex_unlock(&fbMtx);
}

static unsigned int fb_get(unsigned int *v) {
    pthread_mutex_lock(&fbMtx);
    unsigned int n = *v;
    pthread_mutex_unlock(&fbMtx);
    return n;
}

static unsigned int rec_len(void) {
    pthread_mutex_lock(&fbMtx);
    unsigned int n = recLen;
    pthread_mutex_unlock(&fbMtx);
    return n;
}

/* ---------- fake sysfs ---------- */

static char gpioDir[256];

static void gpio_setup(void) {
    char path[300];
    snprintf(gpioDir, sizeof(gpioDir), "%s/gpio", getenv("WORK_DIR") ? getenv("WORK_DIR") : "/tmp");
    mkdir(gpioDir, 0755);
    snprintf(path, sizeof(path), "%s/gpio64", gpioDir); mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/gpio66", gpioDir); mkdir(path, 0755);
    const char *files[] = { "export", "unexport", "gpio64/direction", "gpio66/direction" };
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof(path), "%s/%s", gpioDir, files[i]);
        FILE *f = fopen(path, "w");
        if (f) { fputs("in", f); fclose(f); }
    }
}

static void gpio_read(const char *name, char *out, size_t size) {
    char path[300];
    snprintf(path, sizeof(path), "%s/%s", gpioDir, name);
    FILE *f = fopen(path, "r");
    out[0] = 0;
    if (f) {
        size_t n = fread(out, 1, size - 1, f);
        out[n] = 0;
        fclose(f);
    }
}

static int gpio_is(const char *name, const char *value) {
    char buf[32];
    gpio_read(name, buf, sizeof(buf));
    return !strcmp(buf, value);
}

static void gpio_mark(const char *name, const char *value) {
    char path[300];
    snprintf(path, sizeof(path), "%s/%s", gpioDir, name);
    FILE *f = fopen(path, "w");
    if (f) { fputs(value, f); fclose(f); }
}

/* ---------- helpers ---------- */

static int open_fds(void) {
    int n = 0;
    for (int fd = 0; fd < 1024; fd++)
        if (fcntl(fd, F_GETFD) != -1) n++;
    return n;
}

/* Talker socket pair: [0] = our client side, [1] = handed to talk_start */
static void pair(int sv[2]) {
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) { perror("socketpair"); exit(1); }
}

/* Waits until the peer of `fd` closed (recv() == 0 or error) */
static int wait_closed(int fd, int timeoutMs) {
    unsigned long long end = ms() + timeoutMs;
    char c;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    while (ms() < end) {
        ssize_t r = recv(fd, &c, 1, 0);
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) return 1;
        msleep(5);
    }
    return 0;
}

static int wait_until(int (*cond)(void), int timeoutMs) {
    unsigned long long end = ms() + timeoutMs;
    while (ms() < end) {
        if (cond()) return 1;
        msleep(5);
    }
    return cond();
}

static int is_idle(void) { talk_status s; talk_get_status(&s); return !s.active; }
static int is_active(void) { talk_status s; talk_get_status(&s); return s.active; }
static int is_released(void) { talk_status s; talk_get_status(&s); return !s.outputOpen && !s.ampOn; }

static talk_config base_config(void) {
    talk_config c;
    memset(&c, 0, sizeof(c));
    c.enable = true;
    c.pins[0] = 64; c.pins[1] = 66;
    c.pinCount = 2;
    c.holdMs = 200;
    c.volume = 50;
    c.idleMs = 300;
    c.gpioRoot = gpioDir;
    return c;
}

static void send_all(int fd, const void *buf, size_t len) {
    const char *p = buf;
    while (len) {
        ssize_t n = send(fd, p, len, 0);
        if (n <= 0) { if (errno == EINTR) continue; return; }
        p += n;
        len -= n;
    }
}

/* ---------- tests ---------- */

static void test_g711(void) {
    CHECK(g711_alaw_decode(0xD5) == 8);
    CHECK(g711_alaw_decode(0x55) == -8);
    CHECK(g711_alaw_decode(0xAA) == 32256);
    CHECK(g711_alaw_decode(0x2A) == -32256);
    CHECK(g711_ulaw_decode(0xFF) == 0);
    CHECK(g711_ulaw_decode(0x7F) == 0);
    CHECK(g711_ulaw_decode(0x80) == 32124);
    CHECK(g711_ulaw_decode(0x00) == -32124);

    for (int c = 0; c < 256; c++) {
        CHECK(g711_alaw_encode(g711_alaw_decode(c)) == c);
        int u = g711_ulaw_encode(g711_ulaw_decode(c));
        CHECK(u == c || (c == 0x7F && u == 0xFF));
    }
    /* Monotonic over the linear range */
    int prevA = g711_alaw_decode(g711_alaw_encode(-32768)), prevU = g711_ulaw_decode(g711_ulaw_encode(-32768));
    for (int x = -32767; x <= 32767; x += 7) {
        int a = g711_alaw_decode(g711_alaw_encode(x)), u = g711_ulaw_decode(g711_ulaw_encode(x));
        CHECK(a >= prevA);
        CHECK(u >= prevU);
        CHECK(abs(a - x) <= 1024 && abs(u - x) <= 1024);
        prevA = a;
        prevU = u;
    }

    /* s16le across calls, odd split */
    unsigned char b[5] = { 0x34, 0x12, 0xFF, 0xFF, 0x00 };
    short out[4];
    int carry = -1;
    size_t n = talk_decode(TALK_CODEC_S16LE, b, 3, out, &carry);
    CHECK(n == 1 && out[0] == 0x1234 && carry == 0xFF);
    n = talk_decode(TALK_CODEC_S16LE, b + 3, 2, out, &carry);
    CHECK(n == 1 && out[0] == -1 && carry == 0x00);
}

/* Live A-law: pre-buffer first, amp on while playing, idle end, hold, release */
static void test_live_idle(void) {
    fb_reset();
    talk_config c = base_config();
    int fds0 = open_fds();
    CHECK(!talk_init(&fake, &c));

    int sv[2];
    pair(sv);
    unsigned char pre[100], body[3200];
    for (int i = 0; i < 100; i++) pre[i] = g711_alaw_encode(1000);
    for (int i = 0; i < 3200; i++) body[i] = g711_alaw_encode(-2000);
    talk_request r = { .codec = TALK_CODEC_ALAW, .inRate = 8000, .contentLength = -1, .peer = "test" };
    CHECK(!talk_start(sv[1], (const char *)pre, sizeof(pre), &r));
    send_all(sv[0], body, sizeof(body));

    CHECK(wait_until(is_active, 500));
    msleep(100);
    CHECK(gpio_is("gpio64/direction", "high"));
    CHECK(gpio_is("gpio66/direction", "high"));
    CHECK(fb_get(&fbVolume) == 50);

    /* No more data: idle end after 300 ms, the socket is closed */
    CHECK(wait_closed(sv[0], 1500));
    CHECK(wait_until(is_idle, 500));
    /* 3300 samples -> 10 full frames played; the 100-sample tail of an idle
       session is dropped, not padded */
    CHECK(rec_len() == 3200);
    CHECK(rec[0] == g711_alaw_decode(g711_alaw_encode(1000)));
    CHECK(rec[99] == rec[0]);
    CHECK(rec[100] == g711_alaw_decode(g711_alaw_encode(-2000)));

    /* Amp still on during the hold, released after it */
    CHECK(gpio_is("gpio64/direction", "high"));
    CHECK(wait_until(is_released, 1500));
    CHECK(gpio_is("gpio64/direction", "in"));
    CHECK(gpio_is("gpio66/direction", "in"));
    CHECK(gpio_is("unexport", "66"));
    CHECK(fb_get(&fbOpens) == 1 && fb_get(&fbCloses) == 1);

    talk_status st;
    talk_get_status(&st);
    CHECK(st.sessions == 1 && st.idleEnds == 1 && st.preempted == 0);

    close(sv[0]);
    talk_stop();
    CHECK(open_fds() == fds0);
}

/* A new talker preempts the current one; the output stays open */
static void test_preempt(void) {
    fb_reset();
    talk_config c = base_config();
    c.idleMs = 2000;
    c.holdMs = 100;
    int fds0 = open_fds();
    CHECK(!talk_init(&fake, &c));

    int a[2], b[2];
    pair(a);
    pair(b);
    unsigned char body[1600];
    memset(body, 0xD5, sizeof(body));
    talk_request r = { .codec = TALK_CODEC_ALAW, .inRate = 8000, .contentLength = -1 };
    CHECK(!talk_start(a[1], NULL, 0, &r));
    send_all(a[0], body, sizeof(body));
    CHECK(wait_until(is_active, 500));
    msleep(50);

    CHECK(!talk_start(b[1], NULL, 0, &r));
    send_all(b[0], body, sizeof(body));
    CHECK(wait_closed(a[0], 1000));          /* A is cut off */
    msleep(100);
    CHECK(is_active());                       /* B plays */
    talk_status st;
    talk_get_status(&st);
    CHECK(st.preempted == 1 && st.sessions == 2);
    CHECK(fb_get(&fbOpens) == 1 && fb_get(&fbClears) >= 1);

    /* Two quick ones in a row: the not yet started one is replaced too */
    int c1[2], c2[2];
    pair(c1);
    pair(c2);
    talk_start(c1[1], NULL, 0, &r);
    talk_start(c2[1], NULL, 0, &r);
    CHECK(wait_closed(b[0], 1000));
    CHECK(wait_closed(c1[0], 1000));
    send_all(c2[0], body, sizeof(body));
    msleep(100);
    CHECK(is_active());

    /* talk_stop() in the middle of a session: closed, amp off, output closed */
    talk_stop();
    CHECK(wait_closed(c2[0], 500));
    CHECK(gpio_is("gpio64/direction", "in"));
    CHECK(fb_get(&fbCloses) == 1);
    close(a[0]); close(b[0]); close(c1[0]); close(c2[0]);
    CHECK(open_fds() == fds0);
}

/* A clip with Content-Length plays in full at the output's pace, extra
   bytes are ignored, the session ends without waiting for the idle time */
static void test_clip(void) {
    fb_reset();
    fbPaced = 1;
    talk_config c = base_config();
    c.idleMs = 3000;
    CHECK(!talk_init(&fake, &c));

    enum { N = 12000 };   /* 1.5 s */
    static unsigned char body[N + 500];
    for (int i = 0; i < N; i++) body[i] = g711_ulaw_encode((short)((i % 100) * 300 - 15000));
    memset(body + N, 0xFF, 500);
    int sv[2];
    pair(sv);
    talk_request r = { .codec = TALK_CODEC_ULAW, .inRate = 8000, .contentLength = N };
    unsigned long long t0 = ms();
    CHECK(!talk_start(sv[1], (const char *)body, 1000, &r));
    send_all(sv[0], body + 1000, sizeof(body) - 1000);   /* blocks on backpressure */
    CHECK(wait_closed(sv[0], 4000));
    unsigned long long took = ms() - t0;
    CHECK(took < 2900);                       /* no idle wait */
    CHECK(took > 1000);                       /* paced, not instant */
    CHECK(rec_len() == 12160);                /* 38 frames, last one padded */
    int ok = 1;
    for (int i = 0; i < N; i++)
        if (rec[i] != g711_ulaw_decode(body[i])) { ok = 0; break; }
    CHECK(ok);
    CHECK(rec[N] == 0 && rec[12159] == 0);
    talk_status st;
    talk_get_status(&st);
    CHECK(st.samplesDropped == 0);
    close(sv[0]);
    talk_stop();
}

/* Open-ended stream with a stalled output: the queue keeps the newest
   ~200 ms, older samples are dropped */
static void test_live_drop(void) {
    fb_reset();
    talk_config c = base_config();
    c.idleMs = 500;
    CHECK(!talk_init(&fake, &c));
    int sv[2];
    pair(sv);
    talk_request r = { .codec = TALK_CODEC_ALAW, .inRate = 8000, .contentLength = -1 };
    pthread_mutex_lock(&fbMtx);
    fbBusyUntil = ms() + 400;
    pthread_mutex_unlock(&fbMtx);
    CHECK(!talk_start(sv[1], NULL, 0, &r));
    static unsigned char body[8000];
    for (int i = 0; i < 8000; i++) body[i] = g711_alaw_encode(i < 7680 ? -5000 : 7000);
    send_all(sv[0], body, sizeof(body));
    CHECK(wait_closed(sv[0], 2000));
    talk_status st;
    talk_get_status(&st);
    CHECK(st.samplesDropped >= 8000 - 1600 - 320);
    CHECK(rec_len() >= 1280 && rec_len() <= 1600);
    /* What is left is the newest audio */
    CHECK(rec[rec_len() - 1] == g711_alaw_decode(g711_alaw_encode(7000)));
    close(sv[0]);
    talk_stop();
}

/* Chunked transfer coding, s16le, resampled 8 -> 16 kHz */
static void test_chunked_resample(void) {
    fb_reset();
    fbRate = 16000;
    talk_config c = base_config();
    CHECK(!talk_init(&fake, &c));
    int sv[2];
    pair(sv);
    talk_request r = { .codec = TALK_CODEC_S16LE, .inRate = 8000, .contentLength = -1, .chunked = true };
    CHECK(!talk_start(sv[1], "", 0, &r));
    /* 1600 samples of 1000 in chunks of odd sizes, chunk boundaries split
       samples; then the last chunk */
    static unsigned char pcm[3200];
    for (int i = 0; i < 1600; i++) { pcm[2 * i] = 1000 & 0xFF; pcm[2 * i + 1] = 1000 >> 8; }
    char hdr[32];
    int off = 0, sizes[] = { 1, 999, 1024, 7, 1169 };
    for (int k = 0; k < 5; k++) {
        int n = snprintf(hdr, sizeof(hdr), "%x;ext=1\r\n", sizes[k]);
        send_all(sv[0], hdr, n);
        send_all(sv[0], pcm + off, sizes[k]);
        send_all(sv[0], "\r\n", 2);
        off += sizes[k];
        msleep(5);
    }
    send_all(sv[0], "0\r\n\r\n", 5);
    CHECK(wait_closed(sv[0], 2000));
    CHECK(wait_until(is_idle, 500));
    /* 1600 in -> ~3200 out at 16 kHz, padded to whole frames */
    unsigned int n = rec_len();
    CHECK(n >= 3200 && n <= 3200 + 320);
    int ok = 1;
    for (unsigned int i = 2; i < 3190; i++) if (rec[i] != 1000) { ok = 0; break; }
    CHECK(ok);
    talk_status st;
    talk_get_status(&st);
    CHECK(st.idleEnds == 0);
    close(sv[0]);
    talk_stop();
}

/* Disabled: refused, socket closed, pins never touched; runtime enable and
   volume; open failure and output errors */
static void test_disabled_and_errors(void) {
    fb_reset();
    talk_config c = base_config();
    c.enable = false;
    gpio_mark("gpio64/direction", "untouched");
    gpio_mark("gpio66/direction", "untouched");
    talk_release_pins(&c);
    CHECK(gpio_is("gpio64/direction", "untouched"));
    int fds0 = open_fds();
    CHECK(!talk_init(&fake, &c));
    int sv[2];
    pair(sv);
    talk_request r = { .codec = TALK_CODEC_ALAW, .inRate = 8000, .contentLength = -1 };
    CHECK(talk_start(sv[1], NULL, 0, &r) == -1);
    CHECK(wait_closed(sv[0], 500));
    close(sv[0]);
    CHECK(gpio_is("gpio64/direction", "untouched"));
    CHECK(!talk_enabled());

    /* Enable at runtime, change the volume while playing, disable mid-session */
    talk_set_enable(true);
    CHECK(talk_enabled());
    pair(sv);
    CHECK(!talk_start(sv[1], NULL, 0, &r));
    unsigned char body[800];
    memset(body, 0xD5, sizeof(body));
    send_all(sv[0], body, sizeof(body));
    CHECK(wait_until(is_active, 500));
    talk_set_volume(80);
    msleep(100);
    CHECK(fb_get(&fbVolume) == 80);
    talk_set_enable(false);
    CHECK(wait_closed(sv[0], 500));
    CHECK(wait_until(is_released, 500));
    CHECK(gpio_is("gpio64/direction", "in"));
    close(sv[0]);

    /* The output does not open: talker closed, nothing driven */
    talk_set_enable(true);
    gpio_mark("gpio64/direction", "untouched");
    pthread_mutex_lock(&fbMtx); fbFailOpen = 1; pthread_mutex_unlock(&fbMtx);
    pair(sv);
    CHECK(!talk_start(sv[1], NULL, 0, &r));
    CHECK(wait_closed(sv[0], 500));
    CHECK(gpio_is("gpio64/direction", "untouched"));
    close(sv[0]);
    talk_status st;
    talk_get_status(&st);
    CHECK(st.errors == 1);

    /* Output errors: a few are tolerated, a run of them closes the output */
    pthread_mutex_lock(&fbMtx); fbFailOpen = 0; fbErrors = 5; pthread_mutex_unlock(&fbMtx);
    pair(sv);
    CHECK(!talk_start(sv[1], NULL, 0, &r));
    send_all(sv[0], body, sizeof(body));
    msleep(200);
    CHECK(rec_len() >= 640);
    pthread_mutex_lock(&fbMtx); fbErrors = 1000; pthread_mutex_unlock(&fbMtx);
    send_all(sv[0], body, sizeof(body));
    CHECK(wait_closed(sv[0], 1500));
    CHECK(wait_until(is_released, 500));
    CHECK(gpio_is("gpio64/direction", "in"));
    talk_get_status(&st);
    CHECK(st.errors == 2);
    pthread_mutex_lock(&fbMtx); fbErrors = 0; pthread_mutex_unlock(&fbMtx);
    close(sv[0]);

    /* Bad rate refused */
    pair(sv);
    talk_request bad = r;
    bad.inRate = 4000;
    CHECK(talk_start(sv[1], NULL, 0, &bad) == -1);
    CHECK(wait_closed(sv[0], 200));
    close(sv[0]);

    talk_stop();
    talk_stop();                              /* idempotent */
    CHECK(open_fds() == fds0);

    /* Not running at all: refused and closed */
    pair(sv);
    CHECK(talk_start(sv[1], NULL, 0, &r) == -1);
    CHECK(wait_closed(sv[0], 200));
    close(sv[0]);
    CHECK(!talk_supported());
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    gpio_setup();
    test_g711();
    test_live_idle();
    test_preempt();
    test_clip();
    test_live_drop();
    test_chunked_resample();
    test_disabled_and_errors();
    CHECK_DONE();
}
