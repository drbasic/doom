#include "arcade_log_network.h"
#include "arcade_log.h"
#include "arcade_boot.h"
#include "esp_timer.h"
#include "wifi_update.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

namespace WifiUpdate {
namespace {
constexpr char StagingFile[] = "/sd/.wifi-update.bin";
constexpr size_t BlockSize = 1024;
std::atomic<State> current{State::Closed};
std::atomic<unsigned> percent{0};
std::atomic<bool> sdReady{false};
std::atomic<bool> controlReady{false};
char controlCommand[ControlSize];
std::atomic<uint32_t> restartAtMs{0};
constexpr char LauncherA[] = "launcher_a";
constexpr char LauncherB[] = "launcher_b";
constexpr char LauncherPreference[] = "launcher";
constexpr char LauncherTrial[] = "trial";
uint8_t activeSlot = 0;
bool trialBoot = false;

uint8_t getSlot(const char* key) {
    nvs_handle_t store;
    uint8_t slot = 0;
    if (nvs_open("arcade", NVS_READONLY, &store) == ESP_OK) {
        nvs_get_u8(store, key, &slot);
        nvs_close(store);
    }
    return slot;
}

bool setSlot(const char* key, uint8_t slot) {
    nvs_handle_t store;
    if (nvs_open("arcade", NVS_READWRITE, &store) != ESP_OK) return false;
    const bool saved = nvs_set_u8(store, key, slot) == ESP_OK && nvs_commit(store) == ESP_OK;
    nvs_close(store);
    return saved;
}

const esp_partition_t* launcherSlot(uint8_t slot) {
    return ArcadeBoot::partition(slot == 1 ? LauncherA : slot == 2 ? LauncherB : "launcher");
}

struct Target { const char* uri; const char* partition; const char* project; };
constexpr Target targets[] = {
    {"/firmware/doom", "doom", "arduino-lib-builder"},
    {"/firmware/quake", "quake", "QuakeMatrix"},
    {"/firmware/stunts", "stunts", "StuntsMatrix"},
    {"/firmware/nfs", "nfs", "ReNFSProbe"},
    {"/firmware/game1", "game1", nullptr},
    {"/firmware/game2", "game2", nullptr},
    {"/firmware/game3", "game3", nullptr},
    {"/firmware/launcher", nullptr, "ArcadeLauncher"},
};

using Reader = int (*)(void*, unsigned char*, size_t);

bool hashStream(Reader read, void* context, size_t length, unsigned char digest[32], FILE* stage = nullptr) {
    unsigned char buffer[BlockSize];
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    bool ok = mbedtls_sha256_starts(&ctx, 0) == 0;
    for (size_t pos = 0; ok && pos < length;) {
        const size_t remaining = length - pos;
        const int count = read(context, buffer, remaining < sizeof(buffer) ? remaining : sizeof(buffer));
        if (count <= 0) { ok = false; break; }
        if (stage && fwrite(buffer, 1, count, stage) != size_t(count)) { ok = false; break; }
        ok = mbedtls_sha256_update(&ctx, buffer, count) == 0;
        pos += count;
        if (stage) percent.store(unsigned(uint64_t(pos) * 100 / length));
    }
    if (ok) ok = mbedtls_sha256_finish(&ctx, digest) == 0;
    mbedtls_sha256_free(&ctx);
    return ok;
}

int readRequest(void* request, unsigned char* buffer, size_t size) {
    return httpd_req_recv(static_cast<httpd_req_t*>(request), reinterpret_cast<char*>(buffer), size);
}

int readFile(void* file, unsigned char* buffer, size_t size) {
    return fread(buffer, 1, size, static_cast<FILE*>(file));
}

struct FlashReader { const esp_partition_t* partition; size_t offset; };

int readFlash(void* context, unsigned char* buffer, size_t size) {
    auto& flash = *static_cast<FlashReader*>(context);
    if (esp_partition_read(flash.partition, flash.offset, buffer, size) != ESP_OK) return -1;
    flash.offset += size;
    return size;
}

bool matches(const unsigned char digest[32], const char* expected) {
    constexpr char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i)
        if (expected[2 * i] != hex[digest[i] >> 4] || expected[2 * i + 1] != hex[digest[i] & 15]) return false;
    return true;
}

bool correctImage(FILE* file, const Target& target) {
    esp_image_header_t header;
    esp_image_segment_header_t segment;
    esp_app_desc_t desc;
    if (fread(&header, sizeof(header), 1, file) != 1 ||
        fread(&segment, sizeof(segment), 1, file) != 1 ||
        fread(&desc, sizeof(desc), 1, file) != 1) return false;
    return header.magic == ESP_IMAGE_HEADER_MAGIC && header.chip_id == ESP_CHIP_ID_ESP32S3 &&
        segment.data_len >= sizeof(desc) && desc.magic_word == ESP_APP_DESC_MAGIC_WORD &&
        (!target.project || strncmp(desc.project_name, target.project, sizeof(desc.project_name)) == 0);
}

bool install(FILE* file, const esp_partition_t* partition, size_t length) {
    esp_ota_handle_t handle;
    if (esp_ota_begin(partition, length, &handle) != ESP_OK) return false;
    unsigned char buffer[BlockSize];
    for (size_t pos = 0; pos < length;) {
        const size_t remaining = length - pos;
        const size_t count = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        if (fread(buffer, 1, count, file) != count || esp_ota_write(handle, buffer, count) != ESP_OK) {
            esp_ota_abort(handle);
            return false;
        }
        pos += count;
        percent.store(unsigned(uint64_t(pos) * 100 / length));
        vTaskDelay(1);
    }
    return esp_ota_end(handle) == ESP_OK;
}

bool busy(State s) {
    return s == State::Receiving || s == State::Checking || s == State::Installing;
}

bool beginUpload() {
    State previous = current.load();
    do {
        if (previous == State::Closed || previous == State::Monitoring || busy(previous) ||
            restartAtMs.load()) return false;
    } while (!current.compare_exchange_weak(previous, State::Receiving));
    percent.store(0);
    return true;
}

bool readDigest(httpd_req_t* req, const char* header, char (&expected)[65]) {
    return httpd_req_get_hdr_value_str(req, header, expected, sizeof(expected)) == ESP_OK &&
        strlen(expected) == 64 && strspn(expected, "0123456789abcdef") == 64;
}

bool validSdPath(const char* path) {
    for (const char* start = path;;) {
        const size_t size = strcspn(start, "/");
        if (!size || start[0] == '.' || start[0] == ' ' || start[size - 1] == '.' ||
            start[size - 1] == ' ' || (size == 10 && !strncasecmp(start, "SDWIFI.TMP", size)))
            return false;
        for (size_t i = 0; i < size; ++i) {
            const unsigned char ch = start[i];
            if (ch < 32 || ch >= 127 || strchr("\\:*?<>|\"", ch)) return false;
        }
        if (size >= 9 && !strncasecmp(start + size - 9, ".previous", 9)) return false;
        if (!start[size]) return true;
        start += size + 1;
    }
}

bool createParents(char* path) {
    for (char* slash = path + 4; (slash = strchr(slash, '/')) != nullptr; ++slash) {
        *slash = 0;
        bool ok = mkdir(path, 0777) == 0;
        if (!ok && errno == EEXIST) {
            struct stat info;
            ok = stat(path, &info) == 0 && S_ISDIR(info.st_mode);
        }
        *slash = '/';
        if (!ok) return false;
    }
    return true;
}

const char* receiveSdFile(httpd_req_t* req, char* target, const char* expected) {
    constexpr char temporary[] = "/sd/SDWIFI.TMP";
    if (!createParents(target)) return "Could not create directories";
    struct stat info;
    bool exists = stat(target, &info) == 0;
    if (exists && !S_ISREG(info.st_mode)) return "Destination is not a file";
    char backup[192];
    snprintf(backup, sizeof(backup), "%s.previous", target);
    if (stat(backup, &info) == 0) {
        if (!S_ISREG(info.st_mode)) return "Backup is not a file";
        if (!exists) {
            if (rename(backup, target) != 0) return "Could not restore previous file";
            exists = true;
        } else if (unlink(backup) != 0) return "Could not clear previous backup";
    }

    FILE* file = fopen(temporary, "wb");
    if (!file) return "Could not open staging file";
    unsigned char digest[32];
    const char* error = nullptr;
    if (!hashStream(readRequest, req, req->content_len, digest, file))
        error = "Incomplete upload or microSD write";
    else if (!matches(digest, expected)) error = "SHA-256 mismatch";
    else if (fflush(file) != 0 || fsync(fileno(file)) != 0) error = "Could not flush microSD";
    if (fclose(file) != 0 && !error) error = "Could not close staged file";
    if (!error) {
        current.store(State::Checking);
        file = fopen(temporary, "rb");
        if (!file) error = "Could not reopen staged file";
        else {
            if (!hashStream(readFile, file, req->content_len, digest) || !matches(digest, expected) ||
                fgetc(file) != EOF || ferror(file)) error = "microSD readback SHA-256 mismatch";
            fclose(file);
        }
    }
    if (!error) {
        if (exists && rename(target, backup) != 0) error = "Could not back up previous file";
        else if (rename(temporary, target) != 0) {
            if (exists) rename(backup, target);
            error = "Could not publish verified file";
        } else if (exists) unlink(backup);
    }
    if (error) unlink(temporary);
    return error;
}

esp_err_t control(httpd_req_t* req) {
    if (!ArcadeLogNetwork::authorized(req))
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid key");
    const auto length = req->content_len;
    if (!length || length >= ControlSize)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid command length");
    if (busy(current.load()) || restartAtMs.load() || controlReady.load()) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Controller busy");
    }
    char command[ControlSize];
    for (size_t read = 0; read < length;) {
        const int count = httpd_req_recv(req, command + read, length - read);
        if (count <= 0) return ESP_FAIL;
        read += count;
    }
    command[length] = 0;
    if (strspn(command, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_") != length ||
        (strcmp(command, "MENU") && strcmp(command, "WIFI UPDATE START") &&
         strcmp(command, "WIFI UPDATE STOP") && strncmp(command, "GAME ", 5) &&
         strncmp(command, "EFFECT ", 7)))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unknown control command");

    memcpy(controlCommand, command, length + 1);
    const auto reply = httpd_resp_sendstr(req, "OK queued\n");
    if (reply == ESP_OK) controlReady.store(true);
    return reply;
}

esp_err_t uploadSd(httpd_req_t* req) {
    if (!ArcadeLogNetwork::authorized(req))
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid key");
    if (!sdReady.load())
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "microSD required for upload");
    char relative[128], expected[65];
    if (httpd_req_get_hdr_value_str(req, "X-SD-Path", relative, sizeof(relative)) != ESP_OK ||
        !validSdPath(relative) || !readDigest(req, "X-File-SHA256", expected) ||
        req->content_len > 0x7fffffff)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid path, length or SHA-256");
    if (!beginUpload()) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Update unavailable");
    }
    char target[sizeof(relative) + 4];
    snprintf(target, sizeof(target), "/sd/%s", relative);
    if (const char* error = receiveSdFile(req, target, expected)) {
        ArcadeLog::print("ARCADE WIFI: microSD upload failed: %s (%s)\n", relative, error);
        current.store(State::Failed);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);
    }
    ArcadeLog::print("ARCADE WIFI: verified microSD file %s, %u bytes\n", relative, unsigned(req->content_len));
    percent.store(100);
    current.store(State::Done);
    return httpd_resp_sendstr(req, "OK verified\n");
}

