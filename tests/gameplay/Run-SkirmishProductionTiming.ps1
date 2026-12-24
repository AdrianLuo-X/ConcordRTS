#requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Runtime,
    [Parameter(Mandatory)][string]$ResourceRoot,
    [Parameter(Mandatory)][string]$LocalDataRoot,
    [Parameter(Mandatory)][string]$Map,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [switch]$PowerGrid,
    [switch]$ProductionLedger
)

if ($PowerGrid -and $ProductionLedger) { throw 'Choose a single diagnostic.' }

# The runtime only loads this diagnostic in command smoke mode. Supply a
# writable new directory so that an interrupted run and its logs survive.
$ErrorActionPreference = 'Stop'
$program = (Get-Item -LiteralPath $Runtime -ErrorAction Stop).FullName
$resources = (Get-Item -LiteralPath $ResourceRoot -ErrorAction Stop).FullName
$data = (Get-Item -LiteralPath $LocalDataRoot -ErrorAction Stop).FullName
$scenario = (Get-Item -LiteralPath $Map -ErrorAction Stop).FullName
$out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
$logs = [IO.Directory]::CreateDirectory((Join-Path $out 'logs')).FullName
$samples = [IO.Directory]::CreateDirectory((Join-Path $out 'samples')).FullName
$programHash = (Get-FileHash -LiteralPath $program -Algorithm SHA256).Hash
$mapHash = (Get-FileHash -LiteralPath $scenario -Algorithm SHA256).Hash
$summary = [Collections.Generic.List[object]]::new()
$reference = @{}

