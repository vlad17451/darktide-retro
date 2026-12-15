$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$arguments = $args
$windowsHost = [IO.Path]::DirectorySeparatorChar -eq '\'
$commands = if ($windowsHost) { @('py.exe', 'python.exe') } else { @('python3') }
$python = $null
foreach ($name in $commands) {
    $candidate = Get-Command $name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (!$candidate) { continue }
    $flags = @('-I', '-B')
    if ($name -eq 'py.exe') { $flags = @('-3') + $flags }
    & $candidate.Source @flags -c 'import sys; sys.exit(sys.version_info < (3, 11))'
    if ($LASTEXITCODE -eq 0) {
        $python = $candidate.Source
        break
    }
}
if (!$python) { throw 'Python 3.11 or later is required. Install it for the current user.' }

$mutex = $null
$locked = $false
try {
    if ($windowsHost -and $arguments -ccontains '--yes') {
        $mutex = [Threading.Mutex]::new($false, 'Global\PrivateTideSetupAndPlay')
        try {
            $locked = $mutex.WaitOne(0)
        } catch [Threading.AbandonedMutexException] {
            $locked = $true
        }
        if (!$locked) { throw 'PrivateTide is busy. Close the game and its installer.' }
        if (Get-Process -Name Darktide -ErrorAction SilentlyContinue) {
            throw 'Close Darktide before changing this preset.'
        }
    }
    $driver = [IO.Path]::Combine($PSScriptRoot, 'retro_install.py')
    & $python @flags $driver windows @arguments
    $result = $LASTEXITCODE
} finally {
    if ($locked) { $mutex.ReleaseMutex() }
    if ($mutex) { $mutex.Dispose() }
}
exit $result
