#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Speaker / talkback: one HTTP client at a time streams G.711 (or raw
   s16le PCM) to the camera's audio output. A worker thread owns the output
   device and the amplifier pins; the HTTP server only hands it the socket.

   - A new talker preempts the current one (its socket is closed).
   - A session ends on EOF, after Content-Length bytes, on a read error, or
     after TALK_IDLE_MS without data.
   - Open-ended streams (no Content-Length, or chunked) are live: what the
     output cannot take beyond queueMs is dropped, oldest first, so a network
     burst does not turn into lasting delay. A clip with a Content-Length (or
     keepAll) is played in full at the output's pace (TCP backpressure).
   - The amplifier pins are driven before the first frame and released
     (back to input, unexported) holdMs after the last session ended; the
     output device is closed at the same time. */

#define TALK_MAX_PINS 4
#define TALK_IDLE_MS 1500
#define TALK_QUEUE_MS 200

typedef enum {
    TALK_CODEC_ALAW,
    TALK_CODEC_ULAW,
    TALK_CODEC_S16LE
} talk_codec;

typedef struct {
    /* Opens the output; sets its sample rate and the samples per frame
       that write() takes. 0 on success. */
    int (*open)(unsigned int *rate, unsigned int *frameSamples);
    /* Queues exactly frameSamples samples: 0 queued, 1 output full (try
       again later), < 0 error (the output is closed and reopened). */
    int (*write)(const short *pcm, unsigned int samples, int timeoutMs);
    /* Drops what is queued in the output */
    void (*clear)(void);
    void (*close)(void);
    /* 0..100 */
    int (*volume)(unsigned int percent);
} talk_backend;

typedef struct {
    bool enable;
    int pins[TALK_MAX_PINS];
    bool invert[TALK_MAX_PINS];
    int pinCount;
    unsigned int holdMs;
    unsigned int volume;
    unsigned int idleMs;     /* 0 = TALK_IDLE_MS */
    unsigned int queueMs;    /* 0 = TALK_QUEUE_MS */
    const char *gpioRoot;    /* NULL = /sys/class/gpio */
} talk_config;

typedef struct {
    talk_codec codec;
    unsigned int inRate;     /* sample rate of the request body */
    long contentLength;      /* < 0 = open-ended */
    bool chunked;            /* Transfer-Encoding: chunked */
    bool keepAll;            /* open-ended, but play everything (no drops) */
    const char *peer;        /* for the log, may be NULL */
} talk_request;

typedef struct {
    bool running;            /* worker thread up */
    bool active;             /* a talker is connected */
    bool outputOpen;
    bool ampOn;
    unsigned long sessions, preempted, idleEnds, errors;
    unsigned long long samplesPlayed, samplesDropped;
} talk_status;

/* Starts the worker. backend == NULL: unsupported (talk_start fails). */
int talk_init(const talk_backend *backend, const talk_config *config);
/* Ends any session, clears and closes the output, releases the pins and
   joins the worker. Safe to call when not running. */
void talk_stop(void);
/* Releases the configured pins (input, unexported) without the worker;
   used at start to undo a crashed run that left the amplifier on. */
void talk_release_pins(const talk_config *config);

bool talk_supported(void);
bool talk_enabled(void);
bool talk_active(void);
void talk_get_status(talk_status *status);

/* Runtime switches (API). Disabling ends the session and closes the
   output; the volume applies to a running output at once. */
void talk_set_enable(bool enable);
/* Ends the session and closes the output (e.g. the capture rate changed);
   the next talker reopens it */
void talk_flush(void);
void talk_set_volume(unsigned int percent);

/* Hands a connected client to the worker. Takes ownership of fd in every
   case (closed on failure). pre/preLen: body bytes already read with the
   headers (copied). Returns 0 on success. */
int talk_start(int fd, const char *pre, size_t preLen, const talk_request *req);

/* Decoding helpers, exposed for tests */
size_t talk_decode(talk_codec codec, const unsigned char *in, size_t len,
    short *out, int *carry);
