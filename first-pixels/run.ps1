# Pushes build\pixels to the frame, runs it, and saves the log and a screenshot.
# Waits for the frame first, so it can be started before a power cycle.
param([int]$Seconds = 45, [int]$WaitMinutes = 20)
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
$root = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
$d = '/data/local/tmp/fr'

$end = (Get-Date).AddMinutes($WaitMinutes)
do {
    $up = "$(& $adb shell getprop sys.boot_completed 2>$null)".Trim()
    if ($up -ne '1') { Start-Sleep 3 }
} until ($up -eq '1' -or (Get-Date) -gt $end)
if ($up -ne '1') { 'Frame did not come back in time.'; exit 1 }
"Frame is up $(Get-Date)"
Start-Sleep 15   # let the stock app settle

& $adb shell "mkdir -p $d"
& $adb push "$build\pixels" "$d/pixels"
& $adb push "$PSScriptRoot\run.sh" "$d/run.sh"
& $adb shell "chmod 755 $d/pixels"

$job = Start-Process $adb -ArgumentList "shell `"su 0 sh $d/run.sh $Seconds`"" -NoNewWindow -PassThru
$t = Get-Date; $shot = $false; $lost = 0
while (-not $job.HasExited -and ((Get-Date) - $t).TotalSeconds -lt $Seconds + 60) {
    $s = ((Get-Date) - $t).TotalSeconds
    if ("$(& $adb get-state 2>$null)".Trim() -ne 'device') { $lost++; 'adb lost at {0:N0}s' -f $s }
    elseif (-not $shot -and $s -gt 20) {
        $shot = $true
        # cmd does the redirect because PowerShell 5.1 would corrupt binary output.
        cmd /c "`"$adb`" exec-out su 0 dd if=/dev/graphics/fb0 bs=4096000 count=3 2^>/dev/null > `"$build\fb.raw`""
        "screenshot bytes: $((Get-Item "$build\fb.raw").Length)"
    }
    Start-Sleep 2
}
"adb drop-outs while Android was paused: $lost"
'--- log from the frame'
& $adb shell "cat $d/log"
'--- Android services now'
& $adb shell "getprop init.svc.zygote; getprop init.svc.surfaceflinger"
exit 0
