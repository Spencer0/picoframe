# The edit-run loop. Android is paused on the first run and stays paused.
#   loop\fr.ps1 run os                           the home screen (add an app name to open that)
#   loop\fr.ps1 run first-pixels\pixels.c 300    build, swap in, show the log
#   loop\fr.ps1 log                              show the program's log
#   loop\fr.ps1 sim                              the home screen in a window on this PC, no frame needed
#   loop\fr.ps1 stock                            stop our program, start Android
#   loop\fr.ps1 image                            build build\frameos.img from the last 'run os'
#   loop\fr.ps1 check                            everything install does, except writing
#   loop\fr.ps1 install                          WRITE it to the recovery slot, then start it once
#   loop\fr.ps1 keep                             WRITE that same image to the main slot, for every power-on
#   loop\fr.ps1 keep-check                       the same checks as keep, without writing
#   loop\fr.ps1 kernel-check                     build our own kernel and do everything 'kernel' does, except writing
#   loop\fr.ps1 kernel                           WRITE our own kernel to the recovery slot, then start it once
#   loop\fr.ps1 kernel-test 15                   the same, but it comes back to Linux by itself and prints its log
#   loop\fr.ps1 kernel-log                       what our kernel did, once the frame is back in the working OS
#   loop\fr.ps1 logo-check                       draw our power-on picture and check, without writing
#   loop\fr.ps1 logo                             WRITE our power-on picture (add 'turned' if it is upside down)
#   loop\fr.ps1 logo-stock                       WRITE the maker's power-on picture back
#   loop\fr.ps1 frameo                           WRITE Frameo's startup back to both slots, and start it
param([Parameter(Mandatory)][ValidateSet('run', 'log', 'stock', 'sim', 'image', 'check', 'install', 'keep', 'keep-check', 'kernel', 'kernel-check', 'kernel-test', 'kernel-log', 'logo', 'logo-check', 'logo-stock', 'frameo')][string]$Do, [string]$Source,
      [Parameter(ValueFromRemainingArguments)][string[]]$AppArgs)
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
$cc = "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe"
$root = Split-Path $PSScriptRoot
$d = '/data/local/tmp/fr'

if ($Do -eq 'sim') {
    $clang = (Get-Command clang -ErrorAction SilentlyContinue).Source
    if (-not $clang) { $clang = 'S:\LLVM\bin\clang.exe' }
    $sim = "$root\build\sim"
    New-Item -ItemType Directory -Force $sim | Out-Null
    $exe = "$sim\sim.exe" # close a running simulator first: it locks this file
    $src = @(Get-ChildItem "$root\os\core\*.c", "$root\os\core\*.S", "$root\os\plat\win.c" | ForEach-Object FullName)
    & $clang -O2 -g -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS "-I$root\os\core" -o $exe @src -luser32 -lgdi32 -lws2_32 -lpsapi `
        -Xlinker /subsystem:windows -Xlinker /entry:mainCRTStartup
    if ($LASTEXITCODE) { 'Build failed. If a simulator is open, close it first.'; exit 1 }
    Start-Process $exe -ArgumentList "`"$sim`" $Source"
    'The simulator is open. Press F in it to turn the frame over.'
    exit 0
}

if ($Do -in 'image', 'check', 'install') {
    & (Join-Path (Split-Path $cc) 'llvm-strip.exe') -o "$root\build\app-os.stripped" "$root\build\app-os"
    if ($LASTEXITCODE) { 'Build the program first: loop\fr.ps1 run os'; exit 1 }
    & $cc --target=armv7a-linux-androideabi23 -static -O2 -s -Wall -Wextra -fno-emulated-tls -o "$root\build\su" "$root\os\boot\su.c"
    if ($LASTEXITCODE) { exit 1 }
    python -I "$root\tools-src\mkboot.py"
    if ($LASTEXITCODE -or $Do -eq 'image') { exit $LASTEXITCODE }
}

if ($Do -in 'kernel', 'kernel-check', 'kernel-test') {
    python -I "$root\tools-src\mkkernel.py"
    if ($LASTEXITCODE) { exit 1 }
}

if ($Do -like 'logo*') {
    $say = python -I "$root\tools-src\mklogo.py" $Source
    $say
    if ($LASTEXITCODE -or "$say" -notmatch 'head (\w{32}) stock (\w{32}) ours (\w{32})') { exit 1 }
    $head, $old, $new = $Matches[1..3]
}

