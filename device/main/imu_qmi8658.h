#pragma once

#include <stdbool.h>

/* Initialisiert den QMI8658-Beschleunigungssensor auf dem gemeinsamen BSP-I2C-Bus (0x6B).
 * Gibt true zurueck, wenn der Sensor gefunden und konfiguriert wurde. */
bool imu_qmi8658_init(void);

/* Liest die Beschleunigung in g im Board-Koordinatensystem aus:
 *   x = rechts am Display, y = unten am Display, z = aus dem Display heraus (+1g flach oben). */
bool imu_qmi8658_read_accel(float *x, float *y, float *z);

bool imu_qmi8658_ready(void);
