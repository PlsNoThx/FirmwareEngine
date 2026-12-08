#pragma once
#include <stddef.h>
#include <stdint.h>

// SSDP M-SEARCH for Sonos ZonePlayers; fills up to max IPs. Returns count.
int sonos_ssdp_find(char ips[][16], int max, uint32_t timeout_ms);

// POST a SOAP action to http://ip:1400<path>. args is the inner XML of the
// action element. Response body goes into resp (NUL-terminated, truncated).
// Returns the HTTP status, or -1 on a network error.
int sonos_soap(const char *ip, const char *path, const char *service, const char *action,
               const char *args, char *resp, size_t resp_len);

// GET a URL (http or https) into a PSRAM buffer the caller frees with
// heap_caps_free. Returns HTTP status (200 on success), negative on error.
int sonos_http_get(const char *url, uint8_t **out, size_t *out_len, size_t max_len);
