#pragma once
#include <netinet/in.h>
#include <stdbool.h>
extern struct in_addr __3dslink_host;
int link3dsConnectToHost(bool stdin_enabled, bool stdout_enabled);
