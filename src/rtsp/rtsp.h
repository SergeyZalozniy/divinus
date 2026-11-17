#ifndef _RTSP_PRIV_H
#define _RTSP_PRIV_H

#include <sys/socket.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <time.h>

#include "rtsp_server.h"

#include "common.h"
#include "rfc.h"
#include "list.h"
#include "thread.h"
#include "bufpool.h"
#include "mime.h"

/******************************************************************************
 *              DEFINITIONS
 ******************************************************************************/
#define __RTSP_TCP_BUF_SIZE 4096
#define __CONNECTION_QUEUE_SIZE 16

#define __TERM  "\r\n"
#define SCMP(id,s) (strncasecmp(id,s,strlen(id)) == 0)
#define STR_KEY_NUM(buf, key, num) do {  \
		char *__point = NULL; \
		if ((__point=strstr(buf, key))) { \
			num = strtoul(__point+strlen(key), NULL, 10);  \
		} else { \
			num = 0; \
		} \
}while(0)

enum __connection_state_e {
    __CON_S_INIT = 0,
    __CON_S_READY,
    __CON_S_PLAYING,
    __CON_S_RECORDING,
    __CON_S_DISCONNECTED,
    __CON_S_COUNT
};

enum __parser_state_e {
    __PARSER_S_INIT = 0,
    __PARSER_S_CSEQ,
    __PARSER_S_TRANSPORT,
    __PARSER_S_SESSION,
    __PARSER_S_RANGE,
    __PARSER_S_ERROR,
    __PARSER_S_COUNT
};

enum __method_e {
    __METHOD_OPTIONS,
    __METHOD_DESCRIBE,
    __METHOD_SETUP,
    __METHOD_PLAY,
    __METHOD_TEARDOWN,
    __METHOD_PAUSE,
    __METHOD_RECORDING,
    __METHOD_AUTH,
    __METHOD_NONE,
    __METHOD_COUNT
};

/******************************************************************************
 *              DATA STRUCTURES
 ******************************************************************************/
struct __time_stat_t {
    struct timeval prev_tv;
    unsigned long long avg;
    unsigned long long total_cnt;
    unsigned long long jitter_mask;
    unsigned int cnt;
    unsigned int ts_offset;
};

typedef struct {
    int server_rtcp_fd;
    int server_rtp_fd;
    unsigned int client_port_rtp;
    unsigned int client_port_rtcp;
    unsigned int server_port_rtp;
    unsigned int server_port_rtcp;
    unsigned int range_start;
    unsigned int range_end;
    unsigned int rtcp_octet;
    unsigned int rtcp_packet_cnt;
    int rtcp_tick;
    int rtcp_tick_org;
    unsigned short rtp_seq;
    unsigned int rtp_timestamp;
    char is_tcp;
    unsigned char channel_rtp;
    unsigned char channel_rtcp;
} transport_t;

struct connection_item_t {
    struct sockaddr_in addr;
    FILE *fp_tcp_read;
    FILE *fp_tcp_write;
    int client_fd;
    int track_id;
    int stream_id;
    int cseq;

    transport_t trans[2];

    enum __connection_state_e con_state;
    enum __parser_state_e parser_state;
    enum __method_e method;
    bufpool_handle pool;
    unsigned long long session_id;
    unsigned long long given_session_id;
    unsigned int ssrc;
    pthread_mutex_t write_mutex;
    /* Interleaved (TCP) output is staged here and written with one send()
     * per frame: on small SoCs a send() costs ~100 us whatever its size */
    unsigned char *tx_buf;
    unsigned int tx_len;
    /* Set once by a sender thread when the client stopped taking data: no
     * more media is queued for it and the RTSP thread disconnects it */
    char tx_dead;
    struct list_t list_entry;
};
#define RTSP_TX_BATCH (64 * 1024)
/* An interleaved client whose socket takes no byte for this long is dropped.
 * Its kernel buffer (~1 MB, see the accept path) is already full by then, so
 * it is seconds behind; waiting longer only holds the encoder thread, and
 * every other client with it. */
