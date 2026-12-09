#pragma once

#include <stdint.h>

namespace WifiUpdate {
inline constexpr char Network[] = "Arcade-Update";
enum class State { Closed, Waiting, Receiving, Checking, Installing, Done, Failed, Monitoring };
void checkLauncherBoot();
void confirmLauncherBoot(bool ready);
void restartIfPending(uint32_t now);
bool start(bool hasSd);
bool monitor();
bool resume(bool hasSd);
inline bool showsScreen(State s) { return s != State::Closed && s != State::Monitoring; }
State state();
unsigned progress();
constexpr unsigned ControlSize = 64;
bool takeControl(char (&command)[ControlSize]);
}
