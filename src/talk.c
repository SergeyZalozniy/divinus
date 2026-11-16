#include "talk.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "g711.h"
#include "hal/macros.h"

#define TALK_READ_SIZE 2048
#define TALK_MAX_RATIO 12            /* 8 kHz in, up to 96 kHz out */
#define TALK_OUT_ERRORS_MAX 20       /* consecutive write errors before giving up */

enum {
    S_DONE,          /* EOF or Content-Length reached, all played */
    S_IDLE,          /* no data for idleMs */
    S_PREEMPT,       /* a new talker took over */
    S_FLUSH,         /* disabled through the API */
    S_QUIT,          /* talk_stop() */
    S_OUTERR         /* the output failed */
};

static const char *endName[] = {
    "finished", "idle", "preempted", "disabled", "stopped", "output error"
};

typedef struct {
    int fd;
    unsigned char *pre;
    size_t preLen;
    talk_request req;
    char peer[64];
} talk_pending;

/* Request body decoder state of one session */
typedef struct {
    talk_pending in;
    long remaining;          /* < 0 open-ended */
    bool live;
    int carry;               /* s16le: low byte waiting for its high byte, or -1 */
    /* chunked transfer coding */
    int chState;
    unsigned long chLeft;
    bool chDigits;
    /* linear resampler, 16.16 fixed point */
    uint32_t pos, step;
    short last;
    bool eof, bad;
} talk_session;

static pthread_mutex_t talkMtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t talkPid;
static bool running = false, quit = false, flushReq = false, volumeDirty = false;
static const talk_backend *backend = NULL;
static talk_config cfg;
static int wakeFds[2] = { -1, -1 };
static talk_pending pend = { .fd = -1 };
static talk_status status;

/* Worker-only state */
static unsigned int outRate, frameSamples, ringCap, liveCap;
static short *ring, *frameBuf, *decBuf, *rsBuf;
static unsigned int ringHead, ringCount;

static unsigned long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void wake(void) {
    if (wakeFds[1] >= 0) {
        char c = 1;
        ssize_t r = write(wakeFds[1], &c, 1);
        (void)r;
    }
}

static void drain_wake(void) {
    char buf[64];
    while (read(wakeFds[0], buf, sizeof(buf)) > 0);
}

static void close_client(int fd) {
    if (fd < 0) return;
    shutdown(fd, SHUT_RDWR);
    close(fd);
}

static void free_pending(talk_pending *p) {
    close_client(p->fd);
    p->fd = -1;
    free(p->pre);
    p->pre = NULL;
    p->preLen = 0;
}

/* ---------- amplifier pins (sysfs) ---------- */

static int write_file(const char *path, const char *value) {
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, value, strlen(value));
    int err = n < 0 ? errno : 0;
    close(fd);
    if (n < 0) {
        errno = err;
        return -1;
    }
    return 0;
}

static const char *gpio_root(const talk_config *c) {
    return c->gpioRoot ? c->gpioRoot : "/sys/class/gpio";
}

static void amp_set(const talk_config *c, bool on) {
    char path[160], num[16];

    for (int i = 0; i < c->pinCount; i++) {
        int pin = c->pins[i];
        snprintf(num, sizeof(num), "%d", pin);
        if (on) {
            snprintf(path, sizeof(path), "%s/export", gpio_root(c));
            if (write_file(path, num) && errno != EBUSY)
                HAL_WARNING("talk", "Exporting GPIO %d failed: %s\n", pin, strerror(errno));
            /* high/low sets the direction and the level in one write */
            snprintf(path, sizeof(path), "%s/gpio%d/direction", gpio_root(c), pin);
            if (write_file(path, c->invert[i] ? "low" : "high"))
                HAL_WARNING("talk", "Driving GPIO %d failed: %s\n", pin, strerror(errno));
        } else {
            snprintf(path, sizeof(path), "%s/gpio%d/direction", gpio_root(c), pin);
            if (write_file(path, "in") && errno != ENOENT)
                HAL_WARNING("talk", "Releasing GPIO %d failed: %s\n", pin, strerror(errno));
            snprintf(path, sizeof(path), "%s/unexport", gpio_root(c));
            write_file(path, num);
        }
    }
}