function Wait-Linux { # 1 once the frame is back in the working OS
    $t = Get-Date
    do { Start-Sleep 1; $up = @(& $adb devices | Select-Object -Skip 1) -match '^(?!picoframe|emulator-)\S+\s+(device|recovery)' } until ($up -or ((Get-Date) - $t).TotalSeconds -gt 120)
    if (-not $up) { 'The frame did not come back.'; exit 1 }
    'Back in Linux after {0:N0}s.' -f ((Get-Date) - $t).TotalSeconds
}
if (@(& $adb devices) -match '^picoframe\s+device') { # our kernel is running: everything below needs Linux
    & $adb -s picoframe shell linux
    Wait-Linux
}
# Always the frame, also while an emulator runs.
$env:ANDROID_SERIAL = @(& $adb devices | Select-Object -Skip 1) -match '^(?!picoframe|emulator-)\S+\s+(device|recovery)' -replace '\s.*' | Select-Object -First 1
if ("$(& $adb get-state)".Trim() -notin 'device', 'recovery') { 'Frame is not connected.'; exit 1 }
function Show-KernelLog {
    # Our kernel leaves it in its storage area when it restarts: see os/kernel/store.c.
    & $adb shell "mkdir -p $d; su 0 dd if=/dev/block/platform/1021c000.rksdmmc/by-name/radical_update of=$d/klog.bin bs=512 skip=2048 count=257; su 0 chmod 644 $d/klog.bin" | Out-Null
    & $adb pull "$d/klog.bin" "$root\build\kernel-last.bin" | Out-Null
    $b = [IO.File]::ReadAllBytes("$root\build\kernel-last.bin")
    if ([Text.Encoding]::ASCII.GetString($b, 0, 8) -ne 'FROSLOG!') { 'Our kernel has not left a log yet.'; exit 1 }
    $text = [Text.Encoding]::ASCII.GetString($b, 512, [BitConverter]::ToInt32($b, 8))
    [IO.File]::WriteAllText("$root\build\kernel-last.log", $text)
    $text
}
if ($Do -eq 'kernel-log') { Show-KernelLog; exit 0 }
if ($Do -eq 'log') { & $adb shell "cat $d/app.log"; exit 0 }
& $adb shell "mkdir -p $d"
& $adb push "$PSScriptRoot\start.sh" "$PSScriptRoot\stock.sh" "$d/" | Out-Null
if ($Do -like 'logo*') {
    $img, $want = if ($Do -eq 'logo-stock') { 'logo-stock.img', $old } else { 'logo.img', $new }
    & $adb push "$root\build\$img" "$d/logo.part" | Out-Null
    & $adb push "$PSScriptRoot\logo.sh" "$d/" | Out-Null
    $mode = if ($Do -eq 'logo-check') { 'check' } else { 'write' }
    $say = & $adb shell "su 0 sh $d/logo.sh $mode $head $want"
    $say
    if ("$say" -notmatch 'LOGO OK') { exit 1 }
    exit 0
}
if ($Do -in 'check', 'install', 'keep-check', 'keep', 'kernel', 'kernel-check', 'kernel-test', 'frameo') {
    # Checks or writes one slot. Returns only if it went well.
    function Set-Slot($slot, $mode, $img) {
        $md5 = (Get-FileHash -Algorithm MD5 $img).Hash.ToLower()
        & $adb push $img "$d/slot.img" | Out-Null
        & $adb push "$PSScriptRoot\slot.sh" "$d/" | Out-Null
        $say = & $adb shell "su 0 sh $d/slot.sh $slot $mode $md5"
        $say | Out-Host
        if ("$say" -notmatch 'SLOT OK') { 'Stopped. The frame was not restarted.' | Out-Host; exit 1 }
    }
    $ours = "$root\build\frameos.img"
    switch ($Do) {
        'check' { Set-Slot recovery check $ours }
        'install' { Set-Slot recovery write $ours; 'Restarting into our OS.'; & $adb reboot recovery }
        'kernel-check' { Set-Slot recovery check "$root\build\kernel.img" }
        'kernel' {
            Set-Slot recovery write "$root\build\kernel.img"
            'Starting our kernel. To leave it: adb shell linux, or hold the screen for 4 seconds, twice.'
            'The spare copy of the working OS is gone until the next: loop\fr.ps1 install'
            & $adb reboot recovery
        }
        'kernel-test' {
            Set-Slot recovery write "$root\build\kernel.img"
            # The first sector of the log's place, with how long to stay. Our kernel clears it.
            $b = New-Object byte[] 512
            [Text.Encoding]::ASCII.GetBytes('FROSLOG!').CopyTo($b, 0)
            $b[12] = if ($Source) { [byte]$Source } else { 15 }
            [IO.File]::WriteAllBytes("$root\build\test-run.bin", $b)
            & $adb push "$root\build\test-run.bin" "$d/test-run.bin" | Out-Null
            & $adb shell "su 0 dd if=$d/test-run.bin of=/dev/block/platform/1021c000.rksdmmc/by-name/radical_update bs=512 seek=2048; sync" | Out-Null
            & $adb reboot recovery
            Wait-Linux
            Show-KernelLog
        }
        'keep-check' { Set-Slot boot check $ours }
        'keep' { Set-Slot boot write $ours; 'It will start at every power-on now.' }
        'frameo' {
            Set-Slot boot write "$root\firmware-backup\05-boot.img"
            Set-Slot recovery write "$root\firmware-backup\06-recovery.img"
            'Restarting into Frameo.'; & $adb reboot
        }
    }
    exit 0
}
if ($Do -eq 'stock' -and "$(& $adb shell 'getprop ro.frameos')".Trim() -eq '1') { 'Our OS is running, without Android. To go back to Frameo: loop\fr.ps1 frameo'; exit 1 }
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
