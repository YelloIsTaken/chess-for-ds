#include "conn.h"

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <dswifi9.h>
#include <nds.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/x509_crt.h>

#include "certs.h"
#include "platform.h"

// --- WiFi -------------------------------------------------------------------------

static bool wifi_inited;

bool wifi_is_connected(void)
{
    return wifi_inited && Wifi_AssocStatus() == ASSOCSTATUS_ASSOCIATED;
}

bool wifi_connect(const char *ssid, const char *password, ProgressFn progress,
                  char *err, size_t errlen)
{
    if (!wifi_inited) {
        if (progress)
            progress("Starting WiFi...");
        if (!Wifi_InitDefault(INIT_ONLY | WIFI_ATTEMPT_DSI_MODE)) {
            snprintf(err, errlen, "Could not initialize WiFi hardware.");
            return false;
        }
        wifi_inited = true;
    }
    if (Wifi_AssocStatus() == ASSOCSTATUS_ASSOCIATED)
        return true;

    if (ssid && *ssid) {
        if (progress)
            progress("Searching for network...");
        Wifi_ScanMode();
        Wifi_AccessPoint ap;
        bool found = false;
        uint32_t t0 = now_ms();
        while (!found && now_ms() - t0 < 10000) {
            sleep_ms(250);
            int n = Wifi_GetNumAP();
            for (int i = 0; i < n; i++) {
                if (Wifi_GetAPData(i, &ap) != WIFI_RETURN_OK)
                    continue;
                if (!strcmp(ap.ssid, ssid)) {
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            snprintf(err, errlen, "Network \"%s\" not found.", ssid);
            return false;
        }
        if (progress)
            progress("Connecting to access point...");
        size_t klen = password ? strlen(password) : 0;
        if (Wifi_ConnectSecureAP(&ap, klen ? password : NULL, klen) != 0) {
            snprintf(err, errlen, "Bad network settings for \"%s\".", ssid);
            return false;
        }
    } else {
        if (Wifi_GetData(WIFIGETDATA_NUMWFCAPS, 0, NULL) <= 0) {
            snprintf(err, errlen,
                     "No saved WiFi connections. Set one up in System Settings "
                     "or put ssid/password in /chessds/config.ini.");
            return false;
        }
        if (progress)
            progress("Connecting using saved WiFi settings...");
        Wifi_AutoConnect();
    }

    uint32_t t0 = now_ms();
    int last = -1;
    while (now_ms() - t0 < 40000) {
        int st = Wifi_AssocStatus();
        if (st == ASSOCSTATUS_ASSOCIATED)
            return true;
        if (st == ASSOCSTATUS_CANNOTCONNECT)
            break;
        if (st != last && progress) {
            static const char *names[] = { "Disconnected", "Searching...", "Authenticating...",
                                           "Associating...", "Getting IP address (DHCP)...",
                                           "Connected", "Cannot connect" };
            progress(st >= 0 && st <= 6 ? names[st] : "Connecting...");
            last = st;
        }
        sleep_ms(50);
    }
    Wifi_DisconnectAP();
    snprintf(err, errlen, "%s",
             isDSiMode() ? "Could not connect to the access point. Check the password."
                         : "Could not connect. Note: in DS mode only open/WEP networks "
                           "work; WPA/WPA2 needs a DSi or 3DS.");
    return false;
}

// --- TLS ------------------------------------------------------------------------------

static mbedtls_ssl_config ssl_conf;
static mbedtls_ctr_drbg_context drbg;
static mbedtls_entropy_context entropy;
static mbedtls_x509_crt ca_chain;
static bool tls_ready;
static bool ignore_clock;
static mbedtls_ssl_session saved_session;
static bool have_session;

static int verify_cb(void *ctx, mbedtls_x509_crt *crt, int depth, uint32_t *flags)
{
    (void)ctx;
    (void)crt;
    (void)depth;
    // A DS with an unset clock (year 2000...) would reject every certificate.
    // If allowed, ignore only validity-period errors; signatures and the
    // hostname are still checked.
    time_t now = time(NULL);
    struct tm *tm = gmtime(&now);
    bool clock_bogus = !tm || tm->tm_year + 1900 < 2025;
    if (ignore_clock || clock_bogus)
        *flags &= ~(uint32_t)(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
    return 0;
}

static void tls_err(int ret, const char *what, char *err, size_t errlen)
{
    char buf[96];
    mbedtls_strerror(ret, buf, sizeof(buf));
    snprintf(err, errlen, "%s: %s (-0x%04x)", what, buf, (unsigned)-ret);
}

bool tls_init(bool allow_bad_clock, char *err, size_t errlen)
{
    ignore_clock = allow_bad_clock;
    if (tls_ready)
        return true;

    mbedtls_ssl_config_init(&ssl_conf);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_entropy_init(&entropy);
    mbedtls_x509_crt_init(&ca_chain);
    mbedtls_ssl_session_init(&saved_session);

    int ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                    (const unsigned char *)"ChessDS", 7);
    if (ret) {
        tls_err(ret, "RNG", err, errlen);
        return false;
    }

    ret = mbedtls_x509_crt_parse(&ca_chain, (const unsigned char *)ca_roots_pem,
                                 strlen(ca_roots_pem) + 1);
    if (ret < 0) {
        tls_err(ret, "CA certificates", err, errlen);
        return false;
    }
    // Optional extra roots from the SD card
    size_t len;
    char *extra = file_read_all("/chessds/cacert.pem", &len);
    if (extra) {
        mbedtls_x509_crt_parse(&ca_chain, (const unsigned char *)extra, len + 1);
        free(extra);
    }

    ret = mbedtls_ssl_config_defaults(&ssl_conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret) {
        tls_err(ret, "TLS config", err, errlen);
        return false;
    }
    mbedtls_ssl_conf_authmode(&ssl_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&ssl_conf, &ca_chain, NULL);
    mbedtls_ssl_conf_rng(&ssl_conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_verify(&ssl_conf, verify_cb, NULL);
    mbedtls_ssl_conf_session_tickets(&ssl_conf, MBEDTLS_SSL_SESSION_TICKETS_ENABLED);
    tls_ready = true;
    return true;
}

// Stream callbacks
static int s_read(void *ctx, uint8_t *buf, int len)
{
    Conn *c = ctx;
    while (1) {
        int r = mbedtls_ssl_read(&c->ssl, buf, (size_t)len);
        if (r > 0)
            return r;
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
            return 0;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ||
            r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
            continue;
        return -1;
    }
}

static int s_write(void *ctx, const uint8_t *buf, int len)
{
    Conn *c = ctx;
    int done = 0;
    while (done < len) {
        int r = mbedtls_ssl_write(&c->ssl, buf + done, (size_t)(len - done));
        if (r > 0) {
            done += r;
            continue;
        }
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
        return -1;
    }
    return len;
}

static int s_wait(void *ctx, int timeout_ms)
{
    Conn *c = ctx;
    if (mbedtls_ssl_get_bytes_avail(&c->ssl) > 0 || mbedtls_ssl_check_pending(&c->ssl))
        return 1;
    struct pollfd pfd = { .fd = c->fd, .events = POLLIN, .revents = 0 };
    int r = poll(&pfd, 1, timeout_ms);
    if (r < 0)
        return -1;
    return r > 0 ? 1 : 0;
}

// BIO callbacks for Mbed TLS (blocking sockets; lwIP yields to other threads)
static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    int r = send(fd, buf, len, 0);
    if (r < 0)
        return errno == EAGAIN ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    return r;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    int r = recv(fd, buf, len, 0);
    if (r < 0)
        return errno == EAGAIN ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    return r;
}

void conn_init(Conn *c)
{
    memset(c, 0, sizeof(*c));
    c->fd = -1;
}

bool conn_open(Conn *c, const char *host, const char *port, char *err, size_t errlen)
{
    if (c->open)
        conn_close(c);
    if (!tls_ready && !tls_init(ignore_clock, err, errlen))
        return false;

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int gai = getaddrinfo(host, port, &hints, &res);
    if (gai != 0 || !res) {
        snprintf(err, errlen, "Could not resolve %s (DNS error %d).", host, gai);
        return false;
    }
    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        closesocket(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        snprintf(err, errlen, "Could not connect to %s.", host);
        return false;
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    c->fd = fd;
    mbedtls_ssl_init(&c->ssl);
    int ret = mbedtls_ssl_setup(&c->ssl, &ssl_conf);
    if (!ret)
        ret = mbedtls_ssl_set_hostname(&c->ssl, host);
    if (ret) {
        tls_err(ret, "TLS setup", err, errlen);
        goto fail;
    }
    mbedtls_ssl_set_bio(&c->ssl, &c->fd, bio_send, bio_recv, NULL);
    if (have_session)
        mbedtls_ssl_set_session(&c->ssl, &saved_session);

    while ((ret = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
        if (ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
            char info[128];
            uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
            mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
            for (char *p = info; *p; p++)
                if (*p == '\n')
                    *p = ' ';
            snprintf(err, errlen, "Certificate check failed: %s", info);
        } else {
            tls_err(ret, "TLS handshake", err, errlen);
        }
        goto fail;
    }

    // Remember the session for fast reconnects
    mbedtls_ssl_session_free(&saved_session);
    mbedtls_ssl_session_init(&saved_session);
    if (mbedtls_ssl_get_session(&c->ssl, &saved_session) == 0)
        have_session = true;

    snprintf(c->host, sizeof(c->host), "%s", host);
    c->stream.read = s_read;
    c->stream.write = s_write;
    c->stream.wait = s_wait;
    c->stream.ctx = c;
    memset(&c->resp, 0, sizeof(c->resp));
    c->open = true;
    return true;

fail:
    mbedtls_ssl_free(&c->ssl);
    closesocket(c->fd);
    c->fd = -1;
    // A stale ticket could be the cause; don't reuse it next time
    have_session = false;
    return false;
}

void conn_close(Conn *c)
{
    if (!c->open)
        return;
    mbedtls_ssl_close_notify(&c->ssl);
    mbedtls_ssl_free(&c->ssl);
    closesocket(c->fd);
    c->fd = -1;
    c->open = false;
}
