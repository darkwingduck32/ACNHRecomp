param(
    [Parameter(Mandatory = $true)][string]$Viewer,
    [Parameter(Mandatory = $true)][string]$Snapshot
)

$ErrorActionPreference = 'Stop'
$viewerPath = (Resolve-Path -LiteralPath $Viewer).Path
$snapshotPath = (Resolve-Path -LiteralPath $Snapshot).Path

Add-Type @'
using System;
using System.Runtime.InteropServices;

public static class NativeSceneWindowTest {
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y,
                                           int width, int height, uint flags);
    [DllImport("user32.dll")]
    public static extern bool ShowWindowAsync(IntPtr window, int mode);
    [DllImport("user32.dll")]
    public static extern bool IsIconic(IntPtr window);
}
'@

function Start-Viewer([string]$arguments) {
    $start = New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName = $viewerPath
    $start.Arguments = ('"{0}" {1}' -f $snapshotPath, $arguments)
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $child = [System.Diagnostics.Process]::Start($start)
    return @{
        Child = $child
        Output = $child.StandardOutput.ReadToEndAsync()
        Errors = $child.StandardError.ReadToEndAsync()
    }
}

function Finish-Viewer($run) {
    if (-not $run.Child.WaitForExit(15000)) { throw 'Viewer did not exit within 15 seconds' }
    $stderr = $run.Errors.Result
    $stdout = $run.Output.Result
    if ($run.Child.ExitCode -ne 0 -or "$stdout`n$stderr" -match 'Validation Error|VUID-') {
        throw "Viewer failed (exit $($run.Child.ExitCode))`n$stdout`n$stderr"
    }
    return $stdout
}

$bounded = Start-Viewer '--frames 12'
try {
    $output = Finish-Viewer $bounded
    if ($output -notmatch '(?m)^presented_frames=12\r?$') { throw "Incorrect frame limit`n$output" }
} finally {
    if (-not $bounded.Child.HasExited) { $bounded.Child.Kill() }
    $bounded.Child.Dispose()
}

$interactive = Start-Viewer ''
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    do {
        if ($interactive.Child.HasExited) { throw $interactive.Errors.Result }
        $interactive.Child.Refresh()
        $window = $interactive.Child.MainWindowHandle
        if ($window -eq [IntPtr]::Zero) { Start-Sleep -Milliseconds 40 }
    } while ($window -eq [IntPtr]::Zero -and [DateTime]::UtcNow -lt $deadline)
    if ($window -eq [IntPtr]::Zero) { throw 'Viewer did not create a window' }

    Start-Sleep -Milliseconds 700
    if (-not [NativeSceneWindowTest]::SetWindowPos($window, [IntPtr]::Zero, 0, 0, 821, 506, 0x16)) {
        throw 'Viewer window resize failed'
    }
    Start-Sleep -Milliseconds 500
    [void][NativeSceneWindowTest]::ShowWindowAsync($window, 6)
    Start-Sleep -Milliseconds 500
    if (-not [NativeSceneWindowTest]::IsIconic($window)) { throw 'Viewer did not minimize' }
    [void][NativeSceneWindowTest]::ShowWindowAsync($window, 9)
    Start-Sleep -Milliseconds 500
    if ([NativeSceneWindowTest]::IsIconic($window)) { throw 'Viewer did not restore' }
    if (-not $interactive.Child.CloseMainWindow()) { throw 'Could not close viewer' }
    $output = Finish-Viewer $interactive
    if (([regex]::Matches($output, '(?m)^swapchain=')).Count -lt 2 -or
        $output -notmatch '(?m)^presented_frames=[1-9][0-9]*\r?$') {
        throw "Viewer did not present and rebuild its swapchain`n$output"
    }
} finally {
    if (-not $interactive.Child.HasExited) { $interactive.Child.Kill() }
    $interactive.Child.Dispose()
}

Write-Output 'Viewer presented 12 bounded frames and passed resize, minimize, restore and close.'
