// Experimental Xbox 360-compatible USB device for Horizon OS.
// XUSB wire-format reference: https://gist.github.com/DJm00n/a6bbcb810879daa9354dee4a02a6b34e
// libnx device setup reference: nx/source/runtime/devices/usb_comms.c.
#include <switch.h>
#include <stdio.h>
#include <string.h>

#include "ui.h"

#define IN_EP 0x81
#define OUT_EP 0x01
#define REPORT_SIZE 20
#define PACKET_SIZE 32

// USB DMA buffers must be page-aligned and must outlive pending transfers.
static u8 tx[0x1000] __attribute__((aligned(0x1000)));
static u8 rx[0x1000] __attribute__((aligned(0x1000)));

static void put16(u8 *p, u16 value) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
}

static s16 axis(s32 v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (s16)v;
}

static void encodeReport(PadState *pad) {
    static const struct { u64 nx; u16 xbox; } buttons[] = {
        {HidNpadButton_Up, 0x0001}, {HidNpadButton_Down, 0x0002},
        {HidNpadButton_Left, 0x0004}, {HidNpadButton_Right, 0x0008},
        {HidNpadButton_Plus, 0x0010}, {HidNpadButton_Minus, 0x0020},
        {HidNpadButton_StickL, 0x0040}, {HidNpadButton_StickR, 0x0080},
        {HidNpadButton_L, 0x0100}, {HidNpadButton_R, 0x0200},
        {HidNpadButton_B, 0x1000}, {HidNpadButton_A, 0x2000},
        {HidNpadButton_Y, 0x4000}, {HidNpadButton_X, 0x8000}
    };
    u64 held = padGetButtons(pad);
    u16 mask = 0;
    for (size_t i = 0; i < sizeof(buttons)/sizeof(buttons[0]); ++i)
        if (held & buttons[i].nx) mask |= buttons[i].xbox;
    memset(tx, 0, REPORT_SIZE);
    tx[1] = REPORT_SIZE;
    put16(tx + 2, mask);
    tx[4] = held & HidNpadButton_ZL ? 255 : 0;
    tx[5] = held & HidNpadButton_ZR ? 255 : 0;
    HidAnalogStickState left = padGetStickPos(pad, 0);
    HidAnalogStickState right = padGetStickPos(pad, 1);
    put16(tx + 6, (u16)axis(left.x));
    put16(tx + 8, (u16)axis(left.y));
    put16(tx + 10, (u16)axis(right.x));
    put16(tx + 12, (u16)axis(right.y));
}

// Horizon generates the configuration header; append only interface data.
static Result addConfig(UsbDsInterface *iface, UsbDeviceSpeed speed) {
    const bool super = speed == UsbDeviceSpeed_Super;
    const bool full = speed == UsbDeviceSpeed_Full;
    const u8 interface[] = {9, 4, iface->interface_index, 0, 2, 0xff, 0x5d, 1, 0};
    const u8 xusb[] = {16, 0x21, 0x10, 0x01, 0x01, 0x24, IN_EP, 0x14,
                       0x03, 0x00, 0x03, 0x13, OUT_EP, 0x00, 0x03, 0x00};
    const u8 in[] = {7, 5, IN_EP, 3, PACKET_SIZE, 0, full ? 4 : 6};
    const u8 out[] = {7, 5, OUT_EP, 3, PACKET_SIZE, 0, full ? 8 : 7};
    const u8 companion[] = {6, 0x30, 0, 0, PACKET_SIZE, 0};
    Result rc = usbDsInterface_AppendConfigurationData(iface, speed, interface, sizeof(interface));
    if (R_SUCCEEDED(rc)) rc = usbDsInterface_AppendConfigurationData(iface, speed, xusb, sizeof(xusb));
    if (R_SUCCEEDED(rc)) rc = usbDsInterface_AppendConfigurationData(iface, speed, in, sizeof(in));
    if (R_SUCCEEDED(rc) && super) rc = usbDsInterface_AppendConfigurationData(iface, speed, companion, sizeof(companion));
    if (R_SUCCEEDED(rc)) rc = usbDsInterface_AppendConfigurationData(iface, speed, out, sizeof(out));
    if (R_SUCCEEDED(rc) && super) rc = usbDsInterface_AppendConfigurationData(iface, speed, companion, sizeof(companion));
    return rc;
}

