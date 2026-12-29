#pragma once

#include <arpa/inet.h>
#include <stdbool.h>

#define PORT 8192
#define MAX_SERVERS 8

typedef struct {
    struct in_addr addresses[MAX_SERVERS];
    int count;
} ServerList;

bool loadIp(struct in_addr *ip);
bool saveIp(const char *text);
int startDiscovery(struct in_addr broadcast, const struct in_addr *saved);
void pollDiscovery(int socketFd, ServerList *servers);