void talk_release_pins(const talk_config *config) {
    if (!config || !config->enable) return;
    amp_set(config, false);
}

/* ---------- decoding ---------- */

size_t talk_decode(talk_codec codec, const unsigned char *in, size_t len,
    short *out, int *carry) {
    size_t n = 0;

    switch (codec) {
        case TALK_CODEC_ALAW:
            for (size_t i = 0; i < len; i++) out[n++] = g711_alaw_decode(in[i]);
            break;
        case TALK_CODEC_ULAW:
            for (size_t i = 0; i < len; i++) out[n++] = g711_ulaw_decode(in[i]);
            break;
        case TALK_CODEC_S16LE:
            for (size_t i = 0; i < len; i++) {
                if (*carry < 0) *carry = in[i];
                else {
                    out[n++] = (short)(uint16_t)(*carry | (in[i] << 8));
                    *carry = -1;
                }
            }
            break;
    }
    return n;
}

enum { CH_SIZE, CH_EXT, CH_DATA, CH_DATA_END, CH_DONE };

/* Strips the chunked transfer coding in place, returns the data bytes */
static size_t dechunk(talk_session *s, unsigned char *buf, size_t len) {
    size_t out = 0;

    for (size_t i = 0; i < len && !s->eof && !s->bad; i++) {
        unsigned char c = buf[i];
        switch (s->chState) {
            case CH_SIZE:
            case CH_EXT:
                if (c == '\n') {
                    if (!s->chDigits) break;      /* stray blank line */
                    if (!s->chLeft) {
                        s->eof = true;            /* last chunk, trailer ignored */
                        s->chState = CH_DONE;
                    } else
                        s->chState = CH_DATA;
                    s->chDigits = false;
                } else if (s->chState == CH_SIZE) {
                    int v = -1;
                    if (c >= '0' && c <= '9') v = c - '0';
                    else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
                    if (v >= 0) {
                        if (s->chLeft > 0xFFFFFF) { s->bad = true; break; }
                        s->chLeft = s->chLeft * 16 + v;
                        s->chDigits = true;
                    } else if (c == ';' || c == ' ' || c == '\t' || c == '\r')
                        s->chState = CH_EXT;
                    else
                        s->bad = true;
                }
                break;
            case CH_DATA:
                buf[out++] = c;
                if (!--s->chLeft) s->chState = CH_DATA_END;
                break;
            case CH_DATA_END:
                if (c == '\n') {
                    s->chState = CH_SIZE;
                    s->chLeft = 0;
                } else if (c != '\r')
                    s->bad = true;
                break;
        }
    }
    return out;
}

static size_t resample(talk_session *s, const short *in, size_t n, short *out) {
    size_t k = 0;

    if (s->step == 65536) {
        memcpy(out, in, n * sizeof(*in));
        return n;
    }
    for (size_t i = 0; i < n; i++) {
        int x = in[i];
        while (s->pos < 65536) {
            out[k++] = (short)(s->last + (((int64_t)(x - s->last) * s->pos) >> 16));
            s->pos += s->step;
        }
        s->pos -= 65536;
        s->last = x;
    }
    return k;
}

/* Counters are read by talk_get_status() from other threads */
static void count(unsigned long long *counter, unsigned int n) {
    pthread_mutex_lock(&talkMtx);
    *counter += n;
    pthread_mutex_unlock(&talkMtx);
}

static void ring_drop(unsigned int n) {
    if (n > ringCount) n = ringCount;
    ringHead = (ringHead + n) % ringCap;
    ringCount -= n;
    count(&status.samplesDropped, n);
}

