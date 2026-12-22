#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool bat_present;
    bool vbus_good;
    bool charging;
    uint16_t voltage_mv;
    int percent; /* 0..100, or -1 if no battery */
} PmicBatteryInfo;

/* Initialisiert den AXP2101 PMIC auf dem gemeinsamen BSP-I2C-Bus (0x34).
 * Veraendert niemals DCDC/LDO-Stromschienen. */
bool pmic_axp2101_init(void);

bool pmic_axp2101_ready(void);

/* Liest Batteriestatus, Spannung (mV) und Fuellstand (%) aus. */
bool pmic_axp2101_read(PmicBatteryInfo *out);
