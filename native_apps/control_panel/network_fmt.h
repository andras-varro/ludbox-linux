/* network_fmt.h — the pure text rules of the Network page (network_page.c), header-only so a
 * host test can drive them without the page.  Three facts they encode:
 *  - getifaddrs() reports an address under its LABEL, so avahi's link-local address on eth0
 *    arrives as "eth0:avahi"; the interface it belongs to is the part before the ':'.
 *  - an address in 169.254.0.0/16 is link-local: on a direct cable with no DHCP it is the one to
 *    reach the unit on, so it is shown, tagged, and a routable address beats it.
 *  - a default route whose gateway is 0 is an on-link (zeroconf) route, not a gateway.
 */
#ifndef NETWORK_FMT_H
#define NETWORK_FMT_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* An address label ("eth0:avahi") belongs to the interface named before the ':'. */
static inline bool net_label_is_iface(const char *label, const char *iface) {
    size_t n = strcspn(label, ":");
    return strlen(iface) == n && strncmp(label, iface, n) == 0;
}

/* host_order: the IPv4 address as a host-order integer. */
static inline bool net_is_link_local(uint32_t host_order) {
    return (host_order >> 16) == 0xA9FEu;
}

/* "a.b.c.d", plus " LINK-LOCAL" for 169.254/16. */
static inline void net_format_ip(char *out, size_t len, uint32_t host_order) {
    snprintf(out, len, "%u.%u.%u.%u%s", (unsigned)(host_order >> 24), (unsigned)((host_order >> 16) & 255),
             (unsigned)((host_order >> 8) & 255), (unsigned)(host_order & 255),
             net_is_link_local(host_order) ? " LINK-LOCAL" : "");
}

/* A default route: a real gateway, or "NONE (ON-LINK dev)" for gateway 0. */
static inline void net_format_gateway(char *out, size_t len, uint32_t host_order, const char *dev) {
    if (host_order == 0) snprintf(out, len, "NONE (ON-LINK %.15s)", dev);
    else snprintf(out, len, "%u.%u.%u.%u (%.15s)", (unsigned)(host_order >> 24),
                  (unsigned)((host_order >> 16) & 255), (unsigned)((host_order >> 8) & 255),
                  (unsigned)(host_order & 255), dev);
}

#endif
