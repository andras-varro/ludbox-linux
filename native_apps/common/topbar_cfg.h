/* topbar_cfg.h — the two switches that show or hide the top bar's marks.  Both
 * default to shown.  A hidden mark opens no socket and reads no file: its
 * init/tick are never called.  Header-only: no link-list entry. */
#ifndef TOPBAR_CFG_H
#define TOPBAR_CFG_H

#include "config.h"
#include <stdbool.h>

#define TOPBAR_KEY_NET "topbar_net"
#define TOPBAR_KEY_BT  "topbar_bt"

static inline bool topbar_net_enabled(const Config *cfg) {
    return config_get_bool(cfg, TOPBAR_KEY_NET, true);
}

static inline bool topbar_bt_enabled(const Config *cfg) {
    return config_get_bool(cfg, TOPBAR_KEY_BT, true);
}

#endif
