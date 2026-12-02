<img src="AudioPlaybackConnector.svg" width="68" height="68" alt="BlueDuplex">

# BlueDuplex

Play your phone on your Windows PC, or listen to your PC on an Android phone over Bluetooth. The Windows tray app and the Android receiver are both included in this repository. Reverse playback uses a paired Bluetooth Classic RFCOMM connection. It works offline and needs no microphone permission, virtual sound card or root access.

[简体中文](README.zh_CN.md) · [Download a release](https://github.com/Ling-flame/BlueDuplex/releases)

## PC → Android

1. Pair the PC and phone in Bluetooth settings. Install **BlueDuplex.apk** on Android 8 or newer and run **BlueDuplex.exe** on Windows 10 version 2004 or newer (x64).
2. On the phone, open **BlueDuplex**, grant Nearby Devices access if prompted, select the paired computer and tap **Listen**.
3. Left-click the Windows tray icon, choose **Connect Android**, then **Send** next to your phone. Play audio on the computer. The mobile receiver accepts only the computer you selected.
4. Use **Stop** in the Connect Android panel or **Stop** on the phone to end playback. If the Bluetooth link drops, leave the phone listening and select **Connect Android → Send** again.

Click outside the tray panel to dismiss it while playback continues.

The send panel defaults to **Prefer phone only**. On connection, BlueDuplex tries Steam Streaming Speakers, then [VB-CABLE](https://vb-audio.com/Cable/) (CABLE Input). Either virtual playback device can carry Windows media exclusively to the phone. Choose a physical output to listen on the PC or choose the same virtual device to resume on the phone, all within the same Bluetooth session. Stopping or disconnecting restores the previous output if the virtual device is still selected. Apps with their own output overrides must be set to Default to follow the Windows selection.

On PCs without a supported virtual output, choose **Install bundled VB-CABLE** before sending. The Windows release embeds the complete vendor package and can launch setup offline. Approve the administrator prompt, finish installation and restart Windows as directed. VB-CABLE by VB-Audio is donationware. Contributions are welcome at the [official site](https://www.vb-cable.com/).

If the virtual device is unavailable, or you choose **Mirror PC** before sending, both devices play the current default output. The stream follows Windows output changes automatically. If you previously used the same phone as a Bluetooth source for the PC, disconnect that playback direction in the tray and select a local media output on the phone before reversing direction.

When Android routes audio to Bluetooth headphones, BlueDuplex uses 48 kHz stereo Opus at 48 kbit/s. Congestion first reduces this to 40 kbit/s and can then trigger mono protection. The receiver displays the active codec and bitrate. Upgrade both ends to enable Opus.

### Background reception

The Android receiver shows a one-time task-lock guide when you first start listening. Open Recents, long-press the BlueDuplex card or open its menu, then tap the padlock if available. Tap **Done** to dismiss the guide or **Background settings** to read it again. If screen-off playback frequently disconnects, use **Request exemption** to open the system battery optimization prompt. You can skip it and keep listening. Some phones also offer unrestricted battery use under **App info** and a recent-apps lock to protect against Clear all.

If Android reclaims the process, the current audio stream closes. When Android restarts the foreground service, the receiver listens for the same PC. Select **Connect Android → Send** again on the PC. After explicitly stopping the receiver or force-stopping the app, tap **Listen** on the phone to start a new session.

## Phone → PC

Pair the source, left-click the tray icon and select it. This direction uses Windows' native A2DP sink and works without the Android receiver. It includes connection retry and targeted recovery for a silent phone capture session.

## Build

* **Windows x64** — Install Visual Studio 2022 or newer with the C++ desktop workload, Windows SDK 10.0.22621 or newer, CMake, Ninja, and Python 3. Use an **x64 Developer PowerShell** and run `.\build-windows.ps1`. The executable is written to `build/BlueDuplex.exe`. The script downloads and verifies pinned WIL headers and libopus 1.6.1 at build time. The encoder is statically linked into the executable.
* **Android** — Set `JAVA_HOME` to a JDK 17 installation and `ANDROID_HOME` to an Android SDK containing `platforms;android-35` and `build-tools;35.0.0`. Run `python android/build.py`. Sign `android/build/BlueDuplex-unsigned.apk` with Android SDK `apksigner sign --ks YOUR_KEYSTORE --out BlueDuplex.apk android/build/BlueDuplex-unsigned.apk` and check it with `apksigner verify --verbose BlueDuplex.apk`. Subsequent releases of the same Android app must use the same signing identity.

## Audio transport

Windows captures the selected render endpoint with event-driven WASAPI loopback. The Android receiver advertises the authenticated RFCOMM service `f02058d3-c548-47d4-8bff-c66935eaa723`. Upgrade both apps to use the live transport. The phone shows the negotiated mode, actual AudioTrack buffer size and playback underruns. The buffer readout is only the Android output buffer, not an end-to-end delay estimate.

The Preview 3/4 receiver sends the four ASCII bytes `APC2` on connection. A compatible sender replies `APC2` and sends independently decodable 10 ms blocks of 24 kHz stereo IMA ADPCM. Each 245-byte block starts with a little-endian signed 16-bit sample and an unsigned step index for the left channel, then the same fields for the right channel. The remaining 239 bytes carry left (high nibble) and right (low nibble) samples. Audio payload is 196 kbit/s. After every two blocks accepted by the receiver, the receiver returns one byte with value 2. The sender allows at most ten unacknowledged blocks and queues up to three blocks locally, discarding old unsent blocks when congested. Partial writes retain block alignment. Android receiver 1.2 acknowledges blocks on the Bluetooth reader thread, independently of the output writer. It requests a 30 ms AudioTrack buffer and primes a separate bounded queue with 60 ms of audio. Following underruns the prefill target can grow to 120 ms. The queue holds at most 160 ms and drops its oldest block on overflow. The receiver shows recent underrun increases, received blocks per second (100/s for continuous audio), peak interarrival gap and cumulative queue drops.

Preview 5 and Android receiver 1.3 negotiate `APC3`. Stereo uses the APC2 block format. While playing, Android watches the actual AudioTrack output route. It sends control byte 0x81 for Bluetooth output or 0x80 when returning to local or wired output. Both modes share a single connection and output track. Each headphone block represents 40 ms of 12 kHz mono IMA ADPCM in 245 bytes (49 kbit/s). Bytes 0–1 are the first signed little-endian sample, byte 2 is 0xff, byte 3 is the step index and byte 4 is reserved. The remaining samples use high nibble first, with the last low nibble unused. The receiver acknowledges every headphone packet; the sender allows six outstanding and queues up to two unsent headphone packets. Android expands each packet into four 10 ms stereo playback blocks. The audio meter counts those 10 ms units for both formats. Selecting a Bluetooth headset in Android therefore trades stereo separation and high frequencies for lower Bluetooth load.

Preview 6 adds an optional music mode to APC3. A sender advertises it with byte 4 set to 1 in a mono headphone packet. Only a receiver with its platform MP3 decoder ready requests it (control byte 0x82). Music packets carry a 16-bit little-endian sequence, marker 0xfe at byte 2, and two 144-byte MPEG-2 Layer III frames at 24 kHz stereo, 48 kbit/s. That is 291 bytes per 48 ms, about 48.5 kbit/s including app framing. The receiver acknowledges each packet and decodes off the Bluetooth reader thread. Queue pressure that would break the MP3 bit reservoir, codec failures, or recurring playback underruns switch the session back to independent mono blocks. Both sides remain compatible with Preview 5. A working Windows system MP3 encoder and Android MP3 decoder enable this mode without additional software.

Preview 7 peers negotiate adaptive stereo using bit 0 in the unused low nibble of the last mono byte. Commands 0x83 and 0x84 request adaptive stereo and its 40 kbit/s tier. The latter uses marker 0xfd and two 120-byte MP3 frames (243 bytes per 48 ms including the header). A fresh encoder starts a new sequence on tier changes. Receivers accept both packet sizes and retain the 48 or 40 kbit/s stereo mode across short stalls. The music playback queue holds 400 ms and primes with 200–260 ms. After sender congestion forces mono, the sender can reoffer 40 kbit/s once after 30 seconds of sustained near-real-time mono delivery. Permanent codec failures and handset-side protection do not trigger this retry. Previous receivers keep their original wire format.

Older phone receivers continue to negotiate APC2 or APC1 with the new Windows sender. A pre-APC3 sender responds to the new receiver's APC3 request with APC1 (32 kHz stereo G.711 μ-law, 512 kbit/s). Bluetooth retransmission and handset audio routing also contribute to latency.

Preview 8 advertises Opus in bit 3 of the same capability nibble. Controls 0x85 and 0x86 request stereo Opus at 48 or 40 kbit/s. Each packet contains a 16-bit little-endian sequence, marker 0xfc or 0xfb, then one 40 ms constant-size Opus frame (240 or 200 bytes). The sender captures at 48 kHz and the receiver uses the system Opus decoder with a 48 kHz stereo output track. Each packet receives one credit. Six outstanding packets give the same 240 ms window as five MP3 packets. Earlier peers still negotiate the legacy formats.

## License and credits

Forked from [ysc3839/AudioPlaybackConnector](https://github.com/ysc3839/AudioPlaybackConnector). The capture recovery implementation in `capture/` is adapted from [AudioPlaybackConnector2](https://github.com/N0ahTM/AudioPlaybackConnector2). See [LICENSE](LICENSE), [capture/LICENSE](capture/LICENSE) and [third-party notices](THIRD-PARTY-NOTICES.txt).
