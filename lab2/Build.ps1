[CmdletBinding()]
param([int]$TimeoutMinutes = 120)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$src = $PSScriptRoot
$build = Join-Path $src 'build-release'
$bin = Join-Path $build 'bin'
$work = Join-Path $build 'manual'
$log = Join-Path $build 'build-log.txt'
$vk = 'C:\VulkanSDK\1.4.363.1'
$msvcRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC'
$sdkRoot = 'C:\Program Files (x86)\Windows Kits\10'
$deadline = (Get-Date).AddMinutes($TimeoutMinutes)

New-Item -ItemType Directory -Path $work,$bin,(Join-Path $bin 'shaders') -Force | Out-Null
function Log([string]$Message) {
    $line = '[{0:HH:mm:ss}] {1}' -f (Get-Date), $Message
    Add-Content -LiteralPath $log -Value $line -Encoding UTF8
    Write-Host $line
}
function Require([string[]]$Paths) {
    foreach ($p in $Paths) {
        if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return $false }
    }
    return $true
}
function Native([string]$Program, [string[]]$Arguments) {
    Log ("RUN: $Program " + ($Arguments -join ' '))
    $ErrorActionPreference = 'Continue'
    & $Program @Arguments 2>&1 | ForEach-Object {
        $line = $_.ToString()
        Add-Content -LiteralPath $log -Value $line -Encoding UTF8
        Write-Host $line
    }
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($code -ne 0) { throw "$Program exited with code $code" }
}

try {
    Log 'Waiting for installed x64 MSVC toolchain and Windows SDK.'
    $lastStatus = [DateTime]::MinValue
    do {
        $compiler = $null; $toolset = $null; $sdkVersion = $null
        foreach ($dir in @(Get-ChildItem -LiteralPath $msvcRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending)) {
            $dirPath = $dir.FullName
            foreach ($hostKind in @('Hostx64','Hostx86')) {
                $candidate = Join-Path $dir.FullName "bin\$hostKind\x64"
                if (Require @("$candidate\cl.exe","$candidate\link.exe","$candidate\c1xx.dll","$dirPath\include\vector","$dirPath\lib\x64\msvcrt.lib","$dirPath\lib\x64\msvcprt.lib","$dirPath\lib\x64\vcruntime.lib")) {
                    $compiler = $candidate
                    $toolset = $dir.FullName
                    break
                }
            }
            if ($compiler) { break }
        }
        foreach ($dir in @(Get-ChildItem -LiteralPath "$sdkRoot\Include" -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending)) {
            $v = $dir.Name
            if (Require @("$sdkRoot\Include\$v\ucrt\crtdbg.h","$sdkRoot\Include\$v\um\Windows.h","$sdkRoot\Include\$v\shared\winerror.h","$sdkRoot\Lib\$v\ucrt\x64\ucrt.lib","$sdkRoot\Lib\$v\um\x64\kernel32.lib","$sdkRoot\Lib\$v\um\x64\user32.lib","$sdkRoot\Lib\$v\um\x64\gdi32.lib","$sdkRoot\Lib\$v\um\x64\winspool.lib","$sdkRoot\Lib\$v\um\x64\shell32.lib","$sdkRoot\Lib\$v\um\x64\ole32.lib","$sdkRoot\Lib\$v\um\x64\oleaut32.lib","$sdkRoot\Lib\$v\um\x64\uuid.lib","$sdkRoot\Lib\$v\um\x64\comdlg32.lib","$sdkRoot\Lib\$v\um\x64\advapi32.lib")) {
                $sdkVersion = $v
                break
            }
        }
        if ($compiler -and $sdkVersion) { break }
        if (((Get-Date) - $lastStatus).TotalSeconds -ge 60) {
            Log "Waiting: compiler + x64 libraries = $([bool]$compiler); Windows SDK headers + x64 libraries = $([bool]$sdkVersion)."
            $lastStatus = Get-Date
        }
        if ((Get-Date) -ge $deadline) { throw 'Timed out waiting for installation. Finish the Visual Studio Installer then run Build.ps1 again.' }
        Start-Sleep -Seconds 15
    } while ($true)

    Log "Toolset: $toolset; SDK: $sdkVersion"
    $env:PATH = "$compiler;$vk\Bin;$env:PATH"
    $env:INCLUDE = "$toolset\include;$sdkRoot\Include\$sdkVersion\ucrt;$sdkRoot\Include\$sdkVersion\shared;$sdkRoot\Include\$sdkVersion\um;$sdkRoot\Include\$sdkVersion\winrt;$sdkRoot\Include\$sdkVersion\cppwinrt"
    $env:LIB = "$toolset\lib\x64;$sdkRoot\Lib\$sdkVersion\ucrt\x64;$sdkRoot\Lib\$sdkVersion\um\x64;$vk\Lib"
    $env:LIBPATH = "$toolset\lib\x64;$sdkRoot\UnionMetadata\$sdkVersion"
    $env:VULKAN_SDK = $vk
    $cl = "$compiler\cl.exe"
    $imgui = Join-Path $src 'deps\lib\cg_imgui.lib'
    $glfw = Join-Path $src 'deps\lib\glfw3.lib'
    if (-not (Require @($imgui,$glfw,"$vk\Lib\vulkan-1.lib","$vk\Bin\glslc.exe"))) {
        throw 'Required Vulkan SDK or cached GLFW/ImGui libraries are missing.'
    }

    foreach ($s in @('figure.vert','figure.frag')) {
        Native "$vk\Bin\glslc.exe" @('--target-env=vulkan1.0',"$src\shaders\$s",'-o',"$bin\shaders\$s.spv")
        Native "$vk\Bin\spirv-val.exe" @('--target-env','vulkan1.0',"$bin\shaders\$s.spv")
    }

    $flags = @('/nologo','/O2','/MD','/DNDEBUG','/DWIN32','/D_WINDOWS','/std:c++17','/EHsc','/utf-8','/DGLFW_INCLUDE_NONE','/DCG_VALIDATION=1',"/I$src\src","/I$src\deps\glfw\include","/I$src\deps\imgui","/I$src\deps\imgui\backends","/I$vk\Include")
    foreach ($f in @('scene','main')) {
        Native $cl ($flags + @('/c',"$src\src\$f.cpp","/Fo$work\$f.obj"))
    }
    $systemLibs = @('kernel32.lib','user32.lib','gdi32.lib','winspool.lib','shell32.lib','ole32.lib','oleaut32.lib','uuid.lib','comdlg32.lib','advapi32.lib')
    Native "$compiler\link.exe" (@('/nologo','/MACHINE:X64',"/OUT:$bin\CG_Lab2.exe","$work\scene.obj","$work\main.obj",$imgui,$glfw,"$vk\Lib\vulkan-1.lib") + $systemLibs)
    Log "BUILT: $bin\CG_Lab2.exe"

    Push-Location -LiteralPath $src
    try {
        Native "$bin\CG_Lab2.exe" @('--smoke')
        Log 'SUCCESS: smoke test rendered all four frames.'
    } finally {
        Pop-Location
    }
} catch {
    Log ("ERROR: " + $_.Exception.Message)
    exit 1
}
