/* 1.11: LAN OTA for ning's Waveshare 1.75. Settings row fetches
 * http://<HA host>/local/muse175/update.bin (HA www folder; 1.16 fixed
 * name, overwritten per release and deleted after upgrading) into
 * the idle OTA slot, verifies, sets boot slot and restarts. Rollback
 * stays armed (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE): a bad image
 * that never marks itself valid falls back to the previous slot. */
#pragma once
#include <stdbool.h>

/* Start a LAN OTA in a background task. False if already running or
 * no HA host configured (Printer HA setting / bambu175 NVS). */
bool muse_ota175_start(void);
/* Short Chinese status for the settings row value. */
const char *muse_ota175_status(void);
bool muse_ota175_busy(void);