#define RTSP_TX_STALL_MS 2000

struct transfer_item_t {
    struct list_t list_entry;
    struct connection_item_t *con;
    bufpool_handle pool;
};

/* Parameter sets of one video stream, collected from its NAL units */
struct __rtsp_video_t {
    char isH265;
    mime_encoded_handle sprop_vps_b64;
    mime_encoded_handle sprop_sps_b64;
    mime_encoded_handle sprop_pps_b64;
    mime_encoded_handle sprop_sps_b16;
};

struct __rtsp_obj_t {
    pthread_mutex_t mutex;
    struct list_head_t con_list;
    threadpool_handle pool;
    bufpool_handle con_pool;
    bufpool_handle transfer_pool;
    unsigned short port;
    struct __time_stat_t stat;
    unsigned char audioPt;
    struct __rtsp_video_t video[RTSP_MAXIMUM_STREAMS];
    int streams;
    unsigned ctx; /* for rand_r */
    int con_num;
    unsigned char max_con;
    int priority;
    char isAuthOn;
    char user[32];
    char pass[32];
};

struct sock_select_t {
    struct timeval timeout;
    fd_set rfds;
    fd_set wfds;
    fd_set efds;
    int nfds;
    rtsp_handle h_rtsp;
};

/******************************************************************************
 *              FUNCTION DECLARATIONS
 ******************************************************************************/
static inline void rtsp_lock(rtsp_handle h);
static inline void rtsp_unlock(rtsp_handle h);
static inline int __read_line(struct connection_item_t *p, char *buf);
static inline int __transfer_item_cleaner(struct list_t *e);
static inline void __tcp_drop(struct connection_item_t *con, const char *why);
static inline int __tcp_send_all(struct connection_item_t *con, const void *buf, size_t len);

/******************************************************************************
 *              INLINE FUNCTIONS
 ******************************************************************************/
static inline void rtsp_lock(rtsp_handle h)
{
    pthread_mutex_lock(&h->mutex);
}

static inline void rtsp_unlock(rtsp_handle h)
{
    pthread_mutex_unlock(&h->mutex);
}

static inline int __read_line(struct connection_item_t *p, char *buf)
{
    /* we set the socket to non-blocking */
    if (fgets(buf, __RTSP_TCP_BUF_SIZE, p->fp_tcp_read) == NULL)
	{
        /* unexpected end. we do not expect it */
        if (p->parser_state == __PARSER_S_INIT) {
            /* when this selected sd is EOF at first glance, it's dead */
            DBG("disconnected\n");
        } else {
            /* corrupted message. nothing to be done */
            ERR("message end before delimiter\n");
        }

        p->con_state = __CON_S_DISCONNECTED;
        ASSERT(bufpool_detach(p->pool, p) == SUCCESS, ERR("connection detach failed\n"));
        return FALSE;
    }

    DBG(">%s", buf);

    /* check end of request */
    return !(SCMP(__TERM, buf));
}

static inline int __tcp_is_dead(struct connection_item_t *con)
{
    return __atomic_load_n(&con->tx_dead, __ATOMIC_ACQUIRE);
}

/* Called by a sender thread with con->write_mutex held. Only marks the
 * connection: the RTSP thread owns it and detaches it once (the shutdown wakes
 * its select() with EOF). Linger 0 makes the final close() reset the
 * connection and free the unsent data instead of retransmitting it for
 * minutes as an orphan. */
