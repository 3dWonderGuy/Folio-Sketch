# Folio-Sketch code style

We follow the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html),
with the exceptions below. `.clang-format` in the repository root applies the layout.

## Our exceptions

| Topic | Google | Folio-Sketch |
|---|---|---|
| Class order | `public`, `protected`, `private` | **`private` first**, so the data is read before the functions that use it |
| Line length | 80 | 100 |
| Member names | `name_` | `m_name` |
| Function names | `DoThing()`, accessors `name()` | `DoThing()`, accessors `GetName()` |
| File names | `.h`, `.cc` | `.hpp`, `.cpp` |

## References and pointers

| The argument is | Pass it as |
|---|---|
| Required and small (numbers, enums, colours, points) | value |
| Required and larger, only read | `const T&` |
| Required and modified | `T&` |
| A read-only run of items | `std::span<const T>` |
| Optional | pointer, documented as "may be null" |

Return results as return values. An output parameter is for reusing a caller's buffer in code
that runs for every pen sample, and its name starts with `out`. Don't store references as
members of types that are copied or moved.

## Keep it readable

Prefer the plain way over a clever one. Use a less familiar C++ feature only when it does
something the plain way can't, and say what that is in a comment.

## Comments

Write for someone who has never seen the code.

- Each file starts with what it does and where it sits in the path of a stroke.
- Each public type and function has a `//` comment. State units (mm, seconds, radians).
- When a function returns a reference, span or pointer, say when it stops being valid.
- Comment why, not what. If the code needs a paragraph to follow, simplify the code first.

## Files

- Include guards named after the path: `FOLIO_CORE_INK_STROKE_DATA_HPP_` for
  `src/core/ink_stroke_data.hpp`.
- Include order: the file's own header, C headers, C++ standard library, other libraries,
  then this project, each group separated by a blank line.
- Paths are written from `src/`.

## Before you commit

Run the tests with `ctest`. They include `folio_golden_tests`, which fails if library output
changes. Record new values only when a change in output is intended.
