#include <switch.h>

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <errno.h>
#include <netdb.h>
#include <unistd.h>
#include <time.h>

#include "ui.h"
#include "wireless.h"
#define CPU_CLOCK 204E6 //204MHz is the sweet spot between latency and battery life, still can be overriden by using sys-clk
#define RUMBLE_TIMEOUT_NS 300000000ULL

char ipAddress[16];
u8 data[5];
PadState pad;
static bool rumbleConnected;

// Implemented in usb_xinput.c; does not initialize networking.
void runUsbXinput(PadState *input);

static Result setRumble(const HidVibrationDeviceHandle *handles, int count, u8 low, u8 high) {
    HidVibrationValue value = {
        .amp_low = low / 255.0f,
        .freq_low = 160.0f,
        .amp_high = high / 255.0f,
        .freq_high = 320.0f
    };
    HidVibrationValue values[2] = {value, value};
    return hidSendVibrationValues(handles, values, count);
}

void * get_in_addr(struct sockaddr *sa) {
    if (sa->sa_family == AF_INET) {
        return &(((struct sockaddr_in*)sa)->sin_addr);
    }
    return &(((struct sockaddr_in6*)sa)->sin6_addr);
}

int broadcast(int sck, char * host, char * port) {
    uint8_t msg[] = "xbox_switch_rumble";
    char buffer[128] = {0};
    struct hostent * he;
    struct sockaddr_in remote;
    struct sockaddr_storage from;
    socklen_t from_len = sizeof(from);

    if ((he = gethostbyname(host)) == NULL) {
        printf("\x1b[7;5H" UI_WARN "Cannot resolve the address. Check your network." UI_END);
        consoleUpdate(NULL);
        svcSleepThread(2000000000);
        return -1;
    }

    remote.sin_family = AF_INET;
    remote.sin_port = htons(atoi(port));
    remote.sin_addr = *(struct in_addr *)he->h_addr;
    memset(remote.sin_zero, 0, sizeof(remote.sin_zero));

    int on=1;
    setsockopt(sck, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 100000; 
    setsockopt(sck, SOL_SOCKET, SO_RCVTIMEO,&tv,sizeof(tv));

    printf("\x1b[5;5HServer     %s"
           "\x1b[7;5HStatus     Waiting for a reply..."
           "\x1b[12;5H" UI_KEY("B") "  Cancel and return to server selection", host);
    consoleUpdate(NULL);

    time_t start_time = time(NULL); 
    int timeout_seconds = 15;

    while(1) {    
        //1. Check Timeout
        if (difftime(time(NULL), start_time) >= timeout_seconds) {
            printf("\x1b[7;16H" UI_WARN "Timed out. Check that the PC server is running." UI_END "\x1b[K"
                   "\x1b[12;5H\x1b[K");
            consoleUpdate(NULL);
            svcSleepThread(2000000000); 
            return -1; 
        }

        //2. Check Cancellation
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);
        if (kDown & HidNpadButton_B) {
            return -1;
        }

        //3. Send&Receive
        sendto(sck, msg, sizeof(msg), 0, (struct sockaddr *)&remote, sizeof(remote));
        
        memset(buffer, 0, sizeof(buffer));
        int len = recvfrom(sck, buffer, sizeof(buffer)-1, 0, (struct sockaddr *)&from, &from_len);

        if (len > 0) {
            buffer[len] = '\0';
            if (strcmp("xbox", buffer) == 0 || strcmp("xbox_rumble", buffer) == 0) {
                rumbleConnected = strcmp("xbox_rumble", buffer) == 0;
                char addr[40] = {0};
                const char * ptr = inet_ntop(from.ss_family, get_in_addr((struct sockaddr *)&from), addr, sizeof(addr));
                strcpy(ipAddress, ptr);
                return 0; 
            }
        }
        
    }
}

void updateButtonState(int s, struct sockaddr_in *si_other, int slen, u64 kHeld, u64 kDown, u64 kUp, u64 mask, const char* id_code) {
    if ((kDown & mask) || (kUp & mask)) {
        char packet[2];
        packet[0] = id_code[0]; 
        packet[1] = (kHeld & mask) ? 1 : 0; 
        sendto(s, packet, 2, 0, (struct sockaddr *) si_other, slen);
    }
}

