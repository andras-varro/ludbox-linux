/* wifi_country — prints the ISO 3166 country for the configured timezone, for
 * the Wi-Fi boot script's wpa_supplicant country= line.  "00" (world domain)
 * when the zone is unknown.  Always exits 0.
 *
 *   wifi_country [timezone-file [zone.tab]]
 *
 * Defaults: /etc/timezone (the Control Panel's System page writes it next to
 * the /etc/localtime link) and /usr/share/zoneinfo/zone.tab.
 */
#include <stdio.h>

#include "control_panel/wifi_logic.h"

int main(int argc, char *argv[])
{
    char c[3];
    wifi_country_for_files(argc > 1 ? argv[1] : "/etc/timezone",
                           argc > 2 ? argv[2] : "/usr/share/zoneinfo/zone.tab", c);
    printf("%s\n", c);
    return 0;
}
