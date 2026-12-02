## Summary
Describe the changes and link any related issues (`Closes #...`).

## Checklist
- [ ] C++20 core & tests pass (`cmake --build build && ctest --test-dir build --output-on-failure`)
- [ ] macOS Swift app builds cleanly (`swift build --package-path apps/macos`)
- [ ] C# `[LibraryImport]` interop tests pass (`dotnet run --project apps/windows/Prezent.CoreInterop.Tests/Prezent.CoreInterop.Tests.csproj`)
- [ ] No GPL dependencies, proprietary SDK binaries, or copyrighted Bible texts added
- [ ] Compatible with both **Studio Mode** and **Classic Mode** (if UI-facing)
