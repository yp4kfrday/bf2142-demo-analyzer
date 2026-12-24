# BF2142 Demo Analyzer (v2.0)

Внутренний DX9-оверлей для разбора записей **BattleRecorder** в Battlefield 2142 v1.51.
Сборка работает строго внутри демки (`DemoActive == true`): вне реплея все функции принудительно отключены.

> **Важно:** перед заходом на онлайн-серверы удаляйте `dinput8.dll` из папки с игрой (или держите отдельную копию BF2142 для демок).

## Установка и запуск

1. Скопируйте `dinput8.dll` и `bf2142_internal_shared.dll` в папку с `BF2142.exe`.
2. Запустите игру и откройте демку в **BattleRecorder**.
3. Инжектор не нужен — оверлей подгрузится автоматически при старте.

## Горячие клавиши

| Клавиша         | Действие                                                     |
| --------------- | ------------------------------------------------------------ |
| `F1`            | Показать / скрыть справку                                    |
| `Tab`           | Таблица игроков и переключение камеры                        |
| `PgUp` / `PgDn` | Следующий / предыдущий живой игрок                           |
| `F3`            | График телеметрии аима (`SNAP` / `LOCK` / `KILL`)            |
| `F4`            | Visibility ESP (скелет и боксы с проверкой стен)             |
| `F5`            | Радар (`All` / `View` / `Off`) + конусы взгляда и кольца UAV |
| `F6`            | Вид от 1-го лица (POV) + зум оптики                          |
| `[` / `]`       | Смещение POV-камеры вперёд                                   |
| `F7`            | Лазер цели (`Beam` / `Dot` / `Off`)                          |
| `F8` / `F9`     | Длина лазера (- / + 10 м)                                    |
| `F11`           | Сброс статистики `AimAnalyzer` и отметка в `aim_log.txt`     |
| `Insert`        | Скрыть / показать верхний HUD                                |
| `End`           | Безопасная выгрузка DLL                                      |

## Логи

Рядом с игрой автоматически пишется `aim_log.txt` со всеми событиями `[SNAP]`, `[LOCK]` и `[KILL]` (с метками `[VISIBLE]` / `[BEHIND WALL]`).

## Сборка из исходников (32-bit x86)

Для сборки требуется **CMake 3.20+** и 32-битный x86 C++17 тулчейн (**LLVM-MinGW `i686-w64-mingw32`** или **MSVC Win32**). Зависимости (**MinHook** и **Dear ImGui**) подтягиваются автоматически через `FetchContent` (либо берутся локально из `cpp/third_party/`).

```powershell
cmake -S cpp -B cpp/build -G Ninja `
  -DCMAKE_C_COMPILER=i686-w64-mingw32-clang `
  -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ `
  -DCMAKE_BUILD_TYPE=Release

cmake --build cpp/build -j 8
ctest --test-dir cpp/build --output-on-failure
```

Unit-тесты (`test_math3d`, `test_aim_analyzer`) запускаются автономно через `CTest` без `BF2142.exe` и DirectX 9.

CMake автоматически генерирует `cpp/build/compile_commands.json` (`CMAKE_EXPORT_COMPILE_COMMANDS ON`) для корректной работы IntelliSense / clangd и собирает в корень проекта 4 бинарника:

- `bf2142_internal.dll` — полная версия анализатора для разработки
- `bf2142_internal_shared.dll` — облегчённая `DEMO_ONLY_BUILD`-версия для админов
- `dinput8.dll` — прокси-загрузчик для `bf2142_internal_shared.dll`
- `bf2142_injector.exe` — консольный загрузчик DLL для разработки

## Участие в разработке и лицензия

См. [CONTRIBUTING.md](CONTRIBUTING.md) для правил форков/PR и [LICENSE](LICENSE) (MIT).
