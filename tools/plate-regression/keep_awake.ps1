# Keeps Windows from sleeping while a long check runs (the plate regression check is frozen by sleep and its
# results become useless). Changes no power setting: it only asks Windows to stay awake while this script runs.
#   powershell -File tools/plate-regression/keep_awake.ps1 -Minutes 60
param([int]$Minutes = 60)
$signature = '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint esFlags);'
$api = Add-Type -MemberDefinition $signature -Name KeepAwake -Namespace Sentinel -PassThru
$ES_CONTINUOUS = [uint32]'0x80000000'
$ES_SYSTEM_REQUIRED = [uint32]'0x00000001'
[void]$api::SetThreadExecutionState($ES_CONTINUOUS -bor $ES_SYSTEM_REQUIRED)
Write-Output "keeping the computer awake for $Minutes minutes"
Start-Sleep -Seconds ($Minutes * 60)
[void]$api::SetThreadExecutionState($ES_CONTINUOUS)
Write-Output "keep-awake ended"
