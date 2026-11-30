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
Push-Location $out
try {
    foreach ($lang in 'zh_CN','zh_TW') {
        python "$root/translate/po2ymo.py" "$root/translate/source/$lang.po" "$lang.ymo"
        if ($LASTEXITCODE) { throw 'Translation build failed' }
    }
    @(
        '#include <windows.h>'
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
    cl.exe /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /bigobj /DUNICODE /D_UNICODE /DNDEBUG "/I$wil/include" /FeAudioPlaybackConnector64.exe @sources app.res lang.res /link /NODEFAULTLIB:oldnames.lib /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTINPUT:$root/AudioPlaybackConnector.manifest" uuid.lib kernel32.lib windowsapp.lib user32.lib shell32.lib comctl32.lib shlwapi.lib d2d1.lib d3d11.lib dxgi.lib gdi32.lib ole32.lib advapi32.lib
    if ($LASTEXITCODE) { throw 'Windows build failed' }
} finally { Pop-Location }
