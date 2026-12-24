#requires -Version 7.0
# Audit both runs before emitting any rows, so a truncated log cannot
# leave a plausible partial table in a pipeline.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$LogFile)

$ErrorActionPreference = 'Stop'
$rows = Get-Content -LiteralPath $LogFile -Encoding utf8
if (@($rows -cmatch '^Mining balance passed$').Count -ne 1) {
    throw 'A complete mining balance log is required.'
}
$checkpoints = [Collections.Generic.List[object]]::new()
foreach ($vehicles in 0, 2) {
    $events = @($rows -cmatch "^(Checked|Deposit|Field|Mining result) vehicles=$vehicles ")
    $income = $trips = $batches = $minutes = $samples = $lastDeposit = $summaries = 0
    $expected = 0, 9000, 18000, 36000
    $workers = @{}
    foreach ($line in $events) {
        $row = @{}
        foreach ($part in $line.Split(' ')) {
            if (!$part.Contains('=')) { continue }
            $key, $value = $part -split '=', 2
            if ($row.ContainsKey($key)) { throw 'Duplicate column.' }
            if ($key -ne 'stages' -and $value -cnotmatch '^[0-9]+$') { throw "Invalid $key." }
            $row[$key] = $value
        }
        $elapsed = [int]$row.elapsed
        if ($line -cmatch '^Deposit ') {
            if (!$vehicles -or $elapsed -le 0 -or $elapsed -lt $lastDeposit -or $elapsed -gt 36000) {
                throw 'Unexpected payment time.'
            }
            $ore = [int]$row.ore
            $gems = [int]$row.gems
            if (($ore -gt 0) -eq ($gems -gt 0)) { throw 'Expected one resource type per batch.' }
            $due = 25 * $ore + 50 * $gems
            $income += $due
            ++$batches
            if ([int]$row.trips -lt $trips -or [int]$row.trips -gt $trips + 1 -or
                [int]$row.value -ne $due -or [int]$row.income -ne $income) {
                throw "Payment mismatch at step $elapsed."
            }
            $workers[$row.miner] = $true
            $trips = [int]$row.trips
            $lastDeposit = $elapsed
        } elseif ($line -cmatch '^Field ') {
            if ($samples -ge $expected.Count -or $elapsed -ne $expected[$samples] -or
                $trips -ne [int]$row.trips -or [int]$row.balance -ne 10000 + $income) {
                throw "Unexpected checkpoint at step $elapsed."
            }
            ++$samples
            # Stage zero still contains one bail. Count cells and bails
            # independently for ordinary ore and gems.
            $ore = $gems = $oreBails = $gemBails = 0
            $seen = @{}
            foreach ($stage in $row.stages.Split(',', [StringSplitOptions]::RemoveEmptyEntries)) {
                if ($stage -cnotmatch '^([GO])([0-9]+):([0-9]+)$') { throw 'Invalid resource stage.' }
                $name = $stage.Split(':')[0]
                if ($seen.ContainsKey($name)) { throw 'Duplicate resource stage.' }
                $seen[$name] = $true
                $n = [int]$Matches[3]
                $bails = (1 + [int]$Matches[2]) * $n
                if ($Matches[1] -ceq 'O') {
                    $ore += $n
                    $oreBails += $bails
                } else {
                    $gems += $n
                    $gemBails += $bails
                }
            }
            if ($ore -ne [int]$row.ore -or $gems -ne [int]$row.gems -or
                $oreBails -ne [int]$row.oreBails -or $gemBails -ne [int]$row.gemBails) {
                throw "Stage counts differ from totals at step $elapsed."
            }
            $checkpoints.Add([pscustomobject]@{
                vehicles = $vehicles
                minutes = $elapsed / 1800
                ore = $ore
                gems = $gems
                oreBails = $oreBails
                gemBails = $gemBails
                income = $income
                balance = [int]$row.balance
                trips = $trips
                batches = $batches
            })
        } elseif ($line -cmatch '^Checked ') {
            ++$minutes
            if ([int]$row.minute -ne $minutes -or [int]$row.income -ne $income -or
                [int]$row.replay -ne 1800 * $minutes -or
                [int]$row.resumed -ne [Math]::Max(0, 1800 * $minutes - 9000)) {
                throw "Incomplete replay or continuation at minute $minutes."
            }
        } else {
            ++$summaries
            if ($income -ne [int]$row.income -or $trips -ne [int]$row.trips -or
                $batches -ne [int]$row.batches -or [int]$row.replay -ne 36000 -or
                [int]$row.resumed -ne 27000) { throw 'Inconsistent final totals.' }
        }
    }
    if ($minutes -ne 20 -or $samples -ne 4 -or $summaries -ne 1 -or $workers.Count -ne $vehicles) {
        throw 'Missing checkpoint, delivery or worker.'
    }
}
$checkpoints
