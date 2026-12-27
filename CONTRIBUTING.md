# Contributing to Folio-Sketch

Thanks for your interest. Bug reports and pull requests are welcome.

## Before your first pull request

Folio-Sketch is licensed under the AGPL version 3, with an attribution term (see
[NOTICE](NOTICE)), and commercial licenses are also sold for closed-source use. To make
that possible, every contributor must agree to the
[Contributor License Agreement](CLA.md). You keep ownership of your work. Agree by
ticking the box in the pull request description.

## Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The first configure downloads libtess2, so it needs a network connection.

Android inspector (needs the Android SDK and a JDK):

```sh
inspectorV2.0/android/gradlew -p inspector/android assembleDebug
```

If you edit a shader in `folio_backends/sdl_gpu/shaders/`, run `generate.py` there. It
needs `glslc` and SDL_shadercross's `shadercross`.

## Pull requests

- Follow the code style in [STYLE.md](STYLE.md).
- Open an issue first for a large change, so the direction can be agreed.
- Keep each pull request to one topic.
- Add a test in `test/` for a bug fix or a new behaviour.
- A new drawing feature must work in both the OpenGL and SDL_GPU renderers.
- Don't commit build output, IDE files, local paths or keys.
- If you include or adapt someone else's code or designs, say where they came from and
  under which license.

## Reporting bugs

Say what you did, what you expected and what happened, with your platform. For a drawing
bug, a screenshot and the stroke report from the inspector's Stroke Data tab help a lot.
