# Prezent Native C ABI Plugin SDK (v1)

Prezent exposes a lightweight, stable, Apache-2.0 **C ABI Plugin SDK** (`core/include/prezent/prezent_plugin_sdk.h`) so third-party developers, churches, and broadcast engineers can build native plugins in **C, C++, Rust, Zig, or Swift** with zero GPL restrictions and zero ABI fragility.

## Required Exports

Compile your plugin as a shared library (`.dylib` on macOS, `.dll` on Windows, `.so` on Linux) exporting these four `extern "C"` symbols:

| Symbol | Purpose |
| :--- | :--- |
| `const PrezentPluginDescriptor* prezent_plugin_describe(void)` | Returns plugin metadata and `PREZENT_PLUGIN_API_VERSION` (`1`). |
| `int32_t prezent_plugin_init(const PrezentPluginHostApi* host)` | Stores the host callback vtable (`log_info`, `trigger_macro`, `push_live_caption`). Return `0` on success. |
| `void prezent_plugin_on_event(const PrezentPluginEvent* event)` | Receives live show events (`PREZENT_PLUGIN_EVENT_SLIDE_CHANGED`, `LOOK_CHANGED`, etc.) outside engine locks so callbacks never deadlock. |
| `void prezent_plugin_shutdown(void)` | Cleanly releases plugin resources prior to library unload. |

## Reference Sample Plugin

See [`examples/sample_plugin/hello_plugin.cpp`](../examples/sample_plugin/hello_plugin.cpp) for a complete, ready-to-build plugin that listens to live slide transitions and echoes formatted text into Prezent's Live Captions pipeline.

### Building a Standalone Plugin

```bash
# macOS
clang++ -std=c++20 -shared -fPIC -Icore/include examples/sample_plugin/hello_plugin.cpp -o libmy_plugin.dylib

# Windows (MSVC Developer Command Prompt)
cl /std:c++20 /LD /Icore\include examples\sample_plugin\hello_plugin.cpp /Fe:my_plugin.dll
```

Load any plugin at runtime via the **Production → Load Plugin…** button in the operator UI or programmatically with `prezent_load_plugin(engine, path)`.