static Result configureUsb(UsbDsInterface **iface, UsbDsEndpoint **in, UsbDsEndpoint **out, const char **stage) {
    const u16 language = 0x0409;
    u8 manufacturer = 0, product = 0;
    *stage = "string descriptors";
    Result rc = usbDsAddUsbLanguageStringDescriptor(NULL, &language, 1);
    if (R_SUCCEEDED(rc)) rc = usbDsAddUsbStringDescriptor(&manufacturer, "NXInput");
    if (R_SUCCEEDED(rc)) rc = usbDsAddUsbStringDescriptor(&product, "NXInput USB Controller");
    if (R_FAILED(rc)) return rc;

    // Compatibility identity for development/testing; not an assigned NXInput VID/PID.
    struct usb_device_descriptor dev = {
        .bLength = USB_DT_DEVICE_SIZE, .bDescriptorType = USB_DT_DEVICE,
        .bcdUSB = 0x0200, .bDeviceClass = 0xff, .bDeviceSubClass = 0xff,
        .bDeviceProtocol = 0xff, .bMaxPacketSize0 = 64,
        .idVendor = 0x045e, .idProduct = 0x028e, .bcdDevice = 0x0114,
        .iManufacturer = manufacturer, .iProduct = product, .bNumConfigurations = 1
    };
    *stage = "device descriptors";
    rc = usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Full, &dev);
    if (R_SUCCEEDED(rc)) rc = usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_High, &dev);
    dev.bcdUSB = 0x0300;
    dev.bMaxPacketSize0 = 9;
    if (R_SUCCEEDED(rc)) rc = usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Super, &dev);
    static const u8 bos[] = {5, 0x0f, 22, 0, 2,
                             7, 0x10, 2, 2, 0, 0, 0,
                             10, 0x10, 3, 0, 0x0e, 0, 3, 0, 0, 0};
    if (R_SUCCEEDED(rc)) rc = usbDsSetBinaryObjectStore(bos, sizeof(bos));
    if (R_FAILED(rc)) return rc;

    *stage = "register interface";
    rc = usbDsRegisterInterface(iface);
    if (R_FAILED(rc)) return rc;
    *stage = "configuration descriptors";
    rc = addConfig(*iface, UsbDeviceSpeed_Full);
    if (R_SUCCEEDED(rc)) rc = addConfig(*iface, UsbDeviceSpeed_High);
    if (R_SUCCEEDED(rc)) rc = addConfig(*iface, UsbDeviceSpeed_Super);
    if (R_FAILED(rc)) return rc;

    *stage = "register endpoints";
    rc = usbDsInterface_RegisterEndpoint(*iface, in, IN_EP);
    if (R_SUCCEEDED(rc)) rc = usbDsInterface_RegisterEndpoint(*iface, out, OUT_EP);
    if (R_FAILED(rc)) return rc;
    *stage = "enable USB";
    rc = usbDsInterface_EnableInterface(*iface);
    if (R_SUCCEEDED(rc)) rc = usbDsEnable();
    return rc;
}

static int initVibration(PadState *pad, HidVibrationDeviceHandle handles[2]) {
    u32 style = padGetStyleSet(pad);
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
    } else if (!(style & HidNpadStyleTag_NpadFullKey)) return 0;
    return R_SUCCEEDED(hidInitializeVibrationDevices(handles, count, id, tag)) ? count : 0;
}

static void rumble(HidVibrationDeviceHandle handles[2], int count, u8 strong, u8 weak) {
    if (!count) return;
    HidVibrationValue value = {
        .amp_low = strong / 255.0f, .freq_low = 160.0f,
        .amp_high = weak / 255.0f, .freq_high = 320.0f
    };
    HidVibrationValue values[2] = {value, value};
    hidSendVibrationValues(handles, values, count);
}

static bool completed(UsbDsEndpoint *ep, u32 id, u32 *size, Result *rc) {
    if (R_FAILED(eventWait(&ep->CompletionEvent, 0))) return false;
    eventClear(&ep->CompletionEvent);
    UsbDsReportData report;
    *rc = usbDsEndpoint_GetReportData(ep, &report);
    if (R_SUCCEEDED(*rc)) *rc = usbDsParseReportData(&report, id, NULL, size);
    return true;
}

