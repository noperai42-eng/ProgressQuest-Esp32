#include "imu_qmi8658.h"

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>

static const char *TAG = "qmi8658";

#define QMI_ADDR_PRIMARY   0x6B
#define QMI_ADDR_ALT       0x6A

#define QMI_REG_WHO_AM_I   0x00
#define QMI_WHO_AM_I_VAL   0x05
#define QMI_REG_CTRL1      0x02
#define QMI_REG_CTRL2      0x03
#define QMI_REG_CTRL7      0x08
#define QMI_REG_AX_L       0x35
#define QMI_REG_RESET      0x60

/* +-8g Range (aFS=2 -> 4096 LSB/g), 250 Hz ODR (aODR=5) */
#define QMI_CTRL2_8G_250HZ 0x25
#define QMI_LSB_PER_G      4096.0f

static i2c_master_dev_handle_t s_dev = NULL;
static bool s_ready = false;

static esp_err_t qmi_write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val) {
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(dev, buf, sizeof(buf), 25);
}

static esp_err_t qmi_read_regs(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *out, size_t len) {
    return i2c_master_transmit_receive(dev, &reg, 1, out, len, 25);
}

static bool probe_addr(i2c_master_bus_handle_t bus, uint8_t addr) {
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        return false;
    }

    uint8_t who = 0;
    if (qmi_read_regs(dev, QMI_REG_WHO_AM_I, &who, 1) != ESP_OK || who != QMI_WHO_AM_I_VAL) {
        i2c_master_bus_rm_device(dev);
        return false;
    }

    /* Soft-Reset, Auto-Increment aktivieren, +-8g @ 250 Hz, nur Accelerometer einschalten */
    (void)qmi_write_reg(dev, QMI_REG_RESET, 0xB0);
    vTaskDelay(pdMS_TO_TICKS(15));

    if (qmi_write_reg(dev, QMI_REG_CTRL1, 0x40) != ESP_OK ||
        qmi_write_reg(dev, QMI_REG_CTRL2, QMI_CTRL2_8G_250HZ) != ESP_OK ||
        qmi_write_reg(dev, QMI_REG_CTRL7, 0x01) != ESP_OK) {
        i2c_master_bus_rm_device(dev);
        return false;
    }

    s_dev = dev;
    s_ready = true;
    ESP_LOGI(TAG, "QMI8658 bereit an 0x%02X (WHO_AM_I=0x%02X, +-8g @ 250Hz)", addr, who);
    return true;
}

bool imu_qmi8658_init(void) {
    if (s_ready) {
        return true;
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        (void)bsp_i2c_init();
        bus = bsp_i2c_get_handle();
    }
    if (!bus) {
        ESP_LOGW(TAG, "Kein BSP-I2C-Bus verfuegbar");
        return false;
    }

    if (probe_addr(bus, QMI_ADDR_PRIMARY)) {
        return true;
    }
    if (probe_addr(bus, QMI_ADDR_ALT)) {
        return true;
    }

    ESP_LOGW(TAG, "QMI8658 nicht gefunden (0x6B/0x6A)");
    return false;
}

bool imu_qmi8658_read_accel(float *x, float *y, float *z) {
    if (!s_ready || !s_dev) {
        return false;
    }
    uint8_t raw[6] = {0};
    if (qmi_read_regs(s_dev, QMI_REG_AX_L, raw, sizeof(raw)) != ESP_OK) {
        return false;
    }

    int16_t rx = (int16_t)((uint16_t)raw[0] | ((uint16_t)raw[1] << 8));
    int16_t ry = (int16_t)((uint16_t)raw[2] | ((uint16_t)raw[3] << 8));
    int16_t rz = (int16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));

    /* Board-Achs-Mapping Waveshare 1.75" AMOLED (180 Grad gedreht): x=+raw_x, y=-raw_y, z=-raw_z */
    if (x) {
        *x = (float)rx / QMI_LSB_PER_G;
    }
    if (y) {
        *y = -(float)ry / QMI_LSB_PER_G;
    }
    if (z) {
        *z = -(float)rz / QMI_LSB_PER_G;
    }
    return true;
}

bool imu_qmi8658_ready(void) {
    return s_ready;
}
