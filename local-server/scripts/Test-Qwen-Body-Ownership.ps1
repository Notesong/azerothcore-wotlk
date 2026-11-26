$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
# Plan only defines functions and returns fixed launch metadata: no files,
# ports, processes, models or configuration are changed by these checks.
$plan = . (Join-Path $PSScriptRoot 'Qwen-Body.ps1') -Action Plan
if ($plan.BaseUrl -ne 'http://127.0.0.1:8082/v1' -or $plan.ContextSize -ne 32768) { throw 'Dedicated endpoint/context plan is incorrect.' }
if ($plan.Alias -ne 'qwen3.5-4b-action' -or $plan.Model -notlike '*Qwen3.5-4B-UD-MTP-Q4_K_XL.gguf') { throw 'The dedicated body plan does not select the reviewed 4B quant.' }
if ($plan.Arguments -contains '--spec-type' -or $plan.Arguments -contains '--mmproj') { throw 'Baseline unexpectedly enables MTP or a projector.' }
if ($plan.Arguments -notcontains '--no-mmproj' -or $plan.Arguments -notcontains '--no-warmup') { throw 'Baseline projector/warmup controls missing.' }
if ((ConvertTo-QwenWindowsArgument '{"enable_thinking":false}') -ne '"{\"enable_thinking\":false}"') { throw 'Windows JSON argument quoting failed.' }
if ((ConvertTo-QwenWindowsArgument 'C:\folder with spaces\') -ne '"C:\folder with spaces\\"') { throw 'Windows trailing slash quoting failed.' }
if ((ConvertTo-QwenWindowsArgument '') -ne '""') { throw 'Windows empty argument quoting failed.' }
$created = [datetime]'2026-10-31T16:00:00Z'
$fakeProcess = [pscustomobject]@{ ProcessId = 12345; ExecutablePath = $QwenExecutable; CommandLine = $QwenCommandLine; CreationDate = $created }
$fakeState = [pscustomobject]@{ schema = 'qwen-action-owner/v1'; pid = 12345; port = 8082; alias = $QwenAlias
    model_path = $QwenModelPath; executable_path = $QwenExecutable; created_at_utc = $created.ToUniversalTime().ToString('o')
    command_line_sha256 = $QwenExpectedCommandHash }
if (-not (Test-QwenOwnedProcess $fakeState $fakeProcess)) { throw 'Exact owned process was rejected.' }
$roundTrippedState = $fakeState | ConvertTo-Json | ConvertFrom-Json
if (-not (Test-QwenOwnedProcess $roundTrippedState $fakeProcess)) { throw 'Owned process was rejected after JSON date roundtrip.' }
$differentInstant = $fakeState | ConvertTo-Json | ConvertFrom-Json
$differentInstant.created_at_utc = $created.AddTicks(1).ToUniversalTime().ToString('o')
if (Test-QwenOwnedProcess $differentInstant $fakeProcess) { throw 'Creation time comparison accepted a different UTC tick.' }
foreach ($mutation in @('pid', 'created_at_utc', 'command_line_sha256', 'model_path', 'port', 'alias')) {
    $copy = $fakeState | ConvertTo-Json | ConvertFrom-Json
    if ($mutation -eq 'pid') { $copy.pid = 23456 }
    elseif ($mutation -eq 'port') { $copy.port = 8081 }
    else { $copy.$mutation = 'different' }
    if (Test-QwenOwnedProcess $copy $fakeProcess) { throw "Unsafe process accepted after $mutation change." }
}
$otherProcess = [pscustomobject]@{ ProcessId = 12345; ExecutablePath = $QwenExecutable; CommandLine = 'llama-server.exe --port 8081'; CreationDate = $created }
if (Test-QwenOwnedProcess $fakeState $otherProcess) { throw 'Gemma helper command line was accepted as Qwen.' }
if (Test-QwenOwnedProcess $null $fakeProcess) { throw 'Untracked process was accepted.' }
Write-Output 'Qwen launcher plan, quoting and ownership checks passed; no runtime was started.'

# All following entry-point checks use isolated state and mocks. The production
# launcher's Plan action above does not inspect processes, ports or runtime files.
$script:QwenOfflineChecks = 0
$script:QwenOfflineForbidden = 0
$script:QwenOfflineProcessLookups = 0
$script:QwenOfflineCase = $null

function Assert-QwenOffline([bool]$Condition, [string]$Label) {
    $script:QwenOfflineChecks++
    if (-not $Condition) { throw "Offline Qwen check failed: $Label" }
}

function Assert-QwenOfflineThrows([scriptblock]$CheckOperation, [string]$Label) {
    $failed = $false
    try { $null = & $CheckOperation } catch { $failed = $true }
    Assert-QwenOffline $failed $Label
}

function Copy-QwenOffline($Value) {
    return $Value | ConvertTo-Json -Depth 8 | ConvertFrom-Json
}

function Set-QwenOfflineCase($State, $Process, $Listeners = @(), [bool]$CimError = $false) {
    $script:QwenOfflineCase = [pscustomobject]@{
        State = $State; Process = $Process; Listeners = @($Listeners); CimError = $CimError
        Gate = 0; ReadyCalls = 0; LookupIds = (New-Object 'Collections.Generic.List[int]')
    }
}

function Get-QwenState { return $script:QwenOfflineCase.State }
function Get-QwenProcess([int]$ProcessId) {
    $script:QwenOfflineProcessLookups++
    $script:QwenOfflineCase.LookupIds.Add($ProcessId)
    if ($script:QwenOfflineCase.CimError) { throw '__QWEN_TEST_CIM_UNAVAILABLE__' }
    return $script:QwenOfflineCase.Process
}
function Get-QwenListeners { return $script:QwenOfflineCase.Listeners }
function Test-QwenReady {
    $script:QwenOfflineCase.ReadyCalls++
    return $true
}
function Test-Path {
    param([string]$LiteralPath, [string]$PathType)
    if ($LiteralPath -eq $QwenExecutable -or $LiteralPath -eq $QwenModelPath) { return $true }
    throw '__QWEN_TEST_UNEXPECTED_FILESYSTEM_PROBE__'
}
function Initialize-QwenPrivateDirectory {
    $script:QwenOfflineCase.Gate++
    throw '__QWEN_TEST_PRELAUNCH_GATE__'
}
function Get-Process { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_GET_PROCESS__' }
function Stop-Process { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_STOP__' }
function Invoke-CimMethod { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_CIM_CREATE__' }
function New-CimInstance { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_CIM_STARTUP__' }
function Invoke-RestMethod { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_HTTP__' }
function Save-QwenState { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_STATE_WRITE__' }
function Start-Sleep { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_SLEEP__' }
function Copy-Item { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_COPY__' }
function Move-Item { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_MOVE__' }
function Remove-Item { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_REMOVE__' }
function New-Item { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_NEW_ITEM__' }
function Set-Acl { $script:QwenOfflineForbidden++; throw '__QWEN_TEST_FORBIDDEN_ACL__' }

function Assert-QwenOfflineBeforeLaunch([scriptblock]$Operation, [string]$Label) {
    $message = ''
    try { $null = & $Operation } catch { $message = $_.Exception.Message }
    Assert-QwenOffline ($message -eq '__QWEN_TEST_PRELAUNCH_GATE__') ($Label + ': reaches only prelaunch sentinel')
    Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 1) ($Label + ': one prelaunch gate')
    Assert-QwenOffline ($script:QwenOfflineForbidden -eq 0) ($Label + ': no process, HTTP or file operation')
}

$ownedState = Copy-QwenOffline $fakeState
$ownedProcess = Copy-QwenOffline $fakeProcess
$staleOther = [pscustomobject]@{
    ProcessId = [int]$ownedState.pid; ExecutablePath = 'C:\OfflineFixture\CurseForge.exe'
    CommandLine = 'CurseForge.exe'; CreationDate = $created.AddDays(1)
}
$loopbackOwned = [pscustomobject]@{ Address = '127.0.0.1'; ProcessId = [int]$ownedState.pid }
$unverifiedListener = [pscustomobject]@{ Address = '127.0.0.1'; ProcessId = 34567 }
$nonLoopback = [pscustomobject]@{ Address = '0.0.0.0'; ProcessId = [int]$ownedState.pid }

Set-QwenOfflineCase $ownedState $ownedProcess
Assert-QwenOffline ((Get-QwenTrackedProcess $ownedState).ProcessId -eq $ownedState.pid) 'exact owner resolves'
Set-QwenOfflineCase $null $null
Assert-QwenOffline ($null -eq (Get-QwenTrackedProcess $null)) 'absent record resolves to no owned process'
Assert-QwenOffline ($script:QwenOfflineCase.LookupIds.Count -eq 0) 'absent record does not query a PID'

foreach ($scenario in @('stale_other', 'absent_pid', 'absent_record')) {
    $caseState = if ($scenario -eq 'absent_record') { $null } else { $ownedState }
    $caseProcess = if ($scenario -eq 'stale_other') { $staleOther } else { $null }
    Set-QwenOfflineCase $caseState $caseProcess
    Assert-QwenOffline ($null -eq (Get-QwenTrackedProcess $caseState)) ($scenario + ': resolver returns no owner')
    Set-QwenOfflineCase $caseState $caseProcess
    $status = Show-QwenStatus
    Assert-QwenOffline ($status.State -eq 'stopped' -and $status.ProcessId -eq 0) ($scenario + ': Status stopped')
    Assert-QwenOffline ($script:QwenOfflineCase.ReadyCalls -eq 0) ($scenario + ': Status does not probe HTTP')
    Set-QwenOfflineCase $caseState $caseProcess
    $status = Stop-QwenBody
    Assert-QwenOffline ($status.State -eq 'stopped' -and $status.ProcessId -eq 0) ($scenario + ': Stop no-op')
    Assert-QwenOffline ($script:QwenOfflineForbidden -eq 0) ($scenario + ': Stop touches no process')
    Set-QwenOfflineCase $caseState $caseProcess
    Assert-QwenOfflineBeforeLaunch { Start-QwenBody } ($scenario + ': Start')
    Assert-QwenOffline (@($script:QwenOfflineCase.LookupIds | Where-Object { $_ -ne $ownedState.pid }).Count -eq 0) `
        ($scenario + ': no unrelated 8081 llama PID queried or adopted')
}

# A different application is still positively stale when its command line is
# unreadable: executable and creation instant together supply the proof.
$withoutOtherCommand = Copy-QwenOffline $staleOther
$withoutOtherCommand.CommandLine = $null
Set-QwenOfflineCase $ownedState $withoutOtherCommand
Assert-QwenOffline ($null -eq (Get-QwenTrackedProcess $ownedState)) `
    'stale proof does not require other-app command line'

foreach ($listener in @($unverifiedListener, $nonLoopback)) {
    foreach ($operation in @('Status', 'Stop', 'Start')) {
        Set-QwenOfflineCase $ownedState $staleOther @($listener)
        Assert-QwenOfflineThrows {
            switch ($operation) {
                'Status' { Show-QwenStatus }
                'Stop' { Stop-QwenBody }
                'Start' { Start-QwenBody }
            }
        } ('stale record plus unverified/nonloopback listener blocks ' + $operation)
        Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 0) 'listener refusal occurs before fresh launch'
        Assert-QwenOffline ($script:QwenOfflineCase.ReadyCalls -eq 0) `
            'unverified listener is never adopted through health'
    }
}

Set-QwenOfflineCase $ownedState $ownedProcess @($loopbackOwned)
$status = Start-QwenBody
Assert-QwenOffline ($status.State -eq 'ready' -and $status.ProcessId -eq $ownedState.pid) 'Start reuses exact owner'
Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 0) 'exact owner is not started again'
Set-QwenOfflineCase $ownedState $ownedProcess @($loopbackOwned)
$status = Show-QwenStatus
Assert-QwenOffline ($status.State -eq 'ready') 'Status reports exact owner ready'

$unknownCases = @()
foreach ($kind in @('same_exe_new_creation', 'same_exe_bad_command', 'other_exe_same_creation',
        'missing_executable', 'missing_creation', 'invalid_creation', 'lookup_different_pid')) {
    $candidate = Copy-QwenOffline $ownedProcess
    switch ($kind) {
        'same_exe_new_creation' { $candidate.CreationDate = $created.AddDays(1) }
        'same_exe_bad_command' { $candidate.CommandLine = 'llama-server.exe --port 8081' }
        'other_exe_same_creation' { $candidate.ExecutablePath = 'C:\OfflineFixture\Other.exe' }
        'missing_executable' { $candidate.ExecutablePath = $null; $candidate.CreationDate = $created.AddDays(1) }
        'missing_creation' {
            $candidate.CreationDate = $null
            $candidate.ExecutablePath = 'C:\OfflineFixture\Other.exe'
        }
        'invalid_creation' {
            $candidate.CreationDate = 'not-a-date'
            $candidate.ExecutablePath = 'C:\OfflineFixture\Other.exe'
        }
        'lookup_different_pid' {
            $candidate.ProcessId = 34567
            $candidate.CreationDate = $created.AddDays(1)
            $candidate.ExecutablePath = 'C:\OfflineFixture\Other.exe'
        }
    }
    $unknownCases += [pscustomobject]@{ Name = $kind; Process = $candidate }
}
foreach ($case in $unknownCases) {
    foreach ($operation in @('Status', 'Stop', 'Start')) {
        Set-QwenOfflineCase $ownedState $case.Process
        Assert-QwenOfflineThrows {
            switch ($operation) {
                'Status' { Show-QwenStatus }
                'Stop' { Stop-QwenBody }
                'Start' { Start-QwenBody }
            }
        } ($case.Name + ' blocks ' + $operation)
        Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 0) 'unknown identity never reaches fresh launch'
        Assert-QwenOffline ($script:QwenOfflineForbidden -eq 0) 'unknown identity never touches a process'
    }
}

foreach ($mutation in @('schema', 'pid', 'port', 'alias', 'model_path', 'executable_path',
        'created_at_utc', 'command_line_sha256')) {
    $invalid = Copy-QwenOffline $ownedState
    switch ($mutation) {
        'pid' { $invalid.pid = -1 }
        'port' { $invalid.port = 8081 }
        default { $invalid.$mutation = 'invalid' }
    }
    foreach ($operation in @('Status', 'Stop', 'Start')) {
        Set-QwenOfflineCase $invalid $staleOther
        Assert-QwenOfflineThrows {
            switch ($operation) {
                'Status' { Show-QwenStatus }
                'Stop' { Stop-QwenBody }
                'Start' { Start-QwenBody }
            }
        } ('invalid ' + $mutation + ' blocks ' + $operation)
        Assert-QwenOffline ($script:QwenOfflineCase.LookupIds.Count -eq 0) `
            'invalid record is rejected before CIM lookup'
        Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 0) 'invalid record cannot authorize replacement'
    }
}

foreach ($operation in @('Status', 'Stop', 'Start')) {
    Set-QwenOfflineCase $ownedState $ownedProcess @() $true
    Assert-QwenOfflineThrows {
        switch ($operation) {
            'Status' { Show-QwenStatus }
            'Stop' { Stop-QwenBody }
            'Start' { Start-QwenBody }
        }
    } ('CIM error blocks ' + $operation)
    Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 0) 'CIM uncertainty cannot authorize replacement'
}

# A verified owned process with different requested settings is neither stale
# nor automatically restarted. Preserve it and require the ordinary owned Stop.
$otherSettings = Copy-QwenOffline $ownedState
$otherSettings.command_line_sha256 = Get-QwenTextHash 'owned alternate context command'
$otherSettingsProcess = Copy-QwenOffline $ownedProcess
$otherSettingsProcess.CommandLine = 'owned alternate context command'
Set-QwenOfflineCase $otherSettings $otherSettingsProcess @($loopbackOwned)
Assert-QwenOfflineThrows { Start-QwenBody } 'owned different settings are preserved'
Assert-QwenOffline ($script:QwenOfflineCase.Gate -eq 0) 'settings mismatch does not start a replacement'
Assert-QwenOffline ($script:QwenOfflineForbidden -eq 0) 'all mock checks remained outside real effects'
[pscustomobject]@{
    status = 'passed'
    additional_mock_checks = $script:QwenOfflineChecks
    fake_process_lookups = $script:QwenOfflineProcessLookups
    real_process_model_http_file_mutations = $script:QwenOfflineForbidden
} | ConvertTo-Json -Compress
