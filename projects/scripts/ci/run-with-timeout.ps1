# Runs a program and, if it does not end in time, saves a full memory dump of it before ending it.
param(
	[Parameter(Mandatory)][string]$Program,
	[Parameter(Mandatory)][int]$Seconds,
	[Parameter(Mandatory)][string]$DumpDir
)
$ErrorActionPreference = 'Stop'

$process = Start-Process -FilePath $Program -NoNewWindow -PassThru
# Without reading the handle now, the exit code is not available later.
$null = $process.Handle
if ($process.WaitForExit($Seconds * 1000)) {
	$process.WaitForExit()
	exit $process.ExitCode
}

$name = [IO.Path]::GetFileNameWithoutExtension($Program)
Write-Host "$name did not end in $Seconds seconds: saving a memory dump."
New-Item -ItemType Directory -Force -Path $DumpDir | Out-Null
$dump = Join-Path (Resolve-Path $DumpDir).Path "$name-timeout.dmp"
Start-Process -FilePath rundll32.exe -Wait `
	-ArgumentList "$env:SystemRoot\System32\comsvcs.dll,MiniDump $($process.Id) $dump full"
if (-not (Test-Path $dump)) { Write-Host 'The dump could not be saved.' }
# With its children, which could keep the step alive.
& taskkill.exe /F /T /PID $process.Id
exit 1
