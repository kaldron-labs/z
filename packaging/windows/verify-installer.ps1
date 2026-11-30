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
    $cacheFile = Join-Path $checkout "build/$preset/CMakeCache.txt"
    if (!(Test-Path -LiteralPath $cacheFile -PathType Leaf)) {
        throw "The installer did not configure $checkout"
    }
    if (!(Select-String -LiteralPath $cacheFile -Pattern '^Z_COMPONENTS:STRING=all$')) {
        throw "The installer did not select all components in $checkout"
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

function Get-InstallInventory([string] $Checkout) {
    Get-ChildItem -LiteralPath (Join-Path $Checkout deps) -File -Recurse |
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
    Assert-RejectedArgument '--scope' 'invalid' 'scope must be system, user, or local'
    Assert-RejectedArgument '--global' '' 'unknown option: --global'
    Assert-RejectedArgument '-g' '' 'unknown option: -g'
    if (Test-Path -LiteralPath (Join-Path $WorkDirectory z)) {
        throw 'An installer argument check created a checkout'
    }
    $installation = [ScriptBlock]::Create((Get-Content -Raw -LiteralPath $Installer))
    Invoke-Expression '& $installation --non-interactive'
    Assert-Checkout $WorkDirectory z clang
    $checkout = Join-Path $WorkDirectory z
    foreach ($tool in 'clang', 'cmake', 'ninja') {
        $command = Get-Command "$tool.exe" -CommandType Application | Select-Object -First 1
        $prefix = Join-Path $checkout deps
        if (!$command.Source.StartsWith("$prefix\", [StringComparison]::OrdinalIgnoreCase)) {
            throw "$tool did not come from the checkout dependency prefix"
        }
    }
    Write-Host 'Piped Windows installer configured a fresh clone using the default local scope'

    $inventory = @(Get-InstallInventory $checkout)
    $marker = Join-Path $checkout 'local-marker'
    [void] (New-Item -ItemType File -Path $marker)
    $env:PATH = $systemPath
    Invoke-Expression '& $installation --non-interactive'
    if ($LASTEXITCODE) { throw 'Updating the existing checkout failed' }
    Assert-Checkout $WorkDirectory z clang
    if (!(Test-Path -LiteralPath $marker)) { throw 'Updating the checkout removed a local file' }
    if (Compare-Object $inventory @(Get-InstallInventory $checkout)) {
        throw 'Reconfiguration changed the installed dependency files'
    }

    $env:PATH = $systemPath
    & $Installer --directory=downloaded --depth 1 --compiler gcc --scope=local --non-interactive
    if ($LASTEXITCODE) { throw 'The downloaded Windows installer failed with GCC explicitly selected' }
    Assert-Checkout $WorkDirectory downloaded gcc
    Write-Host 'Downloaded Windows installer configured a fresh clone with GCC explicitly selected'

} finally {
    Pop-Location
    $env:PATH = $savedPath
    $env:ProgramFiles = $savedProgramFiles
    $env:LOCALAPPDATA = $savedLocalAppData
}
