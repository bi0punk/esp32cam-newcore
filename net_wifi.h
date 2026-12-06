#pragma once
#include <Arduino.h>
#include <IPAddress.h>

namespace net {

enum class State { Idle, Connecting, Connected, Portal, Failed };

void   begin();
void   loop();
bool   connected();
State  state();
const char* stateName();
IPAddress ip();
int    rssi();
String apSsid();
int    retries();

}  // namespace net
