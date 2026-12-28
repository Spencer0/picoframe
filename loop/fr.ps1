# The edit-run loop. Android is paused on the first run and stays paused.
#   loop\fr.ps1 run os                           the home screen (add clock or 2048 to open that)
#   loop\fr.ps1 run first-pixels\pixels.c 300    build, swap in, show the log
#   loop\fr.ps1 log                              show the program's log
#   loop\fr.ps1 stock                            stop our program, start Android
param([Parameter(Mandatory)][ValidateSet('run', 'log', 'stock')][string]$Do, [string]$Source,
      [Parameter(ValueFromRemainingArguments)][string[]]$AppArgs)
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
$cc = "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe"
$root = Split-Path $PSScriptRoot
$d = '/data/local/tmp/fr'

if ("$(& $adb get-state)".Trim() -ne 'device') { 'Frame is not connected.'; exit 1 }
if ($Do -eq 'log') { & $adb shell "cat $d/app.log"; exit 0 }

& $adb shell "mkdir -p $d"
& $adb push "$PSScriptRoot\start.sh" "$PSScriptRoot\stock.sh" "$d/" | Out-Null
if ($Do -eq 'stock') { & $adb shell "su 0 sh $d/stock.sh"; 'Android is starting.'; exit 0 }

$t = Get-Date
$out = Join-Path $root "build\app-$([IO.Path]::GetFileNameWithoutExtension($Source))"
New-Item -ItemType Directory -Force (Join-Path $root 'build') | Out-Null
$files = @($Source); $inc = @()
if (Test-Path $Source -PathType Container) {
    $files = @(Get-ChildItem "$Source\core\*.c", "$Source\core\*.S", "$Source\plat\linux.c" | ForEach-Object FullName)
    $inc = @("-I$Source\core")
}
& $cc --target=armv7a-linux-androideabi23 -static -O3 -mcpu=cortex-a7 -g -Wall -Wextra -funwind-tables -fno-emulated-tls `
    -mfpu=neon-vfpv4 -o $out @inc @files
if ($LASTEXITCODE) { 'Build failed; the frame still runs the old program.'; exit 1 }
$built = Get-Date
& $adb push $out "$d/app.new" | Out-Null
if ($LASTEXITCODE) { 'Push failed.'; exit 1 }
$old = "$(& $adb shell "cat $d/pid 2>/dev/null")".Trim()
Start-Process $adb -ArgumentList "shell `"su 0 sh $d/start.sh $AppArgs`"" -WindowStyle Hidden
do {
    Start-Sleep -Milliseconds 100
    $new = "$(& $adb shell "cat $d/pid 2>/dev/null")".Trim()
    $s = ((Get-Date) - $t).TotalSeconds
} until (($new -match '^\d+$' -and $new -ne $old) -or $s -gt 20)
if ($s -gt 20) { 'The program did not start.'; & $adb shell "cat $d/loop.log"; exit 1 }
'Running after {0:N1}s (build {1:N1}s).' -f $s, ($built - $t).TotalSeconds
Start-Sleep 1
& $adb shell "cat $d/loop.log $d/app.log"
exit 0
