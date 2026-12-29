#!/usr/bin/env python3
"""Create a WinTray fat binary rock from staged files.

The rock is a ZIP archive with the LuaRocks rock format:
  lib/wintray/core54.dll    - Lua 5.4 native module
  lib/wintray/core55.dll    - Lua 5.5 native module
  lib/wintray/corejit.dll   - LuaJIT native module
  lua/wintray.lua           - ABI loader (require("wintray"))
  lua/wintray/app.lua       - pure-Lua ergonomic layer
  docs/...                  - documentation
  types/...                 - type annotations
  LICENSE                   - license file
  rock_manifest             - LuaRocks manifest
  wintray-0.2-1.rockspec    - the rockspec

Usage:
    python scripts/create-rock.py <stage_dir> <output_rock>
"""

import os
import sys
import zipfile

ROCKSpec = '''rockspec_format = "3.0"
package = "wintray"
version = "0.2-1"
source = { url = "file://rock", tag = "v0.2" }
description = {
  summary = "Native Windows notification-area icons and menus for Lua (fat binary)",
  license = "MIT"
}
supported_platforms = { "windows" }
dependencies = { "lua >= 5.1, < 5.6" }
build = {
  type = "none",
  install = {
    lua = {
      wintray = "wintray.lua",
      ["wintray.app"] = "wintray/app.lua"
    },
    lib = {
      ["wintray.core54"]  = "wintray/core54.dll",
      ["wintray.core55"]  = "wintray/core55.dll",
      ["wintray.corejit"] = "wintray/corejit.dll"
    },
    conf = { "LICENSE" }
  }
}
'''

MANIFEST = '''version = "1.1"
rockspecs = {
  ["wintray-0.2-1.rockspec"] = {
    hash = "00000000000000000000000000000000",
    [[dependencies = { "lua >= 5.1, < 5.6" }]],
  },
}
'''


def main():
    if len(sys.argv) != 3:
        print("Usage: create-rock.py <stage_dir> <output_rock>")
        sys.exit(1)

    stage = sys.argv[1]
    output = sys.argv[2]

    if not os.path.isdir(stage):
        print(f"Stage directory not found: {stage}")
        sys.exit(1)

    entries = []

    # Native DLLs
    for name in ("core54.dll", "core55.dll", "corejit.dll"):
        src = os.path.join(stage, name)
        if not os.path.exists(src):
            print(f"Missing: {src}")
            sys.exit(1)
        entries.append((src, f"lib/wintray/{name}"))

    # ABI loader
    loader = os.path.join(stage, "wintray.lua")
    if not os.path.exists(loader):
        print(f"Missing: {loader}")
        sys.exit(1)
    entries.append((loader, "lua/wintray.lua"))

    # app.lua
    app = os.path.join(stage, "app.lua")
    if not os.path.exists(app):
        print(f"Missing: {app}")
        sys.exit(1)
    entries.append((app, "lua/wintray/app.lua"))

    # LICENSE
    license_file = os.path.join(stage, "LICENSE")
    if os.path.exists(license_file):
        entries.append((license_file, "conf/LICENSE"))

    # docs/ and types/ directories
    for dirname in ("docs", "types"):
        dirpath = os.path.join(stage, dirname)
        if os.path.isdir(dirpath):
            for root, dirs, files in os.walk(dirpath):
                for f in files:
                    full = os.path.join(root, f)
                    rel = os.path.relpath(full, stage)
                    entries.append((full, rel.replace(os.sep, "/")))

    # Write the rock
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as z:
        for src, arcname in entries:
            z.write(src, arcname)
        # Add rockspec and manifest
        z.writestr("wintray-0.2-1.rockspec", ROCKSpec)
        z.writestr("rock_manifest", MANIFEST)

    size = os.path.getsize(output)
    print(f"Created rock: {output} ({size} bytes, {len(entries) + 2} entries)")


if __name__ == "__main__":
    main()
