# Install and build WinTray

The published [WinTray 0.01-1 package](https://luarocks.org/modules/ruchir/wintray) targets Windows x64 with PUC Lua 5.4 and MSVC Build Tools (Windows SDK).

```powershell
luarocks install wintray
```

Source builds on the development branch support Lua 5.4.9, Lua 5.5.1 and LuaJIT 2.1. Each requires its own runtime-matched WinTray DLL. See the [runtime test matrix](https://github.com/RuchirChawdhry/wintray/blob/main/docs/validation.md) for exact commands.

For local development, CMake builds the pinned Lua 5.4.9 interpreter, native module, and embedded smoke host:

```powershell
task configure
task build
task test
```

See [API](API) for the simplest tray app and [Embedding](Embedding) for host ABI considerations.

---

[License](https://github.com/RuchirChawdhry/wintray/blob/main/LICENSE) · [Sitemap](https://ruchirchawdhry.github.io/wintray/sitemap.xml) · [Robots](https://ruchirchawdhry.github.io/wintray/robots.txt) · [LLMs](https://ruchirchawdhry.github.io/wintray/llms.txt)
