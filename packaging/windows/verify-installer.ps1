param(
    [Parameter(Mandatory = $true)]
    [string] $Installer,
    [Parameter(Mandatory = $true)]
    [string] $WorkDirectory
)

$ErrorActionPreference = 'Stop'
$Installer = (Resolve-Path -LiteralPath $Installer).Path
$WorkDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WorkDirectory)
if (Test-Path -LiteralPath $WorkDirectory) { throw "Installer test directory already exists: $WorkDirectory" }
[void] [IO.Directory]::CreateDirectory($WorkDirectory)

function Assert-Checkout([string] $Parent, [string] $Name, [ValidateSet('clang', 'gcc')] [string] $Compiler) {
    $checkout = Join-Path $Parent $Name
    $preset = if ($Compiler -eq 'gcc') { 'mingw-release' } else { 'clang-release' }
    $cxx = if ($Compiler -eq 'gcc') { 'g++' } else { 'clang++' }
    $cacheFile = Join-Path $Parent "$Name-build/$preset/CMakeCache.txt"
    if (!(Test-Path -LiteralPath $cacheFile -PathType Leaf)) {
        throw "The installer did not configure $checkout"
    }
    $configuredSource = (Select-String -LiteralPath $cacheFile -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=').Line
    if ($configuredSource -ine "CMAKE_HOME_DIRECTORY:INTERNAL=$($checkout.Replace('\', '/'))") {
        throw "The build directory does not refer to $checkout"
    }
    $compilerPattern = '^CMAKE_CXX_COMPILER:[^=]+=.*[/\\]' + [Regex]::Escape("$cxx.exe") + '$'
    if (!(Select-String -LiteralPath $cacheFile -Pattern $compilerPattern)) {
        throw "The installer did not select MinGW-w64 $Compiler"
    }
    if ((git.exe -C $checkout rev-parse --is-shallow-repository) -cne 'true') {
        throw "The installer did not make a shallow clone at $checkout"
    }
}

function Get-InstallInventory {
    Get-ChildItem -LiteralPath $installRoot -File -Recurse |
        ForEach-Object { "$($_.FullName) $($_.Length) $($_.LastWriteTimeUtc.Ticks)" }
}

function Assert-RejectedArgument([string] $Option, [string] $Value, [string] $Diagnostic) {
    $errorLog = Join-Path $WorkDirectory 'invalid-argument.log'
    $arguments = '-NoProfile -NonInteractive -ExecutionPolicy Bypass ' +
        "-File `"$Installer`" $Option $Value"
    $process = Start-Process "$PSHOME/powershell.exe" -ArgumentList $arguments -NoNewWindow -Wait -PassThru `
        -RedirectStandardError $errorLog
    if ($process.ExitCode -ne 1 -or !(Select-String -LiteralPath $errorLog -SimpleMatch "zinstall: $Diagnostic")) {
        throw "The installer did not reject $Option $Value"
    }
}

$systemPath = "$env:SystemRoot\System32;$env:SystemRoot"
$savedPath = $env:PATH
$savedProgramFiles = $env:ProgramFiles
$savedLocalAppData = $env:LOCALAPPDATA
$env:ProgramFiles = Join-Path $WorkDirectory 'fixture Program Files'
$env:LOCALAPPDATA = Join-Path $WorkDirectory 'fixture LocalAppData'
$installRoot = $env:ProgramFiles
$env:PATH = $systemPath
Push-Location -LiteralPath $WorkDirectory
try {
    foreach ($tool in 'git', 'gcc', 'clang', 'cmake', 'ninja') {
        if (Get-Command "$tool.exe" -CommandType Application -ErrorAction SilentlyContinue) {
            throw "$tool is available before Windows onboarding"
        }
    }
    $usage = 'Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]'
    $help = & $Installer --help
    if ($LASTEXITCODE -or !($help -split '\r?\n' -ccontains $usage)) {
        throw 'The installer did not show usage for --help'
    }
    Assert-RejectedArgument '--compiler' 'msvc' 'compiler must be gcc or clang'
    Assert-RejectedArgument '--depth=0' '' 'depth must be a positive integer'
    if (Test-Path -LiteralPath (Join-Path $WorkDirectory z)) {
        throw 'An installer argument check created a checkout'
    }
    # The runner redirects input, so give the streamed installer the scope
    # explicitly. Keep the installer text itself unchanged.
    $installation = [ScriptBlock]::Create((Get-Content -Raw -LiteralPath $Installer))
    Invoke-Expression '& $installation --global'
    Assert-Checkout $WorkDirectory z clang
    foreach ($tool in 'git', 'clang', 'cmake', 'ninja') {
        $command = Get-Command "$tool.exe" -CommandType Application | Select-Object -First 1
        if ($tool -eq 'git' -and !$command.Source.StartsWith("$installRoot\", [StringComparison]::OrdinalIgnoreCase)) {
            $registered = foreach ($scope in 'HKCU:', 'HKLM:') {
                $path = Get-ItemPropertyValue -LiteralPath "$scope\Software\GitForWindows" -Name InstallPath -ErrorAction SilentlyContinue
                if ($path) { [IO.Path]::GetFullPath((Join-Path $path 'cmd/git.exe')) }
            }
            if ($command.Source -notin $registered) {
                throw 'Configuration failed to reuse the existing Git for Windows installation'
            }
            Write-Host "Piped Windows installer reused Git at $($command.Source)"
            continue
        }
        if (!$command.Source.StartsWith("$installRoot\", [StringComparison]::OrdinalIgnoreCase)) {
            throw "$tool did not come from the isolated system installation prefix"
        }
    }
    Write-Host 'Piped Windows installer configured a fresh clone using the explicit system scope'

    $inventory = @(Get-InstallInventory)
    $direct = Join-Path $WorkDirectory direct
    [void] [IO.Directory]::CreateDirectory($direct)
    Set-Location -LiteralPath $direct
    $env:PATH = $systemPath
    & $Installer --directory=downloaded --depth 1 --compiler clang --non-interactive
    if ($LASTEXITCODE) { throw 'The downloaded Windows installer failed' }
    Assert-Checkout $direct downloaded clang
    if (Compare-Object $inventory @(Get-InstallInventory)) {
        throw 'The installer changed the installed files'
    }
    Write-Host 'Downloaded Windows installer reused the existing installation'

    $env:PATH = $systemPath
    & $Installer --directory=explicit-gcc --compiler=gcc --global
    if ($LASTEXITCODE) { throw 'The Windows installer failed with GCC explicitly selected' }
    Assert-Checkout $direct explicit-gcc gcc
    Write-Host 'Downloaded Windows installer configured a fresh clone with GCC explicitly selected'
} finally {
    Pop-Location
    $env:PATH = $savedPath
    $env:ProgramFiles = $savedProgramFiles
    $env:LOCALAPPDATA = $savedLocalAppData
}
