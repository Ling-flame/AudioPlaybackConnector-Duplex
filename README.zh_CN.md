# AudioPlaybackConnector Duplex

通过蓝牙在电脑上听手机，或在安卓手机上听电脑。项目包含 Windows 托盘程序和安卓接收端，反向播放使用蓝牙经典协议 RFCOMM，两台设备可以离线使用。

[下载发布版](https://github.com/Ling-flame/AudioPlaybackConnector-Duplex/releases) · [构建方法与传输协议](README.md#build)

## 电脑声音传到手机

1. 在系统蓝牙设置中配对。电脑运行 **AudioPlaybackConnector64.exe**，手机安装并打开 **APC-Receiver.apk**。支持 Windows 10 2004 及以上的 x64 电脑和 Android 8 及以上的手机。
2. 手机允许“附近设备”，选中已配对的电脑，点 **开始接收**。
3. 右键电脑托盘图标，点 **将电脑声音发送到安卓手机**，选择手机，然后在电脑上播放音乐。手机只接收所选电脑的连接。
4. 结束时点击托盘的 **停止向手机发送声音** 或手机的 **停止**。手机等待期间如遇蓝牙中断，可在电脑端重新发起发送。

程序转发开始发送时的 Windows 默认多媒体输出，电脑本地继续正常播放。更换电脑输出设备后，请停止再发送。如果此前手机正在向这台电脑播放，请先在托盘中断开原方向，并将手机的媒体输出切回手机或接在手机上的耳机。

Windows Preview 5 配合 Android 接收端 1.3 会根据**当前媒体输出**自动切换。手机扬声器和有线耳机用 **APC3 · 立体声 196 kb/s**。切到蓝牙耳机或蓝牙音箱时会显示 **APC3 · 耳机 49 kb/s**，电脑端改发 12 kHz 单声道，每秒 25 包，给手机到耳机的第二段蓝牙连接留出带宽。切回扬声器后自动恢复立体声，无需断开电脑。耳机仅保持配对或连接时，以实际播放路由为准。

界面的 `audio` 按每 10 毫秒音频折算，连续播放时两种模式都应接近 100/100。`max gap` 是接收间隔峰值，`underruns` 是 Android 播放欠载次数，括号内为本统计周期增量，`dropped` 是手机接收队列累计丢弃的 10 毫秒音频块数。

## 手机声音传到电脑

左键点击托盘图标，选择已配对的手机。此方向使用 Windows 的 A2DP 接收功能，手机无需安装接收端。项目保留了断线重试和针对重连无声的音频会话恢复。

## 从源码构建

- **Windows**：安装 Visual Studio C++ 桌面工作负载、Windows SDK 10.0.22621 或更高版本及 Python 3。在 x64 Developer PowerShell 中执行 `.\build-windows.ps1`，产物在 `build/AudioPlaybackConnector64.exe`。
- **Android**：设置 JDK 17 的 `JAVA_HOME` 和 Android SDK 的 `ANDROID_HOME`，安装 API 35 与 Build Tools 35.0.0，运行 `python android/build.py`。结果为未签名 APK，使用自有密钥签名后安装。签名命令见英文构建说明。

原始托盘程序和音频会话恢复代码的作者与许可证见 [英文说明](README.md#license-and-credits)。
