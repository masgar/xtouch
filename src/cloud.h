#pragma once
#include "config.h"

// Bambu cloud account: sign in with e-mail + one time code. The password is never asked.

namespace cloud {
    constexpr const char *MQTT_HOST = "us.mqtt.bambulab.com";   // global region (not China)
    extern const char *const CA;                                // roots for both cloud servers

    void startClock();                    // NTP, needed to know when the token expires
    bool tokenExpired(const Config &c);   // false while the time is unknown
    int daysLeft(const Config &c);        // -1 = unknown

    // Shows the address of the sign-in page and serves it on the home network.
    // Never returns: saves the token (or switches to LAN mode) and reboots.
    void loginPortal(const Config &c);
}
