# Package readiness — 2026-12-29

- 3/3 existing CTest checks passed on Windows x64 at commit d52ec9b.
- Isolated LuaRocks 3.13.0 prototype passed lint, source rock installation and binary rock installation; both ran tests/smoke.lua.
- Prototype source rock: 33,020 bytes; binary rock: 21,501 bytes. These were local test artifacts under the old lua-wintray name, not public releases.
- Remaining: production rockspec/package name, manual interactive menu/DPI/Explorer restart verification and authorized registry publication.
