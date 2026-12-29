# Install and build WinTray

The initial source rock targets Windows with PUC Lua 5.4 x64 and MSVC Build Tools (Windows SDK). Match the architecture and Lua ABI of the running interpreter. The registry release is not published yet.

```powershell
git clone https://github.com/RuchirChawdhry/wintray.git
Set-Location wintray
luarocks make wintray-0.1.0-1.rockspec
```

Once published, install with `luarocks install wintray`. A compiler with matching Lua headers and import library is needed for source installation.

For local development, CMake builds the pinned Lua 5.4.9 interpreter, native module, and embedded smoke host:

```powershell
task configure
task build
task test
```

See [API](API) for the simplest tray app and [Embedding](Embedding) for host ABI considerations.

---

[License](https://github.com/RuchirChawdhry/wintray/blob/main/LICENSE) · [Sitemap](https://ruchirchawdhry.github.io/wintray/sitemap.xml) · [Robots](https://ruchirchawdhry.github.io/wintray/robots.txt) · [LLMs](https://ruchirchawdhry.github.io/wintray/llms.txt)
