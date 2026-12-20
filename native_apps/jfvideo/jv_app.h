/*
 * jv_app.h — the video client's NAME, in one place (the same macro names as the music app's
 * jellyfin/jf_app.h, so code copied between the two reads the same).  The server it talks to is a
 * Jellyfin server, and wording that names the server keeps that name.
 */
#ifndef ARCA_JV_APP_H
#define ARCA_JV_APP_H

#include "../common/arca_user.h"

#define JF_APP_NAME     "Ludkino"    /**< prose, and the client / device name sent to the server */
#define JF_APP_TITLE    "LUDKINO"    /**< as a bar / dialog title */
#define JF_APP_BIN      "ludkino"    /**< binary, instance lock, logger name, directory names */

#define JF_CONF_DIR     arca_pconfig_path(JF_APP_BIN)   /* the user's config dir (common/arca_user.h): a call */
#define JF_DATA_DIR     arca_pdata_path(JF_APP_BIN)

#define JF_CONF_PATH     arca_pconfig_path(JF_APP_BIN "/" JF_APP_BIN ".conf")   /**< the saved login */
#define JF_CONF_OLD_PATH "/opt/" JF_APP_BIN "/" JF_APP_BIN ".conf"   /**< read-only fallback for a login saved before the user model */
#define JF_SETTINGS_PATH arca_pdata_path(JF_APP_BIN "/settings.conf")
#define JF_LAST_PATH     arca_pdata_path(JF_APP_BIN "/last.conf")      /**< the last-played record (jv_last.h) */
#define JF_ART_CACHE_DIR arca_pdata_path(JF_APP_BIN "/art")

/** Appended to the default device id so this app and the music app present two ids to the server. */
#define JV_DEVICE_ID_SUFFIX "-v"
/** The music app's login file: read for server and user only, never written. */
#define JV_REUSE_LOGIN_PATH arca_pconfig_path("ludfin/ludfin.conf")
/** Its read-only fallback: the login the music app saved before the user model. */
#define JV_REUSE_LOGIN_OLD_PATH "/opt/ludfin/ludfin.conf"

#endif
