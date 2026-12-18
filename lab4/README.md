# Лаба 4. Тени

Октаэдр отбрасывает тень на пол. Карта теней строится каждый кадр с помощью Vulkan Dynamic Rendering

## Сборка и запуск из корня проекта

Список инструментов есть в [общем README](../README.md#сборка-с-нуля)

```powershell
cmake -S .\lab4 -B .\lab4\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab4\build-cmake --config Release
.\lab4\build-cmake\bin\CG_Lab4.exe
```

Если уже есть локальная сборка с зависимостями

```powershell
.\lab4\Build.ps1
```
