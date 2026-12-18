# Лаба 2. Камера и освещение

Октаэдр освещается одним направленным источником по модели Блинна-Фонга. Камеру, свет и материал можно настроить в окне

## Сборка и запуск из корня проекта

Список инструментов есть в [общем README](../README.md#сборка-с-нуля)

```powershell
cmake -S .\lab2 -B .\lab2\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab2\build-cmake --config Release
.\lab2\build-cmake\bin\CG_Lab2.exe
```

Если уже есть локальная сборка с зависимостями

```powershell
.\lab2\Build.ps1
```