static struct in_addr localBroadcast(void) {
    struct in_addr address = { .s_addr = INADDR_BROADCAST };
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        u32 ip, mask;
        if (R_SUCCEEDED(nifmGetCurrentIpConfigInfo(&ip, &mask, NULL, NULL, NULL)) &&
            ip && mask && mask != 0xffffffffU) {
            address.s_addr = ip | ~mask;
        }
        nifmExit();
    }
    return address;
}

static bool selectIp(struct in_addr *ip, const struct in_addr *saved) {
    u8 *blocks = (u8 *)&ip->s_addr;
    int block = 0;
    ServerList servers = {0};
    int fd = -1;
    u64 started = 0;
    bool refresh = true;
    bool confirmed = false;
    const char *status = "";

    printf(UI_TITLE "Wireless   /   Select a server" UI_RULE
           "\x1b[5;5HClick Start Server on your PC. Search briefly connects to each server."
           "\x1b[7;5H" UI_KEY("L / R") "  Select server      " UI_KEY("X") "  Search again"
           "\x1b[21;5HManual entry"
           "\x1b[23;5H" UI_KEY("Left / Right") "  Select field"
           "\x1b[24;5H" UI_KEY("Up / Down") "     +1 / -1          " UI_KEY("ZL / ZR") "  -10 / +10"
           "\x1b[27;5H" UI_KEY("A") "  Save this IP and connect");

    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);

        if (refresh || (down & HidNpadButton_X)) {
            if (fd >= 0) close(fd);
            servers.count = 0;
            fd = startDiscovery(localBroadcast(), saved);
            started = armGetSystemTick();
            status = fd < 0 ? "Search unavailable. Enter IP manually." : "Searching...";
            refresh = false;
        }
        if (fd >= 0) {
            pollDiscovery(fd, &servers);
            if (armTicksToNs(armGetSystemTick() - started) >= 3000000000ULL) {
                close(fd);
                fd = -1;
                status = servers.count ? "" : "None found. Enter IP manually or press X.";
            }
        }

        if (down & HidNpadButton_Up) blocks[block]++;
        if (down & HidNpadButton_Down) blocks[block]--;
        if (down & HidNpadButton_ZR) blocks[block] += 10;
        if (down & HidNpadButton_ZL) blocks[block] -= 10;
        if ((down & HidNpadButton_Right) && block < 3) block++;
        if ((down & HidNpadButton_Left) && block > 0) block--;

        if (servers.count && (down & (HidNpadButton_L | HidNpadButton_R))) {
            int index = 0;
            while (index < servers.count && servers.addresses[index].s_addr != ip->s_addr) index++;
            if (down & HidNpadButton_L) index = index == 0 ? servers.count - 1 : index - 1;
            else index = index + 1 >= servers.count ? 0 : index + 1;
            *ip = servers.addresses[index];
        }
        if (down & HidNpadButton_A) {
            confirmed = true;
            break;
        }

        printf("\x1b[9;5HServer IP  ");
        for (int i = 0; i < 4; i++) {
            printf(i == block ? UI_KEY("%d") : "%d", blocks[i]);
            if (i < 3) printf(".");
        }
        printf("\x1b[K\x1b[11;5HServers (%d)   %s\x1b[K", servers.count, status);
        for (int i = 0; i < MAX_SERVERS; i++) {
            printf("\x1b[%d;5H\x1b[K", 12 + i);
            if (i < servers.count) {
                printf("%s %s" UI_END, servers.addresses[i].s_addr == ip->s_addr ? UI_OK ">" : " ",
                    inet_ntoa(servers.addresses[i]));
            }
        }
        consoleUpdate(NULL);
    }
    if (fd >= 0) close(fd);
    return confirmed;
}