/* The ring holds up to 1 s; the live limit is applied after the output had
   its turn (run_session), so a burst read in one go is not cut short */
static void ring_push(const short *pcm, size_t n) {
    unsigned int dropped = 0;
    for (size_t i = 0; i < n; i++) {
        if (ringCount >= ringCap) {
            ringHead = (ringHead + 1) % ringCap;
            ringCount--;
            dropped++;
        }
        ring[(ringHead + ringCount) % ringCap] = pcm[i];
        ringCount++;
    }
    if (dropped) count(&status.samplesDropped, dropped);
}

/* Request body bytes -> output samples in the ring */
static void feed(talk_session *s, unsigned char *buf, size_t len) {
    if (s->remaining >= 0) {
        if ((long)len > s->remaining) len = s->remaining;
        s->remaining -= len;
        if (!s->remaining) s->eof = true;
    }
    if (s->in.req.chunked) len = dechunk(s, buf, len);
    if (s->bad) s->eof = true;

    while (len) {
        size_t part = len > TALK_READ_SIZE ? TALK_READ_SIZE : len;
        size_t n = talk_decode(s->in.req.codec, buf, part, decBuf, &s->carry);
        n = resample(s, decBuf, n, rsBuf);
        ring_push(rsBuf, n);
        buf += part;
        len -= part;
    }
}

/* Takes a frame from the ring (zero padded) and offers it to the output */
static int output_step(bool eof, int *errors) {
    while (ringCount >= frameSamples || (eof && ringCount)) {
        unsigned int n = ringCount < frameSamples ? ringCount : frameSamples;
        for (unsigned int i = 0; i < n; i++)
            frameBuf[i] = ring[(ringHead + i) % ringCap];
        if (n < frameSamples)
            memset(frameBuf + n, 0, (frameSamples - n) * sizeof(*frameBuf));

        int ret = backend->write(frameBuf, frameSamples, 0);
        if (ret == 0) {
            ringHead = (ringHead + n) % ringCap;
            ringCount -= n;
            count(&status.samplesPlayed, n);
            *errors = 0;
            continue;
        }
        if (ret < 0 && ++*errors >= TALK_OUT_ERRORS_MAX)
            return -1;
        return 1;
    }
    return 0;
}

static int check_interrupt(void) {
    int ret = -1, volume = -1;
    pthread_mutex_lock(&talkMtx);
    if (quit) ret = S_QUIT;
    else if (flushReq) ret = S_FLUSH;
    else if (pend.fd >= 0) ret = S_PREEMPT;
    if (volumeDirty) {
        volumeDirty = false;
        volume = cfg.volume;
    }
    pthread_mutex_unlock(&talkMtx);
    if (volume >= 0) backend->volume(volume);
    return ret;
}

