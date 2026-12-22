#include "pmic_axp2101.h"

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

#include <stdint.h>

static const char *TAG = "axp2101";

#define AXP_ADDR            0x34

#define AXP_REG_STATUS1     0x00
#define AXP_REG_STATUS2     0x01
#define AXP_REG_CHIP_ID     0x03
#define AXP_REG_GAUGE_WDT   0x18
#define AXP_REG_ADC_CTRL    0x30
#define AXP_REG_VBAT_H      0x34
#define AXP_REG_BAT_PCT     0xA4

static i2c_master_dev_handle_t s_dev = NULL;
static bool s_ready = false;

static esp_err_t axp_read_regs(uint8_t reg, uint8_t *out, size_t len) {
    if (!s_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    return i2c_master_transmit_receive(s_dev, &reg, 1, out, len, 25);
}

static esp_err_t axp_write_reg(uint8_t reg, uint8_t val) {
    if (!s_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 25);
}

static int estimate_pct_from_mv(uint16_t mv) {
    static const struct {
        uint16_t mv;
        int pct;
    } k_curve[] = {
        {3300, 0},
        {3550, 10},
        {3700, 25},
        {3820, 50},
        {3960, 75},
        {4180, 100},
    };
    const int n = (int)(sizeof(k_curve) / sizeof(k_curve[0]));
    if (mv <= k_curve[0].mv) {
        return 0;
    }
    if (mv >= k_curve[n - 1].mv) {
        return 100;
    }
    for (int i = 0; i < n - 1; i++) {
        if (mv >= k_curve[i].mv && mv <= k_curve[i + 1].mv) {
            int span_mv = (int)k_curve[i + 1].mv - (int)k_curve[i].mv;
            int span_pct = k_curve[i + 1].pct - k_curve[i].pct;
            int delta_mv = (int)mv - (int)k_curve[i].mv;
            return k_curve[i].pct + (delta_mv * span_pct + span_mv / 2) / span_mv;
        }
    }
    return 0;
}

bool pmic_axp2101_init(void) {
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

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP_ADDR,
        .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        ESP_LOGW(TAG, "I2C-Device 0x%02X konnte nicht angelegt werden", AXP_ADDR);
        return false;
    }

    s_dev = dev;

    uint8_t id = 0;
    if (axp_read_regs(AXP_REG_CHIP_ID, &id, 1) != ESP_OK) {
        ESP_LOGW(TAG, "AXP2101 antwortet nicht an 0x%02X", AXP_ADDR);
        i2c_master_bus_rm_device(dev);
        s_dev = NULL;
        return false;
    }
    if ((id & 0xCF) != 0x4A) {
        ESP_LOGW(TAG, "Unerwartete Chip-ID an 0x%02X: 0x%02X", AXP_ADDR, id);
        i2c_master_bus_rm_device(dev);
        s_dev = NULL;
        return false;
    }

    /* Sicher nur Fuel-Gauge und VBAT-ADC aktivieren (keine DCDC/LDO anfassen) */
    uint8_t val = 0;
    if (axp_read_regs(AXP_REG_GAUGE_WDT, &val, 1) == ESP_OK) {
        if ((val & 0x08) == 0) {
            (void)axp_write_reg(AXP_REG_GAUGE_WDT, (uint8_t)(val | 0x08));
        }
    }
    if (axp_read_regs(AXP_REG_ADC_CTRL, &val, 1) == ESP_OK) {
        if ((val & 0x01) == 0) {
            (void)axp_write_reg(AXP_REG_ADC_CTRL, (uint8_t)(val | 0x01));
        }
    }

    s_ready = true;

    PmicBatteryInfo info = {0};
    if (pmic_axp2101_read(&info)) {
        ESP_LOGI(TAG, "AXP2101 bereit: id=0x%02X bat=%d vbus=%d chg=%d vbat=%umV pct=%d%%",
                 id, info.bat_present ? 1 : 0, info.vbus_good ? 1 : 0,
                 info.charging ? 1 : 0, (unsigned)info.voltage_mv, info.percent);
    } else {
        ESP_LOGI(TAG, "AXP2101 bereit: id=0x%02X (erste Messung fehlgeschlagen)", id);
    }
    return true;
}

bool pmic_axp2101_ready(void) {
    return s_ready;
}

bool pmic_axp2101_read(PmicBatteryInfo *out) {
    if (!s_ready || !s_dev || !out) {
        return false;
    }

    uint8_t st1 = 0;
    uint8_t st2 = 0;
    uint8_t vraw[2] = {0, 0};
    uint8_t raw_pct = 0xFF;

    if (axp_read_regs(AXP_REG_STATUS1, &st1, 1) != ESP_OK ||
        axp_read_regs(AXP_REG_STATUS2, &st2, 1) != ESP_OK ||
        axp_read_regs(AXP_REG_VBAT_H, vraw, sizeof(vraw)) != ESP_OK ||
        axp_read_regs(AXP_REG_BAT_PCT, &raw_pct, 1) != ESP_OK) {
        return false;
    }

    out->bat_present = (st1 & 0x08) != 0;
    out->vbus_good = (st1 & 0x20) != 0;
    out->charging = (((st2 >> 5) & 0x03) == 1);
    out->voltage_mv = (uint16_t)(((uint16_t)(vraw[0] & 0x3F) << 8) | vraw[1]);

    if (!out->bat_present) {
        out->percent = -1;
    } else if (raw_pct <= 100) {
        out->percent = (int)raw_pct;
    } else {
        out->percent = estimate_pct_from_mv(out->voltage_mv);
    }
    return true;
}