esp_err_t upload(httpd_req_t* req) {
    if (!ArcadeLogNetwork::authorized(req))
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid key");
    if (!sdReady.load())
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "microSD required for update");
    char expected[65];
    if (httpd_req_get_hdr_value_str(req, "X-Image-SHA256", expected, sizeof(expected)) != ESP_OK ||
        strlen(expected) != 64 || strspn(expected, "0123456789abcdef") != 64)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected SHA-256");
    const auto* target = static_cast<const Target*>(req->user_ctx);
    const uint8_t nextSlot = activeSlot == 1 ? 2 : 1;
    const auto* partition = target->partition ? ArcadeBoot::partition(target->partition) : launcherSlot(nextSlot);
    const size_t length = req->content_len;
    const size_t minimum = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t);
    if (!partition || partition == esp_ota_get_running_partition() ||
        length < minimum || length > partition->size)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid image size or partition");
    if (!beginUpload()) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Update unavailable");
    }

    unsigned char digest[32];
    const char* error = nullptr;
    FILE* file = fopen(StagingFile, "wb");
    if (!file) error = "Could not open staging file on microSD";
    else {
        if (!hashStream(readRequest, req, length, digest, file)) error = "Incomplete upload or microSD write";
        else if (!matches(digest, expected)) error = "SHA-256 mismatch";
        else if (fflush(file) != 0 || fsync(fileno(file)) != 0) error = "Could not flush microSD";
        if (fclose(file) != 0 && !error) error = "Could not close microSD file";
    }
    if (!error) {
        current.store(State::Checking);
        file = fopen(StagingFile, "rb");
        if (!file) error = "Could not reopen staged image";
        else {
            if (!correctImage(file, *target)) error = "Wrong firmware for selected game";
            else if (fseek(file, 0, SEEK_SET) != 0 || !hashStream(readFile, file, length, digest) ||
                     !matches(digest, expected))
                error = "Staged image verification failed";
            else if (fseek(file, 0, SEEK_SET) != 0) error = "Could not rewind staged image";
            else {
                percent.store(0);
                current.store(State::Installing);
                if (!install(file, partition, length)) error = "Flash write or image validation failed";
                else {
                    FlashReader flash{partition, 0};
                    if (!hashStream(readFlash, &flash, length, digest) || !matches(digest, expected))
                        error = "Flash readback SHA-256 mismatch";
                }
            }
            fclose(file);
        }
    }
    unlink(StagingFile);
    if (!error && !target->partition) {
        if (!setSlot(LauncherTrial, nextSlot)) error = "Could not save launcher trial";
        else if (esp_ota_set_boot_partition(partition) != ESP_OK) {
            setSlot(LauncherTrial, 0);
            error = "Could not activate launcher image";
        }
    }
    if (error) {
        ArcadeLog::print("ARCADE WIFI: %s\n", error);
        current.store(State::Failed);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);
    }
    ArcadeLog::print("ARCADE WIFI: verified %s, %u bytes\n", partition->label, unsigned(length));
    current.store(State::Done);
    const auto reply = httpd_resp_sendstr(req, "OK verified\n");
    if (!target->partition) restartAtMs.store(uint32_t(esp_timer_get_time() / 1000) + 2000);
    return reply;
}


}

