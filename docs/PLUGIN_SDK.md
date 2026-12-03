# Prezent Native C ABI Plugin SDK (v1)

Prezent exposes a lightweight, stable, Apache-2.0 **C ABI Plugin SDK** (`core/include/prezent/prezent_plugin_sdk.h`) so third-party developers, churches, and broadcast engineers can build native plugins in **C, C++, Rust, Zig, or Swift** with zero GPL restrictions and zero ABI fragility.

## Required Exports

Compile your plugin as a shared library (`.dylib` on macOS, `.dll` on Windows, `.so` on Linux) exporting these four `extern "C"` symbols:

| Symbol | Purpose |
| :--- | :--- |
| `const PrezentPluginDescriptor* prezent_plugin_describe(void)` | Returns plugin metadata and `PREZENT_PLUGIN_API_VERSION` (`1`). |
| `int32_t prezent_plugin_init(const PrezentPluginHostApi* host)` | Stores the host callback vtable (`log_info`, `trigger_macro`, `push_live_caption`). Return `0` on success. |
| `void prezent_plugin_on_event(const PrezentPluginEvent* event)` | Receives live show events (`PREZENT_PLUGIN_EVENT_SLIDE_CHANGED`, `LOOK_CHANGED`, etc.) outside engine locks so callbacks never deadlock. |
| `void prezent_plugin_shutdown(void)` | Stops the plugin's own threads and releases its resources. The library itself stays loaded. |

## Rules Every Plugin Must Follow

A plugin runs inside the process that drives the projector. A crash or hang in a plugin is a crash or hang on screen.

### Lifetime

- The `PrezentPluginHostApi*` passed to `prezent_plugin_init`, and the table it points to, stay valid and unchanged **from that call until `prezent_plugin_shutdown` returns**. You may keep the pointer or copy the struct. Use neither after shutdown.
- **The plugin library is never unloaded.** Prezent does not call `dlclose` / `FreeLibrary`, not after shutdown and not after a failed init: unmapping code that a plugin thread may still be executing crashes the host. Your code and globals live until the process exits, and `prezent_plugin_init` may be called again in the same process after a shutdown, so reset your state in `init`, not in static initializers.
- A `PrezentPluginEvent` and the strings inside it are valid only during the `prezent_plugin_on_event` call. Copy what you need.

### Threads

- `prezent_plugin_on_event` is called from the **UI thread** and from the **MIDI input thread**, possibly **at the same time**. It must be thread-safe.
- It is called synchronously while a slide goes live. Return quickly; do network or disk work on a thread of your own.
- Host API functions (`log_info`, `trigger_macro`, `push_live_caption`) may be called from any thread, including your own. Stop and join your threads in `prezent_plugin_shutdown`.

### Re-entrancy

- The host holds none of its locks while it calls the plugin, so calling the host API from `init`, `on_event` or `shutdown` is allowed.
- A host API call can itself produce events (`trigger_macro` may change the slide). Those are delivered re-entrantly, on the same thread, before the host call returns. Do not hold a non-recursive lock of your own across a host API call, and do not answer every event with a call that produces another event.

### Errors

- **No exception may leave a plugin function.** Catch everything at the `extern "C"` boundary. The host catches what it can as a last resort, but a plugin whose `on_event` throws is **disabled for the rest of the session**: it stays in the plugin list, flagged as disabled, and receives no further events.
- A non-zero return from `prezent_plugin_init` rejects the plugin. `prezent_plugin_shutdown` is not called for it, and it must not use the host API afterwards.

### Descriptor

- `id` and `name` are required, NUL-terminated, and at most 63 and 127 bytes. `version` and `author` are optional and are truncated to 31 and 127 bytes. Return a pointer to static storage.
- Loading a library that is already loaded, or a second library with the same `id`, is rejected.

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
