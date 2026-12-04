#pragma once
#include "WiFi.h"
struct DNSServer { bool started = false; bool start(int, const char *, IPAddress) { started = true; return true; } void processNextRequest() {} };
