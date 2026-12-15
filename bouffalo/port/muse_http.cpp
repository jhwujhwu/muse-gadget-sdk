#include "muse_connection.hpp"
#include "muse_json.h"
#include "mm.h"
static bool http_line(Connection &socket, char *line, size_t cap)
{
    size_t n = 0;
    while (n + 1 < cap) {
        if (!socket.io_read_all(line + n, 1))
            return false;
        n++;
        if (n >= 2 && line[n - 2] == '\r' && line[n - 1] == '\n') {
            line[n - 2] = 0;
            return true;
        }
    }
    return false;
}
static bool http_value_is(const char *value, const char *expected)
{
    while (*value == ' ' || *value == '\t')
        value++;
    size_t n = strlen(expected);
    if (strncasecmp(value, expected, n))
        return false;
    value += n;
    while (*value == ' ' || *value == '\t')
        value++;
    return !*value;
}
struct ApiUrl {
    char host[256], path[1800], authority[320];
    unsigned port;
    bool secure;
};
static bool api_url(const char *url, ApiUrl &out)
{
    if (!url || strlen(url) > 2047 || strpbrk(url, "\r\n#"))
        return false;
    out.secure = !strncmp(url, "https://", 8);
    if (!out.secure && strncmp(url, "http://", 7))
        return false;
    const char *start = url + (out.secure ? 8 : 7), *slash = strchr(start, '/');
    size_t n = slash ? (size_t)(slash - start) : strlen(start);
    if (!n || n >= sizeof(out.authority) || memchr(start, '@', n) || memchr(start, ' ', n))
        return false;
    memcpy(out.authority, start, n);
    out.authority[n] = 0;
    if (n >= sizeof(out.host) || (slash && strlen(slash) >= sizeof(out.path)))
        return false;
    strcpy(out.host, out.authority);
    out.port = out.secure ? 443 : 80;
    char *colon = strrchr(out.host, ':');
    if (colon) {
        char *end;
        unsigned long port = strtoul(colon + 1, &end, 10);
        if (end == colon + 1 || *end || !port || port > 65535)
            return false;
        *colon = 0;
        out.port = port;
    }
    strcpy(out.path, slash ? slash : "/");
    return *out.host != 0;
}
static int json_request(const char *url, const char *method, const char *token, const char *body,
                        char **response, int *http_status, bool account_api, uint32_t tts_epoch = 0)
{
    if (response)
        *response = nullptr;
    if (http_status)
        *http_status = 0;
    if (!response || !http_status || (account_api && (!token || !*token)) ||
        (token && strpbrk(token, "\r\n")) || !method ||
        (strcmp(method, "GET") && strcmp(method, "POST")))
        return -1;
    ApiUrl parsed;
    if (!api_url(url, parsed) || (account_api && !parsed.secure))
        return -1;
    int64_t budget = tts_epoch ? 300000000LL : 35000000LL;
    int64_t deadline = esp_timer_get_time() + budget;
    Connection socket;
    socket.operation(deadline, tts_epoch, tts_epoch ? budget : 15000000LL);
    if (!socket.open(parsed.host, parsed.port, parsed.secure))
        return -1;
    char auth[2112] = {};
    if (token && *token)
        snprintf(auth, sizeof(auth), "Authorization: Bearer %s\r\n", token);
    size_t body_len = body ? strlen(body) : 0,
           cap = strlen(auth) + strlen(parsed.path) + strlen(parsed.authority) + body_len + 512;
    printf("MUSE HTTP_PREPARE account=%u body_bytes=%u\r\n", account_api ? 1U : 0U,
           (unsigned)body_len);
    char *request = (char *)kmalloc(cap, MM_FLAG_HEAP_PSRAM_0);
    if (!request)
        return -1;
    int n =
        snprintf(request, cap,
                 "%s %s HTTP/1.1\r\nHost: %s\r\n%sX-API-Version: 1.0.0\r\nAccept: "
                 "application/json\r\nAccept-Encoding: identity\r\nContent-Type: "
                 "application/json\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s",
                 method, parsed.path, parsed.authority, auth, (unsigned)body_len, body ? body : "");
    mbedtls_platform_zeroize(auth, sizeof(auth));
    bool written = n > 0 && (size_t)n < cap && socket.io_write_all(request, n);
    mbedtls_platform_zeroize(request, cap);
    free(request);
    if (!written)
        return -1;
    printf("MUSE HTTP_REQUEST_SENT account=%u\r\n", account_api ? 1U : 0U);
    char line[2048];
    if (!http_line(socket, line, sizeof(line)) || sscanf(line, "HTTP/%*s %d", http_status) != 1)
        return -1;
    printf("MUSE HTTP_RESPONSE_STATUS status=%d\r\n", *http_status);
    bool chunked = false;
    long content_length = -1;
    size_t header_bytes = 0;
    while (true) {
        if (!http_line(socket, line, sizeof(line)))
            return -1;
        header_bytes += strlen(line) + 2;
        if (header_bytes > 16384)
            return -1;
        if (!*line)
            break;
        if (!strncasecmp(line, "Content-Length:", 15)) {
            char *end;
            errno = 0;
            long value = strtol(line + 15, &end, 10);
            if (end == line + 15 || errno == ERANGE)
                return -1;
            while (*end == ' ' || *end == '\t')
                end++;
            if (*end || value < 0 || value > 32768 ||
                (content_length >= 0 && content_length != value))
                return -1;
            content_length = value;
        }
        if (!strncasecmp(line, "Transfer-Encoding:", 18)) {
            if (http_value_is(line + 18, "chunked"))
                chunked = true;
            else
                return -1;
        }
        if (!strncasecmp(line, "Content-Encoding:", 17) && !http_value_is(line + 17, "identity"))
            return -1;
    }
    char *result = (char *)kmalloc(32769, MM_FLAG_HEAP_PSRAM_0);
    if (!result)
        return -1;
    size_t used = 0;
    bool ok = true;
    if (chunked) {
        while (ok) {
            if (esp_timer_get_time() > deadline) {
                ok = false;
                break;
            }
            if (!http_line(socket, line, sizeof(line))) {
                ok = false;
                break;
            }
            char *end;
            unsigned long chunk = strtoul(line, &end, 16);
            if (end == line || (*end && *end != ';') || chunk > 32768 - used) {
                ok = false;
                break;
            }
            if (!chunk) {
                size_t trailers = 0;
                do {
                    if (!http_line(socket, line, sizeof(line))) {
                        ok = false;
                        break;
                    }
                    trailers += strlen(line) + 2;
                    if (trailers > 4096) {
                        ok = false;
                        break;
                    }
                } while (*line);
                break;
            }
            if (!socket.io_read_all(result + used, chunk)) {
                ok = false;
                break;
            }
            used += chunk;
            char crlf[2];
            if (!socket.io_read_all(crlf, 2) || crlf[0] != '\r' || crlf[1] != '\n') {
                ok = false;
                break;
            }
        }
    } else if (content_length >= 0) {
        used = (size_t)content_length;
        ok = !used || socket.io_read_all(result, used);
    } else {
        while (used < 32768) {
            if (esp_timer_get_time() > deadline) {
                ok = false;
                break;
            }
            int got = socket.io_read_some(result + used, 32768 - used);
            if (got == MBEDTLS_ERR_SSL_WANT_READ || got == MBEDTLS_ERR_SSL_WANT_WRITE)
                continue;
            if (got < 0) {
                ok = false;
                break;
            }
            if (!got)
                break;
            used += got;
            result[used] = 0;
            {
                cJSON *complete = muse_json_parse(result);
                bool object = cJSON_IsObject(complete);
                cJSON_Delete(complete);
                if (object)
                    break;
            }
        }
        if (used == 32768)
            ok = false;
    }
    if (!ok) {
        mbedtls_platform_zeroize(result, 32769);
        free(result);
        return -1;
    }
    result[used] = 0;
    *response = result;
    printf("MUSE HTTPS_RESULT status=%d bytes=%u\r\n", *http_status, (unsigned)used);
    return 0;
}
extern "C" int muse_https_json(const char *url, const char *method, const char *token,
                               const char *body, char **response, int *status)
{
    return json_request(url, method, token, body, response, status, true);
}
