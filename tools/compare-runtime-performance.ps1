[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$BeforeExecutable,
    [Parameter(Mandatory = $true)][string]$AfterExecutable,
    [Parameter(Mandatory = $true)][string]$Configuration,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [ValidateRange(30000, 60000)][int]$DurationMilliseconds = 30000,
    [ValidateRange(3, 10)][int]$Pairs = 3
)
$ErrorActionPreference = 'Stop'
$before = (Resolve-Path -LiteralPath $BeforeExecutable).Path
$after = (Resolve-Path -LiteralPath $AfterExecutable).Path
$configText = Get-Content -LiteralPath $Configuration -Raw
if (@(Get-Process -Name 'ba-click-fx-desktop' -ErrorAction SilentlyContinue).Count -ne 0) {
    throw 'An existing Host could contaminate the paired capture; close it first.'
}
$root = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $root) { throw "Output directory already exists: $root" }
$null = New-Item -ItemType Directory -Path $root
# Allow WGC to acquire a fresh sample before the demo latches its composition path.
$hostDuration = $DurationMilliseconds + 10000
$manifest = [ordered]@{
    schemaVersion = 1
    scenario = 'runtime-performance-first-round'
    beforeSha256 = (Get-FileHash -LiteralPath $before -Algorithm SHA256).Hash
    afterSha256 = (Get-FileHash -LiteralPath $after -Algorithm SHA256).Hash
    durationMilliseconds = $DurationMilliseconds
    warmupMilliseconds = 10000
    pairs = $Pairs
    completed = @()
}
$manifestPath = Join-Path $root 'manifest.json'
foreach ($scene in @('default-click', 'dense-click', 'continuous-trail')) {
    foreach ($mode in @('fx-only', 'background-aware')) {
        for ($pair = 1; $pair -le $Pairs; ++$pair) {
            $order = if ($pair % 2 -eq 1) { @('A', 'B') } else { @('B', 'A') }
            foreach ($variant in $order) {
                $name = "$scene-$mode-$pair-$variant"
                $runRoot = Join-Path $root $name
                $null = New-Item -ItemType Directory -Path $runRoot
                $source = if ($variant -eq 'A') { $before } else { $after }
                $exe = Join-Path $runRoot 'ba-click-fx-desktop.exe'
                Copy-Item -LiteralPath $source -Destination $exe
                $config = $configText | ConvertFrom-Json
                $config.background.mode = if ($mode -eq 'fx-only') { 'light-background' } else { 'background-aware' }
                if ($scene -eq 'dense-click') {
                    $config.effects.ringsCount = 32
                    $config.effects.shardsClickCount = 256
                }
                if ($scene -eq 'continuous-trail') { $config.effects.trailLength = 5 }
                $config | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath (Join-Path $runRoot 'BAFX.config.json') -Encoding utf8
                $arguments = @('--disable-raw-input', '--demo-delay-ms=5000', "--quit-after-ms=$hostDuration")
                $arguments += if ($scene -eq 'continuous-trail') { '--demo-continuous-trail' } else { '--demo-age-ms=130' }
                $started = [DateTime]::UtcNow
                $process = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $runRoot -WindowStyle Hidden -PassThru
                try {
                    if (-not $process.WaitForExit($hostDuration + 20000)) {
                        throw "Diagnostic process timed out: $name"
                    }
                    if ($process.ExitCode -ne 0) { throw "Diagnostic process failed: $name ($($process.ExitCode))" }
                } finally {
                    # Keep the original process handle so cleanup cannot target a recycled PID.
                    if (-not $process.HasExited) {
                        $process.Kill()
                        $null = $process.WaitForExit(5000)
                    }
                    $process.Dispose()
                }
                $manifest.completed += [ordered]@{
                    name = $name; scene = $scene; mode = $mode; pair = $pair; variant = $variant
                    startedUtc = $started.ToString('o'); completedUtc = [DateTime]::UtcNow.ToString('o')
                    configSha256 = (Get-FileHash -LiteralPath (Join-Path $runRoot 'BAFX.config.json') -Algorithm SHA256).Hash
                }
                $manifest | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $manifestPath -Encoding utf8
                Write-Output "$($manifest.completed.Count)/$(6 * 2 * $Pairs) $name"
            }
        }
    }
}
