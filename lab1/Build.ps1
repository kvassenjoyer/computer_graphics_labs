[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$source = $PSScriptRoot
$build = Join-Path $source 'build-validated'
$bin = Join-Path $build 'bin'
$work = Join-Path $build 'manual'
$msvcRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC'
$sdkRoot = 'C:\Program Files (x86)\Windows Kits\10'

$msvc = Get-ChildItem -LiteralPath $msvcRoot -Directory |
    Sort-Object Name -Descending |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'bin\Hostx64\x64\cl.exe') } |
    Select-Object -First 1
$sdk = Get-ChildItem -LiteralPath "$sdkRoot\Include" -Directory |
    Sort-Object Name -Descending |
    Where-Object {
        (Test-Path -LiteralPath "$sdkRoot\Include\$($_.Name)\um\Windows.h") -and
        (Test-Path -LiteralPath "$sdkRoot\Lib\$($_.Name)\um\x64\kernel32.lib")
    } |
    Select-Object -First 1

$vk = $env:VULKAN_SDK
if (-not $vk -or -not (Test-Path -LiteralPath "$vk\Bin\glslc.exe")) {
    $vk = (Get-ChildItem -LiteralPath 'C:\VulkanSDK' -Directory |
        Sort-Object Name -Descending |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'Bin\glslc.exe') } |
        Select-Object -First 1).FullName
}
if (-not $msvc -or -not $sdk -or -not $vk) {
    throw 'MSVC, Windows SDK or Vulkan SDK was not found.'
}

$imgui = Join-Path $build 'cg_imgui.lib'
$glfw = Join-Path $build '_deps\glfw-build\src\glfw3.lib'
foreach ($file in $imgui, $glfw, "$vk\Lib\vulkan-1.lib") {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "Missing build dependency: $file"
    }
}

$toolset = $msvc.FullName
$sdkVersion = $sdk.Name
$compiler = Join-Path $toolset 'bin\Hostx64\x64'
$env:PATH = "$compiler;$vk\Bin;$env:PATH"
$env:INCLUDE = "$toolset\include;$sdkRoot\Include\$sdkVersion\ucrt;$sdkRoot\Include\$sdkVersion\shared;$sdkRoot\Include\$sdkVersion\um"
$env:LIB = "$toolset\lib\x64;$sdkRoot\Lib\$sdkVersion\ucrt\x64;$sdkRoot\Lib\$sdkVersion\um\x64;$vk\Lib"

New-Item -ItemType Directory -Path $work, (Join-Path $work 'shaders'), (Join-Path $bin 'shaders') -Force | Out-Null

function Invoke-Compiler([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program exited with code $LASTEXITCODE"
    }
}

# Сначала собираем приложение во временный файл внутри папки сборки.
$flags = @(
    '/nologo', '/O2', '/MD', '/DNDEBUG', '/std:c++17', '/EHsc', '/utf-8',
    '/DGLFW_INCLUDE_NONE', '/DCG_VALIDATION=1',
    "/I$source\src", "/I$source\build-deps\glfw\include",
    "/I$source\build-deps\imgui", "/I$source\build-deps\imgui\backends", "/I$vk\Include"
)
foreach ($unit in 'scene', 'main') {
    Invoke-Compiler "$compiler\cl.exe" ($flags + @('/c', "$source\src\$unit.cpp", "/Fo$work\$unit.obj"))
}

$system = @(
    'kernel32.lib', 'user32.lib', 'gdi32.lib', 'winspool.lib', 'shell32.lib',
    'ole32.lib', 'oleaut32.lib', 'uuid.lib', 'comdlg32.lib', 'advapi32.lib'
)
Invoke-Compiler "$compiler\link.exe" (@(
    '/nologo', '/MACHINE:X64', "/OUT:$work\CG_Lab1.exe",
    "$work\main.obj", "$work\scene.obj", $imgui, $glfw, "$vk\Lib\vulkan-1.lib"
) + $system)

# Публикуем исполняемый файл только после успешной сборки шейдеров.
foreach ($shader in 'figure.vert', 'figure.frag') {
    Invoke-Compiler "$vk\Bin\glslc.exe" @(
        '--target-env=vulkan1.0', "$source\shaders\$shader", '-o', "$work\shaders\$shader.spv"
    )
}
Copy-Item -LiteralPath "$work\CG_Lab1.exe" -Destination "$bin\CG_Lab1.exe" -Force
foreach ($shader in 'figure.vert', 'figure.frag') {
    Copy-Item -LiteralPath "$work\shaders\$shader.spv" -Destination "$bin\shaders\$shader.spv" -Force
}
Write-Host "Built: $bin\CG_Lab1.exe"