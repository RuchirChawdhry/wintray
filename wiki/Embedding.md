# Embed WinTray in another language

WinTray uses the caller's Lua state. The native window procedure records events, rather than invoking Lua from a Windows callback. Always operate and close the tray on its owner OS thread.

In C, link the matching Lua runtime and register luaopen_wintray with luaL_requiref (Lua 5.4/5.5) or package.loaded (LuaJIT 2.1). In .NET, load the matching Lua DLL and allow the interpreter to resolve wintray.dll through its native module path. An embedded UI loop should use poll(0) and close the icon before destroying the VM.

See [the complete embedding guide](https://github.com/RuchirChawdhry/wintray/blob/main/docs/embedding.md) and source tests for C and C# .NET 10 examples. Not all embedded hosts permit native DLL loading.

---

[License](https://github.com/RuchirChawdhry/wintray/blob/main/LICENSE) · [Sitemap](https://ruchirchawdhry.github.io/wintray/sitemap.xml) · [Robots](https://ruchirchawdhry.github.io/wintray/robots.txt) · [LLMs](https://ruchirchawdhry.github.io/wintray/llms.txt)