void runUsbXinput(PadState *pad) {
    consoleClear();
    printf(UI_TITLE "USB XInput   " UI_WARN "Experimental" UI_END UI_RULE
           "\x1b[5;5HStatus     Initializing USB..."
           "\x1b[8;5HTest on Windows"
           "\x1b[10;5H" UI_KEY("1") "  Connect the Switch directly to your PC with a USB data cable."
           "\x1b[12;5H" UI_KEY("2") "  Press Win + R, type joy.cpl and press Enter."
           "\x1b[14;5H" UI_KEY("3") "  Select the controller and open Properties > Test."
           "\x1b[15;10HCheck the buttons, sticks and triggers. ZL and ZR are digital."
           "\x1b[18;5HNo controller listed? Check the cable and restart USB mode."
           "\x1b[21;5H" UI_EXIT);
    consoleUpdate(NULL);
    if (hosversionBefore(5, 0, 0)) {
        printf("\x1b[5;16H" UI_WARN "Requires Switch system version 5.0.0 or later." UI_END "\x1b[K");
        consoleUpdate(NULL);
        svcSleepThread(3000000000ULL);
        return;
    }

    const char *stage = "usb:ds initialization";
    UsbDsInterface *iface = NULL;
    UsbDsEndpoint *in = NULL, *out = NULL;
    Result rc = usbDsInitialize();
    const bool initialized = R_SUCCEEDED(rc);
    if (initialized) rc = configureUsb(&iface, &in, &out, &stage);
    if (R_FAILED(rc)) {
        printf("\x1b[5;16H" UI_WARN "USB error (%s): %08X" UI_END "\x1b[K", stage, rc);
        if (initialized) usbDsExit();
        consoleUpdate(NULL);
        svcSleepThread(4000000000ULL);
        return;
    }

    bool wasConnected = false, inPending = false, outPending = false;
    u32 inId = 0, outId = 0, size = 0;
    UsbState oldState = (UsbState)0xff;
    HidVibrationDeviceHandle handles[2];
    int count = 0;

    while (appletMainLoop()) {
        padUpdate(pad);
        u64 held = padGetButtons(pad);
        if ((held & HidNpadButton_Plus) && (held & HidNpadButton_Minus)) break;
        UsbState state;
        stage = "USB state";
        rc = usbDsGetState(&state);
        if (R_FAILED(rc)) break;
        if (state != oldState) {
            printf("\x1b[5;16H%s" UI_END "  (USB state %d)\x1b[K",
                   state == UsbState_Configured ? UI_OK "Configured" : UI_WARN "Waiting for PC",
                   (int)state);
            consoleUpdate(NULL);
            oldState = state;
        }
        if (state != UsbState_Configured) {
            if (wasConnected) {
                printf("\x1b[5;16H" UI_WARN "Disconnected or suspended. Restart USB mode." UI_END "\x1b[K");
                consoleUpdate(NULL);
                svcSleepThread(1000000000ULL);
                break;
            }
            svcSleepThread(4000000ULL);
            continue;
        }
        wasConnected = true;
        if (!count) count = initVibration(pad, handles);

        stage = "USB IN report";
        if (inPending && completed(in, inId, &size, &rc)) {
            inPending = false;
            if (R_FAILED(rc)) break;
        }
        if (!inPending) {
            encodeReport(pad);
            rc = usbDsEndpoint_PostBufferAsync(in, tx, REPORT_SIZE, &inId);
            if (R_FAILED(rc)) break;
            inPending = true;
        }

        stage = "USB OUT report";
        if (outPending && completed(out, outId, &size, &rc)) {
            outPending = false;
            if (R_FAILED(rc)) break;
            // Xbox 360 rumble packet: 00 08 00 strong weak 00 00 00.
            if (size >= 8 && rx[0] == 0 && rx[1] == 8)
                rumble(handles, count, rx[3], rx[4]);
            // LED commands are accepted but not applied.
        }
        if (!outPending) {
            rc = usbDsEndpoint_PostBufferAsync(out, rx, PACKET_SIZE, &outId);
            if (R_FAILED(rc)) break;
            outPending = true;
        }
        svcSleepThread(1000000ULL);
    }

    rumble(handles, count, 0, 0);
    if (inPending) usbDsEndpoint_Cancel(in);
    if (outPending) usbDsEndpoint_Cancel(out);
    usbDsDisable();
    usbDsExit();
    if (R_FAILED(rc)) {
        printf("\x1b[5;16H" UI_WARN "USB error (%s): %08X" UI_END "\x1b[K", stage, rc);
        consoleUpdate(NULL);
        svcSleepThread(4000000000ULL);
    }
}