int main(int argc, char* argv[]) {
    int s = -1;
    bool connected = false;

    consoleInit(NULL);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    appletSetScreenShotPermission(0);

    printf(UI_TITLE "Choose a connection" UI_RULE
           "\x1b[6;5H" UI_KEY("A") "  Wireless"
           "\x1b[7;10HConnect the Switch and PC to the same network."
           "\x1b[8;10HInstall ViGEmBus and start NXInput Server on the PC."
           "\x1b[11;5H" UI_KEY("Y") "  USB XInput   " UI_WARN "Experimental" UI_END
           "\x1b[12;10HUse a USB data cable to test the controller on Windows."
           "\x1b[13;10HNo Wi-Fi, NXInput Server or ViGEmBus required."
           "\x1b[16;5H" UI_KEY("+") "  Exit"
           "\x1b[19;5Hlibnx 4.12.0  /  ViGEmBus fork by Vins98");
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Y) {
            runUsbXinput(&pad);
            consoleExit(NULL);
            return 0;
        }
        if (down & HidNpadButton_Plus) {
            consoleExit(NULL);
            return 0;
        }
        if (down & HidNpadButton_A) break;
        consoleUpdate(NULL);
    }
    if (!appletMainLoop()) {
        consoleExit(NULL);
        return 0;
    }
    Result socketRc = socketInitializeDefault();
    if (R_FAILED(socketRc)) {
        printf("\x1b[21;5H" UI_WARN "Network initialization failed: %08X" UI_END, socketRc);
        consoleUpdate(NULL);
        svcSleepThread(2000000000ULL);
        consoleExit(NULL);
        return 0;
    }

    struct in_addr ip, savedIp;
    bool hasSavedIp = loadIp(&savedIp);
    if (hasSavedIp) ip = savedIp;
    else inet_pton(AF_INET, "192.168.1.255", &ip);

    //Main connection loop 
    while(appletMainLoop()) {
        consoleClear();
        if (hosversionBefore(8, 0, 0)) {
          pcvInitialize();
          pcvSetClockRate(PcvModule_CpuBus, CPU_CLOCK); 
        } else {
          ClkrstSession clkrstSession;
          clkrstInitialize();
          clkrstOpenSession(&clkrstSession, PcvModuleId_CpuBus, 3);
          clkrstSetClockRate(&clkrstSession, CPU_CLOCK);
          clkrstCloseSession(&clkrstSession);
        }
        if (!selectIp(&ip, hasSavedIp ? &savedIp : NULL)) break;

        consoleClear();
        printf(UI_TITLE "Wireless" UI_RULE);
        char computersIp[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &ip, computersIp, sizeof(computersIp));
        if (!hasSavedIp || savedIp.s_addr != ip.s_addr) {
            if (saveIp(computersIp)) {
                savedIp = ip;
                hasSavedIp = true;
            } else {
                printf("\x1b[10;5H" UI_WARN "Could not save IP to SD card. Continuing..." UI_END);
            }
        }

        if ((s = socket(AF_INET, SOCK_DGRAM, 0)) == -1) {
            printf("\x1b[7;5H" UI_WARN "Socket failed: %d. Retrying..." UI_END, errno);
            consoleUpdate(NULL);
            svcSleepThread(1000000000);
            continue;
        }

        if (broadcast(s, computersIp, "8192") == 0) {
            connected = true;
            break; // Connection successful!
        } else {
            close(s);
            s = -1;
        }
    }

    if (!connected) {
        socketExit();
        consoleExit(NULL);
        return 0;
    }

    printf("\x1b[5;16H%s\x1b[K"
           "\x1b[7;16H" UI_OK "Connected" UI_END "\x1b[K"
           "\x1b[12;5H" UI_EXIT "\x1b[K"
           "\x1b[15;5HRumble     %s", ipAddress,
           rumbleConnected ? "Enabled. Click Test Rumble on your PC to try it." : "Unavailable on this server.");
    
    consoleUpdate(NULL);

    struct sockaddr_in si_other;
    int slen = sizeof(si_other);
    memset((char *) &si_other, 0, sizeof(si_other));
    si_other.sin_family = AF_INET;
    si_other.sin_port = htons(PORT);
    inet_aton(ipAddress, &si_other.sin_addr);

    HidVibrationDeviceHandle handles[2];
    int handleCount = 0;
    u64 lastRumbleAt = 0;
    u8 activeLow = 0, activeHigh = 0;
    
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 kHeld = padGetButtons(&pad);
        u64 kDown = padGetButtonsDown(&pad);
        u64 kUp = padGetButtonsUp(&pad);

        if ((kHeld & HidNpadButton_Plus) && (kHeld & HidNpadButton_Minus)) break;

        if (rumbleConnected) {
            if (handleCount == 0) {
                u32 style = padGetStyleSet(&pad);
                HidNpadIdType id = HidNpadIdType_No1;
                HidNpadStyleTag tag = HidNpadStyleTag_NpadFullKey;
                int count = 1;
                if (style & HidNpadStyleTag_NpadHandheld) {
                    id = HidNpadIdType_Handheld;
                    tag = HidNpadStyleTag_NpadHandheld;
                    count = 2;
                } else if (style & HidNpadStyleTag_NpadJoyDual) {
                    tag = HidNpadStyleTag_NpadJoyDual;
                    count = 2;
                }
                if (style && R_SUCCEEDED(hidInitializeVibrationDevices(handles, count, id, tag))) {
                    handleCount = count;
                    printf("\x1b[16;5HDevices    %d\x1b[K", handleCount);
                }
            }
            u8 packet[8];
            struct sockaddr_in sender;
            bool received = false;
            u8 low = 0, high = 0;
            for (int i = 0; i < 16; i++) {
                socklen_t senderLen = sizeof(sender);
                ssize_t size = recvfrom(s, packet, sizeof(packet), MSG_DONTWAIT,
                    (struct sockaddr *)&sender, &senderLen);
                if (size < 0) break;
                if (size == 5 && sender.sin_port == si_other.sin_port &&
                    sender.sin_addr.s_addr == si_other.sin_addr.s_addr &&
                    memcmp(packet, "NXR", 3) == 0) {
                    received = true;
                    low = packet[3];
                    high = packet[4];
                    lastRumbleAt = armGetSystemTick();
                }
            }
            if (!received && (activeLow || activeHigh) &&
                armTicksToNs(armGetSystemTick() - lastRumbleAt) >= RUMBLE_TIMEOUT_NS) {
                received = true;
            }
            if (received && handleCount && (low != activeLow || high != activeHigh)) {
                Result rc = setRumble(handles, handleCount, low, high);
                if (R_SUCCEEDED(rc)) {
                    activeLow = low;
                    activeHigh = high;
                }
                printf("\x1b[17;5HLast pulse Low: %3u   High: %3u   Result: %08X\x1b[K", low, high, rc);
            }
        }

        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Up, "\x1");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Down, "\x2");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Left, "\x3");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Right, "\x4");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Minus, "\x5");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Plus, "\x6");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_StickL, "\x7");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_StickR, "\x8");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_L, "\x9");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_R, "\xA");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_A, "\xC");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_B, "\xD");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_X, "\xE");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_Y, "\xF");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_ZL, "\x10");
        updateButtonState(s, &si_other, slen, kHeld, kDown, kUp, HidNpadButton_ZR, "\x11");

        HidAnalogStickState l_stick = padGetStickPos(&pad, 0);
        HidAnalogStickState r_stick = padGetStickPos(&pad, 1);

        data[0] = 0x12;
        data[1] = l_stick.x >> 8; data[2] = l_stick.x & 0xFF;
        data[3] = l_stick.y >> 8; data[4] = l_stick.y & 0xFF;
        sendto(s, data, 5, 0, (struct sockaddr *) &si_other, slen);

        data[0] = 0x13;
        data[1] = r_stick.x >> 8; data[2] = r_stick.x & 0xFF;
        data[3] = r_stick.y >> 8; data[4] = r_stick.y & 0xFF;
        sendto(s, data, 5, 0, (struct sockaddr *) &si_other, slen);

        consoleUpdate(NULL);
        }

    if (handleCount) setRumble(handles, handleCount, 0, 0);
    close(s);
    socketExit();
    consoleExit(NULL);
    return 0;
}
