#include "transport.h"

#include <stddef.h>
#include <string.h>

/* Registered transports, tried in order. */
static const transport_t *const s_transports[] = {
    &transport_mqtt, /* mqtt://, mqtts://, ws://, wss:// */
    &transport_coap, /* coap:// (coaps:// with RF15) */
};

const transport_t *transport_for_uri(const char *uri)
{
    for (size_t i = 0; i < sizeof(s_transports) / sizeof(s_transports[0]); i++) {
        if (s_transports[i]->handles(uri)) {
            return s_transports[i];
        }
    }
    return NULL;
}

int transport_scheme_len(const char *uri)
{
    const char *p = strstr(uri, "://");
    return p ? (int)(p - uri) + 3 : 0;
}