void checkLauncherBoot() {
    if (nvs_flash_init() != ESP_OK) return;
    const auto* running = esp_ota_get_running_partition();
    if (!strcmp(running->label, LauncherA)) activeSlot = 1;
    if (!strcmp(running->label, LauncherB)) activeSlot = 2;
    const uint8_t preferred = getSlot(LauncherPreference);
    if (activeSlot == preferred || preferred > 2) return;
    if (activeSlot && esp_reset_reason() == ESP_RST_SW &&
        getSlot(LauncherTrial) == activeSlot && setSlot(LauncherTrial, 0)) {
        trialBoot = true;
        return;
    }
    const auto* fallback = launcherSlot(preferred);
    if (fallback && esp_ota_set_boot_partition(fallback) == ESP_OK) esp_restart();
    // A trial can still run if no rescue partition is available.
}

void confirmLauncherBoot(bool ready) {
    if (!trialBoot) return;
    if (ready && setSlot(LauncherPreference, activeSlot)) {
        ArcadeLog::line("ARCADE WIFI: launcher confirmed");
        resume(true);
        return;
    }
    const auto* fallback = launcherSlot(getSlot(LauncherPreference));
    if (fallback && esp_ota_set_boot_partition(fallback) == ESP_OK) esp_restart();
}

void restartIfPending(uint32_t now) {
    const uint32_t deadline = restartAtMs.load();
    if (deadline && int32_t(now - deadline) >= 0) esp_restart();
}

