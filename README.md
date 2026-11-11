# КГ, лабораторная №1 — вариант 5 (сфера), оценка 3

Стартовый код преподавателя: [vladeemerr/vulkan-starter-app](https://github.com/vladeemerr/vulkan-starter-app).  
Писать нужно в `source/application.hpp` / `source/application.cpp`.

На тройку: одна UV-сфера (~117 вершин), перспективная и ортографическая проекция, трансформы в ImGui. Без анимации по траектории, ColorEdit, процедурных цветов вершин и второго объекта.

## Сборка

Нужны **Vulkan SDK**, **CMake 3.20+**, **Visual Studio 2022**, **Git**.

```bat
cd C:\Users\ewqazxcds\Desktop\CG_labs
git clone --depth 1 https://github.com/vladeemerr/vulkan-starter-app.git vulkan-starter-app

copy /Y lab1\application.cpp vulkan-starter-app\source\application.cpp
copy /Y lab1\shader.vert vulkan-starter-app\shaders\shader.vert
copy /Y lab1\shader.frag vulkan-starter-app\shaders\shader.frag
copy /Y lab1\CMakeLists.txt vulkan-starter-app\CMakeLists.txt
```

Дальше:

```bat
cd vulkan-starter-app
cmake --preset msvc-debug
cmake --build build-debug --config Debug --parallel
```

Запускать **из корня** `vulkan-starter-app` (иначе не найдутся шейдеры):

```bat
cd C:\Users\ewqazxcds\Desktop\CG_labs\vulkan-starter-app
.\build-debug\Debug\vulkan-starter-app.exe
```

В ImGui: проекция, позиция / поворот / масштаб, камера.