static inline void __tcp_drop(struct connection_item_t *con, const char *why)
{
    struct linger lg = { 1, 0 };
    char ip[INET_ADDRSTRLEN] = "?";

    if (__tcp_is_dead(con)) return;
    __atomic_store_n(&con->tx_dead, 1, __ATOMIC_RELEASE);

    inet_ntop(AF_INET, &con->addr.sin_addr, ip, sizeof(ip));
    ERR("dropping RTSP client %s:%u: %s\n", ip, ntohs(con->addr.sin_port), why);

    setsockopt(con->client_fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
    shutdown(con->client_fd, SHUT_RD);
}

static inline unsigned long long __tcp_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Writes all of buf to the client's non-blocking socket, called with
 * con->write_mutex held. Waits for room as long as the peer keeps taking
 * data, but gives up and drops the client after RTSP_TX_STALL_MS without a
 * single byte written, or on any socket error. Without that limit a peer that
 * vanished (or stopped reading) kept the calling sender thread here until the
 * kernel gave up on the connection (~15 min of retransmissions), and that
 * thread serves every client. */
static inline int __tcp_send_all(struct connection_item_t *con, const void *buf, size_t len)
{
    size_t sent = 0;
    unsigned long long since = 0;

    if (__tcp_is_dead(con)) return FAILURE;

    while (sent < len) {
        int r = send(con->client_fd, (const char *)buf + sent, len - sent, MSG_NOSIGNAL);
        if (r > 0) {
            sent += r;
            since = 0;
        } else if (r < 0 && errno == EINTR) {
            continue;
        } else if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd p = { .fd = con->client_fd, .events = POLLOUT };
            unsigned long long now = __tcp_now_ms();
            if (!since) since = now;
            if (now - since >= RTSP_TX_STALL_MS) {
                char why[64];
                snprintf(why, sizeof(why), "not reading, send buffer full for %d ms",
                    RTSP_TX_STALL_MS);
                __tcp_drop(con, why);
                return FAILURE;
            }
            poll(&p, 1, 100);
        } else {
            char why[96];
            snprintf(why, sizeof(why), "send: %s", r < 0 ? strerror(errno) : "no progress");
            __tcp_drop(con, why);
            return FAILURE;
        }
    }

    return SUCCESS;
}

static inline unsigned long long __get_random_byte(unsigned *ctx)
{
    return (unsigned long long)(((int)(random())*(*ctx)) % 256);
}

static inline unsigned long long __get_random_llu(unsigned *ctx)
{
    return 0
        | __get_random_byte(ctx)
        | (__get_random_byte(ctx)) << 8
        | (__get_random_byte(ctx)) << 16
        | (__get_random_byte(ctx)) << 24
        | (__get_random_byte(ctx)) << 32
        | (__get_random_byte(ctx)) << 40
        | (__get_random_byte(ctx)) << 48
        | (__get_random_byte(ctx)) << 56;
}

static inline int __transfer_item_cleaner(struct list_t *e)
{
    struct transfer_item_t *p;
    list_upcast(p,e);

    if (p->con) {
        ASSERT(bufpool_detach(p->con->pool,p->con) == SUCCESS,
            return FAILURE);
        p->con = NULL;
    }

    ASSERT(bufpool_detach(p->pool, p) == SUCCESS,
        return FAILURE);

    return SUCCESS;
}

static inline int __get_timestamp_offset(struct __time_stat_t *p_stat, struct timeval *p_tv)
{
    unsigned long long kts;

    if (p_stat->prev_tv.tv_sec == 0) {
        p_stat->prev_tv = *p_tv;
        p_stat->total_cnt = 0;
        p_stat->cnt = 0;
        p_stat->avg = 0;
        p_stat->jitter_mask = 0;
        return SUCCESS;
    }

    /* we fix time stamp offset in 5 years of running on 30fps.. */
    if (p_stat->total_cnt < 0xFFFFFFFFLLU) {
        kts = ((p_tv->tv_sec - p_stat->prev_tv.tv_sec) * 1000000 + (p_tv->tv_usec - p_stat->prev_tv.tv_usec)) * 90;

        p_stat->avg = ((p_stat->avg * p_stat->total_cnt) + kts * 1000) / (p_stat->total_cnt + 1);
        p_stat->prev_tv = *p_tv;
        p_stat->total_cnt += 1;
    }

    p_stat->jitter_mask += p_stat->avg % 1000000;
    p_stat->ts_offset = (p_stat->avg / 1000000);

    if (p_stat->jitter_mask > 1000000) {
        p_stat->ts_offset += 1;
        p_stat->jitter_mask -= 1000000;
    }

    return SUCCESS;
}

#endif
