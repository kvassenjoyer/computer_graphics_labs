# Компьютерная графика

Четыре лабы на C++ и Vulkan, вариант 2 с октаэдром

- [Лаба 1](lab1/) - проекции и преобразования
- [Лаба 2](lab2/) - камера и освещение
- [Лаба 3](lab3/) - текстуры
- [Лаба 4](lab4/) - тени

В папках лаб есть команды запуска после сборки

## Сборка с нуля

Нужны Visual Studio 2026 с инструментами C++ и Windows SDK, Vulkan SDK с `glslc`, CMake 4.2+ и Git. Для четвёртой лабы нужен Vulkan 1.3

Выполняй команды для нужной лабы из корня проекта в PowerShell. При первой сборке CMake скачает GLFW и Dear ImGui с GitHub

### Лаба 1

```powershell
cmake -S .\lab1 -B .\lab1\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab1\build-cmake --config Release
```

### Лаба 2

```powershell
cmake -S .\lab2 -B .\lab2\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab2\build-cmake --config Release
```

### Лаба 3

```powershell
cmake -S .\lab3 -B .\lab3\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab3\build-cmake --config Release
```

### Лаба 4

```powershell
cmake -S .\lab4 -B .\lab4\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab4\build-cmake --config Release
```
