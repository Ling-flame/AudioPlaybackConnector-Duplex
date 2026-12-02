# Run from an x64 Visual Studio Developer PowerShell with the Windows 10/11 SDK.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$out = Join-Path $root 'build'
$wil = Join-Path $out 'wil-1.0.240803.1'
New-Item -ItemType Directory -Force $out | Out-Null
if (!(Test-Path "$wil/include/wil/common.h")) {
    $url = 'https://api.nuget.org/v3-flatcontainer/microsoft.windows.implementationlibrary/1.0.240803.1/microsoft.windows.implementationlibrary.1.0.240803.1.nupkg'
    $package = Join-Path $out 'wil.zip'
    Invoke-WebRequest $url -OutFile $package
    if ((Get-FileHash $package).Hash -ne 'FBC8F63269C99BC551E41E48D258B9F011BBF4A5C3FA3F706307D5EBCF70B087') { throw 'WIL checksum mismatch' }
    Expand-Archive -LiteralPath $package -DestinationPath $wil -Force
}
$cable = Join-Path $out 'VBCABLE_Driver_Pack46.zip'
if (!(Test-Path -LiteralPath $cable)) {
    Invoke-WebRequest 'https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip' -OutFile $cable
}
if ((Get-FileHash -LiteralPath $cable).Hash -ne 'BC44E8974191A5A2427D6C979E2DAB08DBB09925F3F435DFA2F0BA3E45B6EB90') { throw 'VB-CABLE checksum mismatch' }
$opusVersion = '1.6.1'
$archive = Join-Path $out "opus-$opusVersion.tar.gz"
$opus = Join-Path $out "opus-$opusVersion"
if (!(Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest "https://downloads.xiph.org/releases/opus/opus-$opusVersion.tar.gz" -OutFile $archive
}
if ((Get-FileHash $archive).Hash -ne '6FFCB593207BE92584DF15B32466ED64BBEC99109F007C82205F0194572411A1') { throw 'Opus checksum mismatch' }
if (!(Test-Path "$opus/CMakeLists.txt")) {
    tar -xf $archive -C $out
    if ($LASTEXITCODE) { throw 'Opus extraction failed' }
}
$opusBuild = Join-Path $out "libopus-$opusVersion"
cmake -S $opus -B $opusBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DOPUS_STATIC_RUNTIME=ON
if ($LASTEXITCODE) { throw 'Opus configuration failed' }
cmake --build $opusBuild --target opus
if ($LASTEXITCODE) { throw 'Opus build failed' }
Push-Location $out
try {
    foreach ($lang in 'zh_CN','zh_TW') {
        python "$root/translate/po2ymo.py" "$root/translate/source/$lang.po" "$lang.ymo"
        if ($LASTEXITCODE) { throw 'Translation build failed' }
    }
    @(
        '#include <windows.h>'
        'LANGUAGE LANG_NEUTRAL, SUBLANG_NEUTRAL'
        '401 RCDATA "VBCABLE_Driver_Pack46.zip"'
        'LANGUAGE LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED'
        '1 YMO "zh_CN.ymo"'
        'LANGUAGE LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL'
        '1 YMO "zh_TW.ymo"'
    ) | Set-Content lang.rc -Encoding ascii
    rc.exe /nologo /fo lang.res lang.rc
    if ($LASTEXITCODE) { throw 'Language resource build failed' }
    rc.exe /nologo /I $root /fo app.res "$root/AudioPlaybackConnector.rc"
    if ($LASTEXITCODE) { throw 'Application resource build failed' }
    $sources = 'AudioPlaybackConnector.cpp','ReversePlayback.cpp','capture/WindowsAudioStreamPlatform.cpp','capture/AudioStreamRecoveryPolicy.cpp' |
        ForEach-Object { Join-Path $root $_ }
    cl.exe /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /bigobj /DUNICODE /D_UNICODE /DNDEBUG /DAPC_WITH_OPUS "/I$opus/include" "/I$wil/include" /FeBlueDuplex.exe @sources "$opusBuild/opus.lib" app.res lang.res /link /NODEFAULTLIB:oldnames.lib /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTINPUT:$root/AudioPlaybackConnector.manifest" uuid.lib kernel32.lib windowsapp.lib user32.lib shell32.lib comctl32.lib shlwapi.lib d2d1.lib d3d11.lib dxgi.lib gdi32.lib ole32.lib advapi32.lib
    if ($LASTEXITCODE) { throw 'Windows build failed' }
} finally { Pop-Location }
