# Builds bin\taa.dll and test\selftest.exe
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'C++ Build Tools not found' }
New-Item -ItemType Directory -Force "$root\bin", "$root\test", "$root\obj" | Out-Null
$bat = "$root\obj\build.cmd"
@"
@echo off
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
cd /d "$root\obj"
fxc /nologo /O3 /T vs_5_0 /E VS /Vn g_VS /Fh vs.h "$PSScriptRoot\taa.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T vs_5_0 /E VS_Mask /Vn g_VS_Mask /Fh vs_mask.h "$PSScriptRoot\taa.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E PS_Resolve /Vn g_PS_Resolve /Fh ps_resolve.h "$PSScriptRoot\taa.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E PS_Resolve /D AREA=1 /Vn g_PS_ResolveA /Fh ps_resolvea.h "$PSScriptRoot\taa.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E PS_Sharpen /Vn g_PS_Sharpen /Fh ps_sharpen.h "$PSScriptRoot\taa.hlsl" >nul || exit /b 1
fxc /nologo /O3 /T ps_5_0 /E PS_Measure /Vn g_PS_Measure /Fh ps_measure.h "$PSScriptRoot\taa.hlsl" >nul || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /LD "$PSScriptRoot\plugin.cpp" /Fe:"$root\bin\XPTAA.xpl" /link /IMPLIB:"$root\obj\plugin.lib" advapi32.lib opengl32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /LD "$PSScriptRoot\fakexplm.cpp" /Fe:"$root\test\XPLM_64.dll" /link /IMPLIB:"$root\obj\fake.lib" opengl32.lib gdi32.lib user32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /LD /I "$root\include" "$PSScriptRoot\fakeruntime.cpp" /Fe:"$root\test\order\fakeruntime.dll" /link /IMPLIB:"$root\obj\fr.lib" || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /I "$root\include" "$PSScriptRoot\ordertest.cpp" /Fe:"$root\test\order\ordertest.exe" || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /I "$root\include" "$PSScriptRoot\plugintest.cpp" /Fe:"$root\test\plugintest.exe" /link advapi32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /LD /I "$root\include" /I "$root\obj" "$PSScriptRoot\layer.cpp" /Fe:"$root\bin\taa.dll" /link /IMPLIB:"$root\obj\taa.lib" d3d11.lib dxguid.lib user32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /D_CRT_SECURE_NO_WARNINGS /I "$root\include" "$PSScriptRoot\selftest.cpp" /Fe:"$root\test\selftest.exe" /link d3d11.lib || exit /b 1
"@ | Set-Content -Encoding ascii $bat
& cmd.exe /c $bat
if ($LASTEXITCODE) { throw "build failed ($LASTEXITCODE)" }
