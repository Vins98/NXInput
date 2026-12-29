#include "wireless.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define CONFIG_DIR "sdmc:/config/NXInput"
#define IP_FILE CONFIG_DIR "/ip.txt"

bool loadIp(struct in_addr *ip) {
    FILE *file = fopen(IP_FILE, "rb");
    if (!file) return false;

    char text[INET_ADDRSTRLEN + 2];
    size_t size = fread(text, 1, sizeof(text), file);
    bool complete = !ferror(file) && size < sizeof(text);
    fclose(file);
    if (!complete || memchr(text, '\0', size)) return false;
    if (size && text[size - 1] == '\n') size--;
    if (size && text[size - 1] == '\r') size--;
    text[size] = '\0';
    return inet_pton(AF_INET, text, ip) == 1;
}

bool saveIp(const char *text) {
    if (mkdir("sdmc:/config", 0777) && errno != EEXIST) return false;
    if (mkdir(CONFIG_DIR, 0777) && errno != EEXIST) return false;
    FILE *file = fopen(IP_FILE, "w");
    if (!file) return false;
    bool written = fprintf(file, "%s\n", text) > 0;
    return fclose(file) == 0 && written;
}

static bool sendDiscovery(int fd, struct in_addr address) {
    const char request[] = "xbox_switch";
    struct sockaddr_in target = {
        .sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr = address
    };
    return sendto(fd, request, sizeof(request), 0,
        (struct sockaddr *)&target, sizeof(target)) == sizeof(request);
}

int startDiscovery(struct in_addr broadcast, const struct in_addr *saved) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    int on = 1;
    bool sent = setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) == 0 &&
        sendDiscovery(fd, broadcast);
    if (saved && saved->s_addr != broadcast.s_addr && sendDiscovery(fd, *saved)) sent = true;
    if (sent) return fd;
    close(fd);
    return -1;
}

void pollDiscovery(int fd, ServerList *servers) {
    const char reply[] = "xbox";
    char packet[sizeof(reply) + 1];
    struct sockaddr_in from;
    socklen_t len = sizeof(from);
    ssize_t size = recvfrom(fd, packet, sizeof(packet), MSG_DONTWAIT,
        (struct sockaddr *)&from, &len);
    if ((size != sizeof(reply) - 1 && size != sizeof(reply)) ||
        from.sin_port != htons(PORT) || memcmp(packet, reply, size) != 0) return;

    for (int i = 0; i < servers->count; i++) {
        if (servers->addresses[i].s_addr == from.sin_addr.s_addr) return;
    }
    if (servers->count < MAX_SERVERS) servers->addresses[servers->count++] = from.sin_addr;
}
