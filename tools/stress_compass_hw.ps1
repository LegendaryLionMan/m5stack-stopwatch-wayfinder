param(
    [string]$Port = "COM3",
    [int]$Rotations = 150,
    [int]$ModeCycles = 20
)

$ErrorActionPreference = "Stop"

$sp = [System.IO.Ports.SerialPort]::new($Port, 115200)
$sp.ReadTimeout = 200
$sp.WriteTimeout = 1000
$sp.NewLine = "`n"
$sp.DtrEnable = $true
$sp.RtsEnable = $false
$sp.Open()
Start-Sleep -Milliseconds 600
$null = $sp.ReadExisting()

$script:rxBuf = ""

function Send-Cmd([string]$Json, [string]$ExpectCmd) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $bytes = [System.Text.Encoding]::ASCII.GetBytes($Json + "`n")
    $sp.Write($bytes, 0, $bytes.Length)
    $deadline = (Get-Date).AddMilliseconds(4000)
    while ((Get-Date) -lt $deadline) {
        $chunk = $sp.ReadExisting()
        if ($chunk) {
            $script:rxBuf += $chunk
        }
        while ($true) {
            $nl = $script:rxBuf.IndexOf("`n")
            if ($nl -lt 0) { break }
            $line = $script:rxBuf.Substring(0, $nl).Trim()
            $script:rxBuf = $script:rxBuf.Substring($nl + 1)
            if ($line.StartsWith("@JSON:")) {
                $obj = $line.Substring(6) | ConvertFrom-Json
                if (-not $ExpectCmd -or $obj.cmd -eq $ExpectCmd) {
                    $sw.Stop()
                    return [PSCustomObject]@{ Obj = $obj; Ms = $sw.Elapsed.TotalMilliseconds }
                }
            }
        }
        Start-Sleep -Milliseconds 5
    }
    $sw.Stop()
    throw "TIMEOUT waiting for $ExpectCmd after $([int]$sw.Elapsed.TotalMilliseconds) ms (rxBuf='$script:rxBuf')"
}

try {
    Write-Host "=== Baseline status ==="
    $base = Send-Cmd '{"cmd":"get_status"}' "get_status"
    Write-Host ("Baseline: mode={0} dram={1}K psram={2}K hdg={3} lean={4} ble={5} rtt={6:N1}ms" -f `
        $base.Obj.mode, $base.Obj.dram_kb, $base.Obj.psram_kb, $base.Obj.heading_deg, `
        $base.Obj.lean_deg, $base.Obj.ble_connected, $base.Ms)

    Write-Host "=== Phase 1: $Rotations rapid 360-deg compass rotations ==="
    $null = Send-Cmd '{"cmd":"stress_compass","enter":true,"reset_perf":true,"hdg":0}' "stress_compass"
    $maxRtt = 0.0
    $maxPingMs = 0.0
    $sumCompassUs = 0.0
    $samples = 0
    $lockups = 0

    for ($i = 1; $i -le $Rotations; $i++) {
        $hdg = ($i * 6.0) % 720.0
        $r = Send-Cmd ("{""cmd"":""stress_compass"",""hdg"":$hdg}") "stress_compass"
        if ($r.Ms -gt $maxRtt) { $maxRtt = $r.Ms }
        if ($r.Obj.compass_us -gt 0) {
            $sumCompassUs += $r.Obj.compass_us
            $samples++
        }
        if ($i % 15 -eq 0) {
            $pg = Send-Cmd '{"cmd":"ping"}' "ping"
            if ($pg.Ms -gt $maxPingMs) { $maxPingMs = $pg.Ms }
            if ($pg.Ms -gt 250) { $lockups++ }
            Write-Host ("  step {0,3}/{1}: hdg={2,5:N1} compass_us={3,6} max_compass_us={4,6} max_loop_ms={5,3} frames={6,3} rtt={7,5:N1}ms ping={8,5:N1}ms" -f `
                $i, $Rotations, $hdg, $r.Obj.compass_us, $r.Obj.max_compass_us, $r.Obj.max_loop_ms, $r.Obj.frames, $r.Ms, $pg.Ms)
        }
        Start-Sleep -Milliseconds 30
    }

    Write-Host "=== Phase 2: $ModeCycles rapid mode-switch cycles while rotating ==="
    $maxModeMs = 0.0
    for ($c = 1; $c -le $ModeCycles; $c++) {
        for ($m = 0; $m -lt 4; $m++) {
            $cm = Send-Cmd '{"cmd":"nav_action","action":"cycle_mode"}' "nav_action"
            if ($cm.Ms -gt $maxModeMs) { $maxModeMs = $cm.Ms }
            if ($cm.Ms -gt 350) { $lockups++ }
        }
        $hdg = ($c * 37.0) % 360.0
        $null = Send-Cmd ("{""cmd"":""stress_compass"",""hdg"":$hdg}") "stress_compass"
    }
    Write-Host ("  completed {0} mode switches ({1} cycles), max_mode_rtt={2:N1}ms" -f ($ModeCycles * 4), $ModeCycles, $maxModeMs)

    Write-Host "=== Phase 3: Final status & stability check ==="
    $null = Send-Cmd '{"cmd":"stress_compass","exit_stress":true}' "stress_compass"
    Start-Sleep -Milliseconds 300
    $final = Send-Cmd '{"cmd":"get_status"}' "get_status"
    $avgUs = if ($samples -gt 0) { [int]($sumCompassUs / $samples) } else { 0 }
    Write-Host ("SUMMARY: frames={0} avg_compass_us={1} max_compass_us={2} max_loop_ms={3} max_rtt_ms={4:N1} max_ping_ms={5:N1} max_mode_ms={6:N1} dram={7}K->{8}K psram={9}K->{10}K lean={11} peaks=L{12}/R{13} lockups={14}" -f `
        $final.Obj.compass_frames, $avgUs, $final.Obj.max_compass_us, $final.Obj.max_loop_ms, `
        $maxRtt, $maxPingMs, $maxModeMs, $base.Obj.dram_kb, $final.Obj.dram_kb, `
        $base.Obj.psram_kb, $final.Obj.psram_kb, $final.Obj.lean_deg, `
        $final.Obj.peak_left, $final.Obj.peak_right, $lockups)
} finally {
    $sp.Close()
}