$speeds = if ($PowerGrid -or $ProductionLedger) { 3 } else { 1,3,5 }
$repeats = if ($PowerGrid) { 1 } else { 1,2 }
foreach ($fast in 'no','yes') {
    foreach ($speed in $speeds) {
        foreach ($repeat in $repeats) {
            $tag = "speed-$speed-instant-$fast-run-$repeat"
            $dir = [IO.Directory]::CreateDirectory((Join-Path $samples $tag)).FullName
            $settings = @"
[Runtime]
ModRoot=
FixedTickHz=30
TargetFps=60
WindowWidth=1024
WindowHeight=768
ShowMainMenu=no
[Skirmish]
ShowSetup=no
GameMode=Battle
Country=Americans
Color=Gold
Credits=10000
UnitCount=0
TechLevel=10
GameSpeed=$speed
ComputerAI=yes
Superweapons=no
BuildOffAlly=no
ShortGame=yes
MCVRepacks=yes
Crates=no
NoCooldown=$fast
"@
            [IO.File]::WriteAllText((Join-Path $dir 'session.ini'), $settings, [Text.Encoding]::ASCII)
            $start = [Diagnostics.ProcessStartInfo]::new()
            $start.FileName = $program
            $start.WorkingDirectory = $dir
            $start.UseShellExecute = $false
            $start.CreateNoWindow = $true
            $start.RedirectStandardError = $true
            $start.RedirectStandardOutput = $true
            foreach ($key in @($start.Environment.Keys)) {
                if ($key -like 'CONCORD_COMMAND_SMOKE_*') {
                    [void]$start.Environment.Remove($key)
                }
            }
            $temp = [IO.Directory]::CreateDirectory((Join-Path $dir 'temp')).FullName
            $start.Environment['TEMP'] = $temp
            $start.Environment['TMP'] = $temp
            if ($ProductionLedger) {
                $start.Environment['CONCORD_COMMAND_SMOKE_PRODUCTION_LEDGER_ONLY'] = '1'
            } elseif ($PowerGrid) {
                $start.Environment['CONCORD_COMMAND_SMOKE_DAMAGED_POWER_ONLY'] = '1'
                $start.Environment['CONCORD_POWER_GRID_OUTPUT'] = 'grid'
            } else {
                $start.Environment['CONCORD_COMMAND_SMOKE_OPENING_TIMING_ONLY'] = '1'
            }
            foreach ($arg in '--command-smoke-test','--config','.\session.ini',
                '--resource-root',$resources,'--local-data-root',$data,'--map',$scenario) {
                $start.ArgumentList.Add($arg)
            }
            $process = [Diagnostics.Process]::Start($start)
            try {
                $stdout = $process.StandardOutput.ReadToEndAsync()
                $stderr = $process.StandardError.ReadToEndAsync()
                $process.WaitForExit()
                $status = $process.ExitCode
                $text = $stdout.GetAwaiter().GetResult()
                [IO.File]::WriteAllText((Join-Path $logs "$tag.out.txt"), $text)
                [IO.File]::WriteAllText((Join-Path $logs "$tag.err.txt"), $stderr.GetAwaiter().GetResult())
                [IO.File]::WriteAllText((Join-Path $logs "$tag.exit.txt"), [string]$status)
            } finally {
                $process.Dispose()
            }
            if ($status -ne 0) { throw "$tag exited with $status" }
            $lines = $text -split '\r?\n'
            $instant = [int]($fast -eq 'yes')
            if ($PowerGrid) {
                $expected = 'full','hit-half','balance','hit-low','low','first','repaired',
                    'loaded-repair','loaded-file','restored','first-after-repair-load','sold'
                $rows = @($lines -cmatch '^Grid phase=')
                if ($rows.Count -ne $expected.Count -or
                    @($lines -cmatch "^Grid passed .* instant=$instant$").Count -ne 1 -or
                    @($lines -cmatch '^Separate grids passed: ').Count -ne 1 -or
                    !(Test-Path -LiteralPath (Join-Path $dir 'grid/repair.ini') -PathType Leaf)) {
                    throw "Incomplete power grid result in $tag"
                }
                for ($i = 0; $i -lt $rows.Count; ++$i) {
                    $fields = [ordered]@{ instant = $instant }
                    foreach ($pair in ($rows[$i] -split ' ' | Select-Object -Skip 1)) {
                        $key, $value = $pair -split '=', 2
                        $fields[$key] = $value
                    }
                    if ($fields.phase -cne $expected[$i]) { throw "Unexpected grid phase in $tag" }
                    $summary.Add([PSCustomObject]$fields)
                }
                Write-Output "$tag power grid passed"
                continue
            }
            if ($ProductionLedger) {
                $events = @($lines -cmatch '^(Short|Hold|Sidebar|Grid|Computer|Payment|Delivered) ')
                if (@($lines -cmatch "^Production ledger passed deliveries=7 computer=[1-9]\d* instant=$instant$").Count -ne 1 -or
                    @($events -cmatch '^Short cancel=\d+ refund=199$').Count -ne 1 -or
                    !($events -cmatch '^Computer tick=')) { throw "Incomplete ledger in $tag" }
                $trace = $events -join "`n"
                if (!$reference.ContainsKey($fast)) { $reference[$fast] = $trace }
                if ($trace -cne $reference[$fast]) { throw "Different transactions in $tag" }

                $count = 0
                $pending = $false
                foreach ($line in ($events -cmatch '^(Sidebar|Payment|Delivered) ')) {
                    $kind, $pairs = $line -split ' '
                    $row = @{}
                    foreach ($pair in $pairs) {
                        $key, $value = $pair -split '=', 2
                        $row[$key] = $value
                    }
                    if ($kind -ceq 'Sidebar') {
                        if ($pending) { throw "Overlapping orders in $tag" }
                        $pending = $true
                        $item = $row.item
                        $ordered = $last = [int]$row.order
                        $price = [int]$row.price
                        $balance = [int]$row.balance
                        $factories = [int]$row.factories
                        $paid = $debits = 0
                        continue
                    }
                    if (!$pending -or $row.item -cne $item) { throw "Unexpected item in $tag" }
                    if ($kind -ceq 'Payment') {
                        $debit = [int]$row.debit
                        if ([int]$row.tick -le $last -or $debit -le 0) { throw "Invalid payment in $tag" }
                        $last = [int]$row.tick
                        if (!$debits) { $first = $last }
                        ++$debits
                        $paid += $debit
                        $balance -= $debit
                        if ($balance -lt 0 -or $balance -ne [int]$row.balance -or $paid -ne [int]$row.paid) {
                            throw "Balance mismatch in $tag"
                        }
                        continue
                    }
                    $created = if ($row.ContainsKey('placed')) { [int]$row.placed } else { [int]$row.spawned }
                    if (!$debits -or $paid -ne $price -or $paid -ne [int]$row.paid -or
                        $ordered -ne [int]$row.order -or $last -ne [int]$row.ready -or
                        $last -gt $created -or $created -gt [int]$row.released) {
                        throw "Unsettled delivery in $tag"
                    }
                    $summary.Add([PSCustomObject]@{
                        instant=$instant; repeat=$repeat; item=$item; factories=$factories
                        order=$ordered; firstDebit=$first; debits=$debits; paid=$paid; balance=$balance
                        ready=$last; created=$created; released=[int]$row.released; host=[int]$row.host
                    })
                    $pending = $false
                    ++$count
                }
                if ($pending -or $count -ne 7) { throw "Incomplete deliveries in $tag" }
                Write-Output "$tag production ledger passed"
                continue
            }
            $orders = @($lines -cmatch '^Order item=')
            if ($orders.Count -ne 3 -or @($lines -cmatch '^Placement item=').Count -ne 2 -or
                @($lines -cmatch '^Delivery item=E1 ').Count -ne 1 -or
                @($lines -cmatch '^Opening pausedMs=\S+ tick=\d+ debit=0$').Count -ne 1 -or
                @($lines -cmatch "^Opening speed=$speed instant=$instant hz=30 ").Count -ne 1 -or
                @($lines -cmatch '^Opening passed tick=\d+ balance=8500$').Count -ne 1) {
                throw "Incomplete event sequence in $tag"
            }
            # Only wall time and the requested pacing may vary for one mode.
            $events = @($lines -cmatch '^(Opening|Order|Delivery|Placement) ') -join "`n"
            $logical = $events -creplace '\b(?:speed|stepMs|unscaledMs|pausedMs|firstMs|paidMs)=\S+', ''
            if (!$reference.ContainsKey($fast)) { $reference[$fast] = $logical }
            if ($logical -cne $reference[$fast]) { throw "Different logical events in $tag" }
            foreach ($line in $orders) {
                $fields = [ordered]@{ speed=$speed; instant=$fast; repeat=$repeat }
                foreach ($pair in ($line -split ' ' | Select-Object -Skip 1)) {
                    $key, $value = $pair -split '=', 2
                    $fields[$key] = $value
                }
                $summary.Add([PSCustomObject]$fields)
            }
            Write-Output "$tag passed"
        }
    }
}

if ($programHash -ne (Get-FileHash -LiteralPath $program -Algorithm SHA256).Hash -or
    $mapHash -ne (Get-FileHash -LiteralPath $scenario -Algorithm SHA256).Hash) {
    throw 'Program or map changed during sampling.'
}
$table = if ($PowerGrid) { 'grid.csv' } elseif ($ProductionLedger) { 'ledger.csv' } else { 'orders.csv' }
$summary | Export-Csv -LiteralPath (Join-Path $out $table) -NoTypeInformation -Encoding utf8
[IO.File]::WriteAllText((Join-Path $out 'inputs.txt'), "runtime=$programHash`nmap=$mapHash`n")
if ($ProductionLedger) {
    Write-Output "Production ledger passed in four games with $($summary.Count) deliveries."
} elseif ($PowerGrid) {
    Write-Output "Power grid passed in both modes with $($summary.Count) observations."
} else {
    Write-Output "Opening timing passed: 12 games, $($summary.Count) orders."
}
