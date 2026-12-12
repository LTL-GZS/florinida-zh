@echo off
setlocal
cd /d "%~dp0.."
if not exist out\hud-obj mkdir out\hud-obj
set OPT=/nologo /O2 /MT /DNDEBUG /DNOMINMAX /DUNICODE /D_UNICODE /Irenderer\src /Irenderer\sdk\include /Irenderer\imgui /Irenderer\imgui\backends /Irenderer\minhook\include
cl %OPT% /c renderer\minhook\src\*.c renderer\minhook\src\hde\hde64.c /Foout\hud-obj\ || exit /b 1
cl %OPT% /std:c++17 /EHsc /utf-8 /c renderer\bridge.cpp renderer\src\core\*.cpp renderer\src\engine\draw.cpp renderer\imgui\*.cpp renderer\imgui\backends\imgui_impl_dx12.cpp /Foout\hud-obj\ || exit /b 1
set LIBS=d3d12.lib dxgi.lib dxguid.lib d3dcompiler.lib user32.lib gdi32.lib dwmapi.lib
link /nologo /DLL /Brepro "/OUT:out\FlorinidaHud.renderer" out\hud-obj\*.obj %LIBS% || exit /b 1
cl %OPT% /std:c++17 /EHsc /utf-8 renderer\tests\warp_test.cpp /Foout\ /Feout\hud-test.exe /link out\hud-obj\*.obj %LIBS% || exit /b 1
