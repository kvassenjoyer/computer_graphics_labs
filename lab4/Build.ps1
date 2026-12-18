# Пересборка четвёртой лабораторной имеющимся MSVC/Windows SDK/Vulkan SDK.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$src = $PSScriptRoot
$build = Join-Path $src 'build-release'
$bin = Join-Path $build 'bin'
$work = Join-Path $build 'manual'
$deps = Join-Path $src 'deps'
$msvcRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC'
$sdkRoot = 'C:\Program Files (x86)\Windows Kits\10'
$vc = Get-ChildItem -LiteralPath $msvcRoot -Directory | Sort-Object Name -Descending | Where-Object {Test-Path (Join-Path $_.FullName 'bin\Hostx64\x64\cl.exe')} | Select-Object -First 1
$sdk = Get-ChildItem -LiteralPath "$sdkRoot\Include" -Directory | Sort-Object Name -Descending | Where-Object {(Test-Path (Join-Path $_.FullName 'um\wincodec.h')) -and (Test-Path "$sdkRoot\Lib\$($_.Name)\um\x64\windowscodecs.lib")} | Select-Object -First 1
if(-not $vc -or -not $sdk){throw 'MSVC or Windows SDK not found.'}
$vk = $env:VULKAN_SDK
if(-not $vk -or -not (Test-Path "$vk\Bin\glslc.exe")){
    $vk = (Get-ChildItem 'C:\VulkanSDK' -Directory | Sort-Object Name -Descending | Where-Object {Test-Path (Join-Path $_.FullName 'Bin\glslc.exe')} | Select-Object -First 1).FullName
}
if(-not $vk){throw 'Vulkan SDK not found.'}
$v=$sdk.Name
$toolset=$vc.FullName
$compiler=Join-Path $toolset 'bin\Hostx64\x64'
$env:VULKAN_SDK=$vk
$env:PATH="$compiler;$vk\Bin;$env:PATH"
$env:INCLUDE="$toolset\include;$sdkRoot\Include\$v\ucrt;$sdkRoot\Include\$v\shared;$sdkRoot\Include\$v\um;$sdkRoot\Include\$v\winrt"
$env:LIB="$toolset\lib\x64;$sdkRoot\Lib\$v\ucrt\x64;$sdkRoot\Lib\$v\um\x64;$vk\Lib"
$cl=Join-Path $compiler 'cl.exe'
$link=Join-Path $compiler 'link.exe'
New-Item -ItemType Directory -Path $work,$bin,(Join-Path $bin 'shaders'),(Join-Path $bin 'assets') -Force | Out-Null
# Любая ошибка компиляции, теста или линковки останавливает сборку.
function Native([string]$program,[string[]]$arguments){
    & $program @arguments
    if($LASTEXITCODE -ne 0){throw "$program failed: $LASTEXITCODE"}
}
# Компилируем шейдеры и проверяем SPIR-V.
foreach($shader in 'figure.vert','figure.frag','shadow.vert'){
    Native "$vk\Bin\glslc.exe" @('--target-env=vulkan1.3',"$src\shaders\$shader",'-o',"$bin\shaders\$shader.spv")
    Native "$vk\Bin\spirv-val.exe" @('--target-env','vulkan1.3',"$bin\shaders\$shader.spv")
}
Copy-Item -LiteralPath "$src\assets\albedo.png" -Destination "$bin\assets\albedo.png" -Force
# Компилируем геометрию, декодер изображения и Vulkan-приложение
$flags=@('/nologo','/O2','/MD','/DNDEBUG','/DWIN32','/D_WINDOWS','/std:c++17','/EHsc','/utf-8','/DGLFW_INCLUDE_NONE','/DCG_VALIDATION=1',"/I$src\src","/I$deps\glfw\include","/I$deps\imgui","/I$deps\imgui\backends","/I$vk\Include")
foreach($f in 'scene','texture','main'){
    Native $cl ($flags+@('/c',"$src\src\$f.cpp","/Fo$work\$f.obj"))
}
$system=@('kernel32.lib','user32.lib','gdi32.lib','winspool.lib','shell32.lib','ole32.lib','oleaut32.lib','uuid.lib','comdlg32.lib','advapi32.lib','windowscodecs.lib')
# Собираем исполняемый файл с имеющимися библиотеками GLFW, Dear ImGui и Vulkan.
Native $link (@('/nologo','/MACHINE:X64',"/OUT:$bin\CG_Lab4.exe","$work\main.obj","$work\scene.obj","$work\texture.obj","$deps\lib\cg_imgui.lib","$deps\lib\glfw3.lib","$vk\Lib\vulkan-1.lib")+$system)
Write-Host "Built: $bin\CG_Lab4.exe"
# Проверяем настоящий рендер при запуске exe напрямую.
Native "$bin\CG_Lab4.exe" @('--smoke')
