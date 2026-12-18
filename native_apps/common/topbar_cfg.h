/* topbar_cfg.h — the switches that show or hide the top bar's marks.  The network and Bluetooth ones
 * default to shown, the CPU chip to hidden.  A hidden mark opens no socket and reads no file: its
 * init/tick are never called.  Header-only: no link-list entry. */
#ifndef TOPBAR_CFG_H
#define TOPBAR_CFG_H

#include "config.h"
#include <stdbool.h>

#define TOPBAR_KEY_NET "topbar_net"
#define TOPBAR_KEY_BT  "topbar_bt"
#define TOPBAR_KEY_CPU "topbar_cpu"
#define TOPBAR_KEY_AUDIO "topbar_audio"

static inline bool topbar_net_enabled(const Config *cfg) {
    return config_get_bool(cfg, TOPBAR_KEY_NET, true);
}

static inline bool topbar_bt_enabled(const Config *cfg) {
    return config_get_bool(cfg, TOPBAR_KEY_BT, true);
}
static inline bool topbar_audio_enabled(const Config *cfg) {
    return config_get_bool(cfg, TOPBAR_KEY_AUDIO, true);
}
static inline bool topbar_cpu_enabled(const Config *cfg) {
    return config_get_bool(cfg, TOPBAR_KEY_CPU, false);
}


#endif