bool start(bool hasSd) {
    if (current.load() != State::Closed) return false;
    const auto server = ArcadeLogNetwork::start("launcher", 8192);
    if (!server) return false;
    for (const auto& target : targets) {
        httpd_uri_t uri = {};
        uri.uri = target.uri;
        uri.method = HTTP_POST;
        uri.handler = upload;
        uri.user_ctx = const_cast<Target*>(&target);
        if (httpd_register_uri_handler(server, &uri) != ESP_OK) {
            ArcadeLogNetwork::stop();
            return false;
        }
    }
    httpd_uri_t sdUri = {};
    sdUri.uri = "/sd/upload";
    sdUri.method = HTTP_POST;
    sdUri.handler = uploadSd;
    if (httpd_register_uri_handler(server, &sdUri) != ESP_OK) {
        ArcadeLogNetwork::stop();
        return false;
    }
    httpd_uri_t controlUri = {};
    controlUri.uri = "/control";
    controlUri.method = HTTP_POST;
    controlUri.handler = control;
    if (httpd_register_uri_handler(server, &controlUri) != ESP_OK) {
        ArcadeLogNetwork::stop();
        return false;
    }
    sdReady.store(hasSd);
    percent.store(0);
    current.store(State::Monitoring);
    return true;
}

bool monitor() {
    State previous = current.load();
    do {
        if (!showsScreen(previous) || busy(previous)) return false;
    } while (!current.compare_exchange_weak(previous, State::Monitoring));
    ArcadeLog::line("ARCADE WIFI: live log monitor enabled");
    return true;
}

bool resume(bool hasSd) {
    sdReady.store(hasSd);
    State previous = State::Monitoring;
    if (!current.compare_exchange_strong(previous, State::Waiting)) return false;
    percent.store(0);
    return true;
}

bool takeControl(char (&command)[ControlSize]) {
    if (!controlReady.load()) return false;
    memcpy(command, controlCommand, sizeof(command));
    controlReady.store(false);
    return true;
}

State state() { return current.load(); }
unsigned progress() { return percent.load(); }
}
