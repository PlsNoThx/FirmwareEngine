// Network plumbing: SSDP discovery, SOAP calls, plain HTTP GET for album art.
#include "sonos_net.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "sonos_net";

#define SSDP_ADDR "239.255.255.250"
#define SSDP_PORT 1900

static const char *MSEARCH =
    "M-SEARCH * HTTP/1.1\r\n"
    "HOST: 239.255.255.250:1900\r\n"
    "MAN: \"ssdp:discover\"\r\n"
    "MX: 1\r\n"
    "ST: urn:schemas-upnp-org:device:ZonePlayer:1\r\n\r\n";

int sonos_ssdp_find(char ips[][16], int max, uint32_t timeout_ms)
{
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return 0;

    uint8_t ttl = 4;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(SSDP_PORT)};
    inet_aton(SSDP_ADDR, &to.sin_addr);

    int found = 0;
    int64_t start = esp_timer_get_time() / 1000;
    int sends = 0;
    char buf[640];
    while (found < max) {
        int64_t now = esp_timer_get_time() / 1000;
        if (now - start >= timeout_ms) break;
        // three M-SEARCHes, 300 ms apart: UDP multicast gets dropped on busy Wi-Fi
        if (sends < 3 && now - start >= sends * 300) {
            sendto(s, MSEARCH, strlen(MSEARCH), 0, (struct sockaddr *)&to, sizeof(to));
            sends++;
        }
        struct timeval tv = {.tv_sec = 0, .tv_usec = 100 * 1000};
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(s, &fds);
        if (select(s + 1, &fds, NULL, NULL, &tv) <= 0) continue;
        int n = recv(s, buf, sizeof(buf) - 1, 0);
        if (n <= 0) continue;
        buf[n] = '\0';
        // Sonos answers with "LOCATION: http://ip:1400/xml/device_description.xml"
        // and a SERVER header containing "Sonos". Header names are case-insensitive.
        char *loc = strcasestr(buf, "\nLOCATION:");
        if (!loc || !strcasestr(buf, "Sonos")) continue;
        loc += 10;
        while (*loc == ' ') loc++;
        char *p = strstr(loc, "://");
        if (!p) continue;
        p += 3;
        size_t len = strcspn(p, ":/\r\n");
        if (len == 0 || len >= 16) continue;
        char ip[16];
        memcpy(ip, p, len);
        ip[len] = '\0';
        bool dup = false;
        for (int i = 0; i < found; i++) dup |= !strcmp(ips[i], ip);
        if (!dup) {
            strcpy(ips[found++], ip);
            ESP_LOGI(TAG, "found player %s", ip);
            // One player is enough to read the whole topology. Give others a
            // moment so we have a fallback, then stop.
            if (timeout_ms > (uint32_t)(now - start) + 400) timeout_ms = (uint32_t)(now - start) + 400;
        }
    }
    close(s);
    return found;
}

static const char *ENV_HEAD =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>";

int sonos_soap(const char *ip, const char *path, const char *service, const char *action,
               const char *args, char *resp, size_t resp_len)
{
    char url[96];
    snprintf(url, sizeof(url), "http://%s:1400%s", ip, path);
    char soapaction[128];
    snprintf(soapaction, sizeof(soapaction), "\"urn:schemas-upnp-org:service:%s:1#%s\"", service, action);

    char body[768];
    int blen = snprintf(body, sizeof(body),
                        "%s<u:%s xmlns:u=\"urn:schemas-upnp-org:service:%s:1\">%s</u:%s></s:Body></s:Envelope>",
                        ENV_HEAD, action, service, args ? args : "", action);
    if (blen >= (int)sizeof(body)) return -1;

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 2500,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;
    esp_http_client_set_header(c, "Content-Type", "text/xml; charset=\"utf-8\"");
    esp_http_client_set_header(c, "SOAPACTION", soapaction);

    int status = -1;
    if (esp_http_client_open(c, blen) == ESP_OK) {
        if (esp_http_client_write(c, body, blen) == blen && esp_http_client_fetch_headers(c) >= 0) {
            status = esp_http_client_get_status_code(c);
            size_t got = 0;
            if (resp && resp_len) {
                while (got < resp_len - 1) {
                    int r = esp_http_client_read(c, resp + got, (int)(resp_len - 1 - got));
                    if (r <= 0) break;
                    got += (size_t)r;
                }
                resp[got] = '\0';
            }
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (status != 200) ESP_LOGW(TAG, "%s %s on %s -> %d", service, action, ip, status);
    return status;
}

int sonos_http_get(const char *url, uint8_t **out, size_t *out_len, size_t max_len)
{
    *out = NULL;
    *out_len = 0;
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 5000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .max_redirection_count = 3,
        .buffer_size = 2048,
        /* /getaa addresses carry a long encoded track address; the default 512
         * bytes can't hold the request line. */
        .buffer_size_tx = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;
    int status = -1;
    uint8_t *buf = NULL;
    size_t cap = 0, got = 0;
    if (esp_http_client_open(c, 0) == ESP_OK) {
        int64_t cl = esp_http_client_fetch_headers(c);
        // follow redirects by hand (open/read API doesn't do it for us)
        for (int hops = 0; hops < 3; hops++) {
            int st = esp_http_client_get_status_code(c);
            if (st != 301 && st != 302 && st != 307 && st != 308) break;
            esp_http_client_set_redirection(c);
            esp_http_client_close(c);
            if (esp_http_client_open(c, 0) != ESP_OK) { cl = -1; break; }
            cl = esp_http_client_fetch_headers(c);
        }
        status = esp_http_client_get_status_code(c);
        if (status == 200) {
            cap = (cl > 0 && (size_t)cl <= max_len) ? (size_t)cl : 64 * 1024;
            if (cl > 0 && (size_t)cl > max_len) status = -2;
            else buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
            while (buf) {
                if (got == cap) {
                    if (cap >= max_len) { status = -2; break; }
                    size_t ncap = cap * 2 > max_len ? max_len : cap * 2;
                    uint8_t *nb = heap_caps_realloc(buf, ncap, MALLOC_CAP_SPIRAM);
                    if (!nb) { status = -3; break; }
                    buf = nb;
                    cap = ncap;
                }
                int r = esp_http_client_read(c, (char *)buf + got, (int)(cap - got));
                if (r <= 0) break;
                got += (size_t)r;
            }
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (status == 200 && buf && got > 0) {
        *out = buf;
        *out_len = got;
    } else {
        heap_caps_free(buf);
        ESP_LOGW(TAG, "GET art failed (%d)", status);
    }
    return status;
}
