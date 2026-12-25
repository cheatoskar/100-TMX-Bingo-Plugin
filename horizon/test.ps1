# Runs the tests of a finished build: the rules, then the DLL in a fake host for all five games at once (fake TMX, fake website).
#   powershell -NoProfile -ExecutionPolicy Bypass -File horizon\test.ps1 [-Build <folder>]
param([string]$Build = $env:TMX100_BUILD)
if (-not $Build) { $Build = Join-Path $PSScriptRoot 'build' }
Set-Location $Build
$bad = 0
$runs = @(@{ n = 'rules'; exe = 'tmx100_test.exe'; a = $null }) + @('eswc', 'sunrise', 'original', 'tmnf', 'tmuf' | ForEach-Object { @{ n = $_; exe = 'tmx100_fakehost.exe'; a = $_ } })
foreach ($r in $runs) {
    $o = @{ FilePath = (Join-Path $Build $r.exe); PassThru = $true; WindowStyle = 'Hidden'; WorkingDirectory = $Build; RedirectStandardOutput = (Join-Path $Build "test-$($r.n).log") }
    if ($r.a) { $o.ArgumentList = $r.a }
    $r.p = Start-Process @o; $null = $r.p.Handle
}
foreach ($r in $runs) {
    if (-not $r.p.WaitForExit(90000)) { Stop-Process -Id $r.p.Id; Write-Output "$($r.n): too slow, stopped"; $bad++; continue }
    $log = Get-Content (Join-Path $Build "test-$($r.n).log")
    Write-Output "$($r.n): exit $($r.p.ExitCode), $($log | Select-Object -Last 1)"
    if ($r.p.ExitCode) { $bad++; $log | Select-String 'FAIL' | Select-Object -First 10 -ExpandProperty Line }
}
exit $bad