static int run_session(talk_session *s, unsigned int idleMs) {
    static unsigned char buf[TALK_READ_SIZE];
    unsigned long long lastRx = now_ms();
    int errors = 0;

    if (s->in.preLen) {
        feed(s, s->in.pre, s->in.preLen);
        lastRx = now_ms();
    }

    for (;;) {
        int intr = check_interrupt();
        if (intr >= 0) return intr;

        int out = output_step(s->eof, &errors);
        if (out < 0) return S_OUTERR;
        if (s->eof && !ringCount) return S_DONE;
        /* Live: whatever the output could not take beyond queueMs is too
           old to be worth playing, keep the newest */
        if (s->live && ringCount > liveCap) ring_drop(ringCount - liveCap);

        /* A clip is read only as fast as it plays; a live stream is always
           drained, its queue drops the oldest samples instead */
        size_t want = TALK_READ_SIZE;
        if (!s->live) {
            unsigned long room = ringCap - ringCount;
            unsigned long inRoom = (unsigned long)((uint64_t)room * s->in.req.inRate / outRate);
            if (s->in.req.codec == TALK_CODEC_S16LE) inRoom *= 2;
            if (inRoom < want) want = inRoom;
            if (want < 64) want = 0;
        }

        struct pollfd pfd[2] = {
            { .fd = wakeFds[0], .events = POLLIN },
            { .fd = s->eof || !want ? -1 : s->in.fd, .events = POLLIN }
        };
        int timeout = out > 0 || !want || s->eof ? 10 : 50;
        int ready = poll(pfd, 2, timeout);
        if (ready < 0 && errno != EINTR) return S_DONE;

        if (pfd[0].revents & POLLIN) drain_wake();

        if (pfd[1].fd >= 0 && pfd[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = recv(s->in.fd, buf, want, MSG_DONTWAIT);
            if (n > 0) {
                lastRx = now_ms();
                feed(s, buf, n);
            } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
                s->eof = true;
        }

        if (!s->eof && now_ms() - lastRx >= idleMs) return S_IDLE;
    }
}

static int output_open(void) {
    if (backend->open(&outRate, &frameSamples) || !outRate || !frameSamples)
        return -1;

    ringCap = outRate;                         /* 1 s */
    if (ringCap < frameSamples * 4) ringCap = frameSamples * 4;
    liveCap = (unsigned int)((uint64_t)outRate * (cfg.queueMs ? cfg.queueMs : TALK_QUEUE_MS) / 1000);
    if (liveCap < frameSamples * 2) liveCap = frameSamples * 2;
    if (liveCap > ringCap) liveCap = ringCap;

    ring = malloc(ringCap * sizeof(*ring));
    frameBuf = malloc(frameSamples * sizeof(*frameBuf));
    decBuf = malloc(TALK_READ_SIZE * sizeof(*decBuf));
    rsBuf = malloc((TALK_READ_SIZE * TALK_MAX_RATIO + 4) * sizeof(*rsBuf));
    if (!ring || !frameBuf || !decBuf || !rsBuf) {
        backend->close();
        free(ring); free(frameBuf); free(decBuf); free(rsBuf);
        ring = frameBuf = decBuf = rsBuf = NULL;
        return -1;
    }
    ringHead = ringCount = 0;
    return 0;
}

static void output_close(void) {
    backend->clear();
    backend->close();
    free(ring); free(frameBuf); free(decBuf); free(rsBuf);
    ring = frameBuf = decBuf = rsBuf = NULL;
    ringHead = ringCount = 0;
}

static void *talk_thread(void *arg) {
    bool outOpen = false, amp = false;
    unsigned long long holdUntil = 0;
    (void)arg;

    pthread_mutex_lock(&talkMtx);
    while (!quit) {
        talk_config c = cfg;

        if (flushReq) {
            flushReq = false;
            pthread_mutex_unlock(&talkMtx);
            if (amp) amp_set(&c, false);
            if (outOpen) output_close();
            amp = outOpen = false;
            pthread_mutex_lock(&talkMtx);
            status.ampOn = status.outputOpen = false;
            continue;
        }

        if (volumeDirty && outOpen) {
            volumeDirty = false;
            pthread_mutex_unlock(&talkMtx);
            backend->volume(c.volume);
            pthread_mutex_lock(&talkMtx);
            continue;
        }

        if (pend.fd < 0) {
            int timeout = -1;
            if (outOpen || amp) {
                unsigned long long now = now_ms();
                if (now >= holdUntil) {
                    pthread_mutex_unlock(&talkMtx);
                    if (amp) amp_set(&c, false);
                    if (outOpen) output_close();
                    HAL_INFO("talk", "Speaker released\n");
                    amp = outOpen = false;
                    pthread_mutex_lock(&talkMtx);
                    status.ampOn = status.outputOpen = false;
                    continue;
                }
                timeout = (int)(holdUntil - now);
            }
            pthread_mutex_unlock(&talkMtx);
            struct pollfd pfd = { .fd = wakeFds[0], .events = POLLIN };
            if (poll(&pfd, 1, timeout) > 0) drain_wake();
            pthread_mutex_lock(&talkMtx);
            continue;
        }

        talk_session s;
        memset(&s, 0, sizeof(s));
        s.in = pend;
        pend.fd = -1;
        pend.pre = NULL;
        pend.preLen = 0;
        status.active = true;
        status.sessions++;
        pthread_mutex_unlock(&talkMtx);

        if (!outOpen) {
            if (output_open()) {
                HAL_DANGER("talk", "Opening the audio output failed, closing the talker\n");
                free_pending(&s.in);
                pthread_mutex_lock(&talkMtx);
                status.active = false;
                status.errors++;
                continue;
            }
            outOpen = true;
            pthread_mutex_lock(&talkMtx);
            unsigned int volume = cfg.volume;
            volumeDirty = false;
            status.outputOpen = true;
            pthread_mutex_unlock(&talkMtx);
            backend->volume(volume);
        }
        if (!amp && c.pinCount) {
            amp_set(&c, true);
            amp = true;
            pthread_mutex_lock(&talkMtx);
            status.ampOn = true;
            pthread_mutex_unlock(&talkMtx);
        }

        s.live = s.in.req.contentLength <= 0 && !s.in.req.keepAll;
        s.remaining = s.in.req.contentLength > 0 && !s.in.req.chunked ? s.in.req.contentLength : -1;
        s.carry = -1;
        s.chState = CH_SIZE;
        s.step = (uint32_t)(((uint64_t)s.in.req.inRate << 16) / outRate);
        if (!s.step) s.step = 1;
        ringHead = ringCount = 0;

        HAL_INFO("talk", "Talker %s connected (%s%s, %u Hz -> %u Hz, %s)\n",
            s.in.peer[0] ? s.in.peer : "?",
            s.in.req.codec == TALK_CODEC_ALAW ? "G.711 A-law" :
            s.in.req.codec == TALK_CODEC_ULAW ? "G.711 mu-law" : "s16le",
            s.in.req.chunked ? ", chunked" : "",
            s.in.req.inRate, outRate, s.live ? "live" : "whole");

        int end = run_session(&s, c.idleMs ? c.idleMs : TALK_IDLE_MS);
        free_pending(&s.in);
        HAL_INFO("talk", "Talker %s %s\n", s.in.peer[0] ? s.in.peer : "?", endName[end]);

        if (end == S_PREEMPT) backend->clear();
        if (end == S_OUTERR) {
            if (amp) amp_set(&c, false);
            output_close();
            amp = outOpen = false;
        }
        /* The output still plays what it holds, keep the amplifier on for
           that plus the hold time */
        holdUntil = now_ms() + c.holdMs + 250;

        pthread_mutex_lock(&talkMtx);
        status.active = false;
        if (end == S_PREEMPT) status.preempted++;
        if (end == S_IDLE) status.idleEnds++;
        if (end == S_OUTERR) {
            status.errors++;
            status.ampOn = status.outputOpen = false;
        }
    }

    free_pending(&pend);
    pthread_mutex_unlock(&talkMtx);
    if (amp) amp_set(&cfg, false);
    if (outOpen) output_close();
    pthread_mutex_lock(&talkMtx);
    status.ampOn = status.outputOpen = status.active = false;
    pthread_mutex_unlock(&talkMtx);
    return NULL;
}

int talk_init(const talk_backend *be, const talk_config *config) {
    if (running) return 0;
    if (!be) return -1;

    if (pipe(wakeFds)) return -1;
    for (int i = 0; i < 2; i++) {
        fcntl(wakeFds[i], F_SETFL, fcntl(wakeFds[i], F_GETFL, 0) | O_NONBLOCK);
        fcntl(wakeFds[i], F_SETFD, FD_CLOEXEC);
    }

    pthread_mutex_lock(&talkMtx);
    backend = be;
    cfg = *config;
    if (cfg.pinCount > TALK_MAX_PINS) cfg.pinCount = TALK_MAX_PINS;
    if (cfg.volume > 100) cfg.volume = 100;
    quit = flushReq = volumeDirty = false;
    memset(&status, 0, sizeof(status));
    pthread_mutex_unlock(&talkMtx);

    if (pthread_create(&talkPid, NULL, talk_thread, NULL)) {
        close(wakeFds[0]); close(wakeFds[1]);
        wakeFds[0] = wakeFds[1] = -1;
        return -1;
    }
    pthread_mutex_lock(&talkMtx);
    running = true;
    status.running = true;
    pthread_mutex_unlock(&talkMtx);
    return 0;
}

void talk_stop(void) {
    pthread_mutex_lock(&talkMtx);
    if (!running) {
        pthread_mutex_unlock(&talkMtx);
        return;
    }
    quit = true;
    pthread_mutex_unlock(&talkMtx);
    wake();
    pthread_join(talkPid, NULL);

    pthread_mutex_lock(&talkMtx);
    running = false;
    status.running = false;
    backend = NULL;
    pthread_mutex_unlock(&talkMtx);
    close(wakeFds[0]); close(wakeFds[1]);
    wakeFds[0] = wakeFds[1] = -1;
}

bool talk_supported(void) {
    pthread_mutex_lock(&talkMtx);
    bool ret = running && backend;
    pthread_mutex_unlock(&talkMtx);
    return ret;
}

bool talk_enabled(void) {
    pthread_mutex_lock(&talkMtx);
    bool ret = running && cfg.enable;
    pthread_mutex_unlock(&talkMtx);
    return ret;
}

bool talk_active(void) {
    return __atomic_load_n(&status.active, __ATOMIC_RELAXED);
}

void talk_get_status(talk_status *out) {
    pthread_mutex_lock(&talkMtx);
    *out = status;
    pthread_mutex_unlock(&talkMtx);
}

void talk_set_enable(bool enable) {
    pthread_mutex_lock(&talkMtx);
    bool was = cfg.enable;
    cfg.enable = enable;
    if (was && !enable && running) {
        flushReq = true;
        free_pending(&pend);
    }
    pthread_mutex_unlock(&talkMtx);
    wake();
}

void talk_flush(void) {
    pthread_mutex_lock(&talkMtx);
    if (running) {
        flushReq = true;
        free_pending(&pend);
    }
    pthread_mutex_unlock(&talkMtx);
    wake();
}

void talk_set_volume(unsigned int percent) {
    if (percent > 100) percent = 100;
    pthread_mutex_lock(&talkMtx);
    cfg.volume = percent;
    volumeDirty = true;
    pthread_mutex_unlock(&talkMtx);
    wake();
}

int talk_start(int fd, const char *pre, size_t preLen, const talk_request *req) {
    talk_pending p = { .fd = fd };

    /* 8 kHz and up keeps the resampler's output within TALK_MAX_RATIO */
    if (req->inRate < 8000 || req->inRate > 96000) {
        close_client(fd);
        return -1;
    }
    p.req = *req;
    p.req.peer = NULL;
    if (req->peer) snprintf(p.peer, sizeof(p.peer), "%s", req->peer);
    if (preLen) {
        if (!(p.pre = malloc(preLen))) {
            close_client(fd);
            return -1;
        }
        memcpy(p.pre, pre, preLen);
        p.preLen = preLen;
    }

    pthread_mutex_lock(&talkMtx);
    if (!running || quit || !cfg.enable) {
        pthread_mutex_unlock(&talkMtx);
        free_pending(&p);
        return -1;
    }
    if (pend.fd >= 0) {
        /* Replaced before the worker took it */
        free_pending(&pend);
        status.preempted++;
    }
    pend = p;
    pthread_mutex_unlock(&talkMtx);
    wake();
    return 0;
}
