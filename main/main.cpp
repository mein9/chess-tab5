// Chess for the M5Stack Tab5.
//
// Play against the Tab5 (three strengths) or another person. The game is
// saved to flash after every move, so it picks up where you left off after a
// restart, a power-off, or a trip back to the M5Launcher.

#include <M5Unified.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "ui.h"

static const char *TAG = "chess";

// Survives warm resets (including watchdog crashes), randomized on cold power-on.
static constexpr uint32_t kWarmMagic = 0x5741524Du;
__NOINIT_ATTR static uint32_t s_warm_magic;

// True when running from one of the M5Launcher's app slots, with the Launcher
// itself in the factory slot.
static bool launcher_present() {
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running || running->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MIN ||
        running->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MAX) return false;
    const esp_partition_t *launcher =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    esp_app_desc_t desc;
    return launcher && esp_ota_get_partition_description(launcher, &desc) == ESP_OK;
}

// Same hand-over as Signal Finder: the M5Launcher flips its "init" flag each
// time it starts and, finding it set, skips its own screen. Clearing it here
// keeps the Launcher showing at every power-on. And when this start was a
// plain power-on (not the Launcher starting us, and not a warm watchdog crash),
// go to the Launcher first.
static void launcher_handover() {
    const bool warm_boot = (s_warm_magic == kWarmMagic);
    s_warm_magic = kWarmMagic;

    uint8_t init = 0xFF;
    nvs_handle_t l;
    if (nvs_open("launcher", NVS_READONLY, &l) == ESP_OK) {
        nvs_get_u8(l, "init", &init);
        nvs_close(l);
    }
    if (init == 1 && nvs_open("launcher", NVS_READWRITE, &l) == ESP_OK) {
        nvs_set_u8(l, "init", 0);
        nvs_commit(l);
        nvs_close(l);
    }

    const int reason = (int)esp_rom_get_reset_reason(0);
    // Some Tab5 units report code 7 on cold power-on; distinguish from a real
    // watchdog crash using the RTC noinit warm-boot marker.
    const bool power_on = reason == 1 || (reason == 7 && !warm_boot);
    if (!power_on || init != 0 || !launcher_present()) return;
    const esp_partition_t *launcher =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    ESP_LOGI(TAG, "power-on: handing over to the Launcher");
    if (esp_ota_set_boot_partition(launcher) == ESP_OK) esp_restart();
}

extern "C" void app_main(void) {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        // Never erase here: the NVS partition is shared with the Launcher and
        // other apps. Without it the game just isn't saved.
        ESP_LOGW(TAG, "flash storage unavailable (%s); games won't be saved", esp_err_to_name(err));
    }
    launcher_handover();

    auto cfg = M5.config();
    cfg.internal_imu = false;
    cfg.internal_mic = false;
    cfg.internal_spk = true;
    M5.begin(cfg);
    ESP_LOGI(TAG, "board %d, display %dx%d", (int)M5.getBoard(), (int)M5.Display.width(), (int)M5.Display.height());

    ui_run(launcher_present());
}
