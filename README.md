# NXInput (formerly SwitchXBOXController)
<img width="848" height="208" alt="NXinput Banner" src="https://github.com/user-attachments/assets/8a54cd10-e36e-4942-a4ce-81c0f5ab1c97" />

Turn your Nintendo Switch into an Xinput wireless controller for your Windows computer!

Based on [WerWolv](https://github.com/WerWolv)'s great work, with the Switch client built against [libnx 4.12.0](https://github.com/switchbrew/libnx/releases/tag/v4.12.0). Firmware compatibility must be verified on hardware.
Why this name change? Well, I didn't like the old name, and I think that NXInput makes a good pun (NX - XInput).
As ScpDriverInterface is deprecated and can cause compatibility issues with Windows 11, this was migrated to yet another deprecated but much more recent driver ([ViGEmBus](https://github.com/nefarius/ViGEmBus)), as we currently don't have any better alternative, and many of us likely already have this installed for some other controller related software.
The client and the server will now be distributed as separate zip files, so keep sure to download both of them.

<img width="500" height="281" alt="0000000000000000_2025-12-30_12-43-51-409" src="https://github.com/user-attachments/assets/eedbfe5b-c8d1-4bc1-9507-b9387466e3b6" />
<img width="419" height="244" alt="image" src="https://github.com/user-attachments/assets/7bb2449e-3ee5-44a5-8337-18d17607b48c" />

## How to use
- Download the latest [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) release and install it if you don't already have it.
- Download the latest [NXInput_Server.zip](https://github.com/Vins98/NXInput/releases/latest/download/NXInput_Server.zip) release, extract it and execute `NXInput_Server.exe` (or `NXInput Server.exe` in CI builds). You might have to allow network access in the firewall settings.
- For the client you have two options:
    - Download NXInput using HB AppStore or Sphaira 
    - Download the latest [NXInput_Client.nro](https://github.com/Vins98/NXInput/releases/latest/download/NXInput_Client.nro) release, and copy it in your `/switch` folder on your Switch SD Card.
- Start the homebrew application using the hbmenu

### Wireless setup

Click **Start Server** on the PC and choose **A – Wireless** on the Switch.
The client searches for available NXInput servers for three seconds while you
edit the IP. It lists up to eight addresses. No server update is required.

- **L/R** cycles through the results. **X** refreshes the list.
- **Left/Right** selects an IP field. **Up/Down** changes it by one and **ZL/ZR** by ten.
- **A** saves the displayed IP to `sdmc:/config/NXInput/ip.txt` and starts connecting.
  **B** cancels the attempt. The saved address is restored next time even if the
  connection failed or was cancelled.

Search uses the existing `xbox_switch` handshake. Each responding server may
show a connection and be busy for about two seconds. Press **A** to start
sending controller input and request rumble from the selected PC.

If the file is missing or invalid, the editor starts at
`192.168.1.255`. If saving fails, you can still connect.

### Controller rumble

Use the updated Windows server and Switch client together to forward XInput
rumble to the Switch. Once connected, click **Test Rumble** in the server to
send a half-second pulse. Enable controller vibration in the Switch system
settings and in the game. When either side uses an older version, buttons
and sticks still work without rumble.

## Roadmap
 1. ~~Upgrade client to libnx 4.12.0~~ ✅
 2. ~~Modify server to use ViGEmBus~~ ✅
 3. WIP - Native Switch-side Xbox 360 USB (XInput/XUSB) emulation, without the Windows server or ViGEmBus in USB mode. Validate on Windows first; Android and Xbox console compatibility are not confirmed.

### Experimental native USB mode

- Start NXInput through hbmenu (title takeover/full-memory mode is recommended for testing).
- Select **Y - USB XInput (experimental)** on the startup screen, then connect a USB data cable directly to your Windows PC.
- The Switch attempts to enumerate as an Xbox 360-compatible USB controller using the host's built-in XUSB driver. No NXInput server, ViGEmBus or Wi-Fi is required for this mode.
- Check Device Manager and run `joy.cpl` to test buttons, sticks and triggers. ZL/ZR are digital on Switch hardware, so they report 0 or 255. Face buttons follow the existing wireless positional mapping.
- Hold **+ and -** to exit. If the connection drops after enumeration, restart the USB mode.
- This is a hardware-validation prototype: enumeration, input and rumble are not yet verified on a real Switch/PC. USB control requests beyond the standard usb:ds handling and Xbox console authentication are not implemented. The compatibility VID/PID used for testing belongs to Microsoft, not NXInput; review USB identity before distribution.
- Select **A - Wireless (UDP)** to use the original server-based mode, including its rumble support.

## Automated builds

The [Build NXInput workflow](https://github.com/mirkuriit/NXInput/actions) runs on pushes, pull requests and manual dispatch:

- Windows: MSBuild / .NET Framework 4.8, Release configuration. Artifact `NXInput_Server` contains `NXInput_Server.zip` (extract to run the executable with its dependencies).
- Switch: devkitA64 / libnx 4.12.0 using the pinned official devkitPro Docker image (`20260219`). CI verifies the installed libnx version before building. Artifact `NXInput_Client` contains `NXInput_Client.nro`.
- Open a successful Actions run and download both artifacts for wireless mode, or just the NRO for USB testing.

### Publishing a release

In `mirkuriit/NXInput`, pushing a tag starting with `v` publishes a
[GitHub Release](https://github.com/mirkuriit/NXInput/releases) after both builds
succeed. The release includes generated notes, `NXInput_Client.nro` and
`NXInput_Server.zip`. Branch pushes, pull requests and manual runs only build artifacts.

To release the current commit, choose an unused version tag and push it to the fork.

```sh
git tag v1.1.0
git push origin v1.1.0
```

## Technical notes & Troubleshooting
Before saying: 
> This doesn't work!

*This works. It just doesn't work the way you think it would (not yet). For wireless mode, it's required to keep your Switch connected to the same network as your PC, as it will send controller data through UDP packets!*

This application works by using a UDP socket between your Switch and your PC, transmitting your controller's data (defaults to the handheld/1st player's controller), so you could technically bridge a Switch Pro Controller connected to your Switch to your PC.

That could make absolutely no sense, but imagine not having Bluetooth in 2025! This would solve your issues by adding up some cool additional latency! 😂

Jokes apart, it could be really handy having an ergonomic Switch Lite and using it as a controller, in case you don't have one. Sure, Hekate now includes a USB Gamepad function, but that's limited to D-Input and lazy people like me don't want either to use a XInput wrapper and to reboot to Hekate every time.

*So what does lazy people like to do?* Spending a day rewriting an old piece of software, just to use it inside HOS *without* rebooting 🔥!

Discovery sends a UDP broadcast on the local subnet and also contacts the saved IP
directly on port 8192. If your PC does not appear, check
that the server is running, allow UDP 8192 through the Windows firewall on your
private network, and enter the PC's local IPv4 address manually. Some routers
filter broadcasts or isolate Wi-Fi clients from each other.
