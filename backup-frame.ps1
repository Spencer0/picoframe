# Copies the frame's firmware to .\firmware-backup and verifies it by MD5.
# It only READS the frame's storage. User storage (partition 13) is skipped.

$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
$out = Join-Path $PSScriptRoot 'firmware-backup'

& $adb start-server
if ((& $adb get-state) -ne 'device') { Write-Host 'Frame not connected over adb. Stopping.'; exit 1 }

$drive = Get-PSDrive -Name $PSScriptRoot.Substring(0, 1)
if ($drive.Free -lt 3GB) { Write-Host 'Less than 3 GB free on this drive. Stopping.'; exit 1 }

if (Test-Path $out) { Write-Host "$out already exists. Rename it first, so an old backup is not overwritten."; exit 1 }
New-Item -ItemType Directory -Path $out | Out-Null

# Expected sizes in KB come from the frame's own partition table.
$parts = @(
    @('01-uboot', 1, 4096), @('02-misc', 2, 4096), @('03-resource', 3, 16384),
    @('04-kernel', 4, 12288), @('05-boot', 5, 12288), @('06-recovery', 6, 32768),
    @('07-backup', 7, 65536), @('08-cache', 8, 131072), @('09-metadata', 9, 16384),
    @('10-kpanic', 10, 4096), @('11-system', 11, 1048576), @('12-radical_update', 12, 65536)
)
$jobs = @(, @('00-loader-first8MB', 'dd if=/dev/block/mmcblk0 bs=1048576 count=8 2>/dev/null', 8192))
foreach ($p in $parts) { $jobs += , @($p[0], "cat /dev/block/mmcblk0p$($p[1])", $p[2]) }

$bad = @()
foreach ($j in $jobs) {
    $name = $j[0]; $cmd = $j[1]; $want = $j[2] * 1KB
    $file = Join-Path $out "$name.img"
    Write-Host "Copying $name ..."

    # Redirect straight to a file: a PowerShell pipe would corrupt binary data.
    $proc = Start-Process -FilePath $adb -ArgumentList "exec-out `"su 0 $cmd`"" `
        -RedirectStandardOutput $file -NoNewWindow -PassThru
    $proc.WaitForExit()

    $size = (Get-Item $file).Length
    $local = (Get-FileHash $file -Algorithm MD5).Hash.ToLower()
    $reply = (& $adb shell "su 0 $cmd | md5sum") -join ' '
    $remote = if ($reply -match '[0-9a-f]{32}') { $Matches[0] } else { 'none' }

    $ok = ($size -eq $want) -and ($local -eq $remote)
    if (-not $ok) { $bad += $name }
    $line = "$(if ($ok) { 'OK      ' } else { 'MISMATCH' }) $name size=$size expected=$want local=$local frame=$remote"
    Write-Host $line
    Add-Content -Path (Join-Path $out 'verify.txt') -Value $line -Encoding UTF8
}

if ($bad.Count) { Write-Host "Finished. Did not match: $($bad -join ', ')" }
else { Write-Host 'Finished. Every partition matched.' }
