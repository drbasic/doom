#pragma once
#include <stdint.h>
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace ArcadeBoot {
enum class Game : uint8_t { Doom = 1, Quake = 2, Stunts = 3, Nfs = 4, Game1 = 5, Game2 = 6, Game3 = 7 };
inline const char *label(Game game) {
    switch (game) {
        case Game::Doom: return "doom";
        case Game::Quake: return "quake";
        case Game::Stunts: return "stunts";
        case Game::Nfs: return "nfs";
        case Game::Game1: return "game1";
        case Game::Game2: return "game2";
        case Game::Game3: return "game3";
    }
    return nullptr;
}
inline const esp_partition_t *partition(const char *name) {
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, name);
}
inline bool launch(Game game, bool demo) {
    const auto *name = label(game);
    const auto *app = name ? partition(name) : nullptr;
    if (!app || nvs_flash_init() != ESP_OK) return false;
    nvs_handle_t h;
    if (nvs_open("arcade", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_u8(h, "request", uint8_t(game) | (demo ? 0x80 : 0));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK || esp_ota_set_boot_partition(app) != ESP_OK) return false;
    esp_restart();
    return false;
}
inline void menu() {
    const auto *app = partition("launcher");
    if (app && esp_ota_set_boot_partition(app) == ESP_OK) esp_restart();
}
// A launch request is consumed once. Cold starts and unexpected game resets
// return through the factory menu, even if OTA remembers the previous game.
inline bool enterGame(Game game) {
    if (!partition("launcher")) return false; // Standalone profiles still work.
    uint8_t request = 0;
    nvs_handle_t h;
    if (nvs_flash_init() == ESP_OK && nvs_open("arcade", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u8(h, "request", &request);
        nvs_erase_key(h, "request"); nvs_commit(h); nvs_close(h);
    }
    if (esp_reset_reason() != ESP_RST_SW || (request & 0x7f) != uint8_t(game)) { menu(); return false; }
    return (request & 0x80) != 0;
}
}
