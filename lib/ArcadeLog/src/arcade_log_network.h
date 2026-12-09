#pragma once
#include "esp_http_server.h"

namespace ArcadeLogNetwork {
inline constexpr char Network[] = "Arcade-Update";
bool authorized(httpd_req_t* req);
httpd_handle_t start(const char* app, unsigned stackSize = 6144);
httpd_handle_t startGame(const char* app);
void stop();
}
