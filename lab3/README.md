# Лаба 3. Текстурирование

На грани октаэдра накладывается PNG-текстура. Чтобы заменить её, обнови файл [assets/albedo.png](assets/albedo.png) и пересобери лабу

## Сборка и запуск из корня проекта

Список инструментов есть в [общем README](../README.md#сборка-с-нуля)

```powershell
cmake -S .\lab3 -B .\lab3\build-cmake -G "Visual Studio 18 2026" -A x64
cmake --build .\lab3\build-cmake --config Release
.\lab3\build-cmake\bin\CG_Lab3.exe
```

Если уже есть локальная сборка с зависимостями

```powershell
.\lab3\Build.ps1
```
