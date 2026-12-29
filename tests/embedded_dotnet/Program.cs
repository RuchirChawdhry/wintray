using System.Runtime.InteropServices;
using System.Text;

internal static class Program
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint NewState();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void OpenLibs(nint L);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int LoadString(nint L, [MarshalAs(UnmanagedType.LPUTF8Str)] string code);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate int PCall(nint L, int nargs, int nresults, int errfunc, nint ctx, nint k);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate nint ToStringPtr(nint L, int idx, out nuint len);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void CloseState(nint L);

    static T LoadExport<T>(nint dll, string name) where T : Delegate =>
        Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(dll, name));

    static int Main(string[] args)
    {
        if (args.Length != 2) throw new ArgumentException("Usage: EmbedProbe <absolute Lua DLL> <absolute module folder>");
        var luaDll = Path.GetFullPath(args[0]);
        var moduleDir = Path.GetFullPath(args[1]).Replace('\\', '/');
        var dll = NativeLibrary.Load(luaDll);
        var create = LoadExport<NewState>(dll, "luaL_newstate");
        var open = LoadExport<OpenLibs>(dll, "luaL_openlibs");
        var load = LoadExport<LoadString>(dll, "luaL_loadstring");
        var call = LoadExport<PCall>(dll, "lua_pcallk");
        var getString = LoadExport<ToStringPtr>(dll, "lua_tolstring");
        var close = LoadExport<CloseState>(dll, "lua_close");
        var vm = create();
        if (vm == 0) throw new Exception("luaL_newstate failed");
        void Evaluate(string script)
        {
            int status = load(vm, script);
            if (status == 0) status = call(vm, 0, 0, 0, 0, 0);
            if (status != 0)
            {
                var ptr = getString(vm, -1, out var len);
                throw new Exception($"Lua status {status}: {Marshal.PtrToStringUTF8(ptr, (int)len)}");
            }
        }
        try {
            open(vm);
            Evaluate($"package.cpath = [[{moduleDir}/?.dll;]] .. package.cpath");
            Evaluate("""
                local wt = require("wintray")
                local tray = assert(wt.new{tooltip="WinTray embedded .NET host"})
                assert(tray:set_tooltip("Embedded host OK"))
                assert(tray:set_menu{{id=1,label="Example", enabled=true},{id=0},{id=2,label="Quit",enabled=true}})
                assert(tray:set_visible(false))
                local event, poll_error = tray:poll(0)
                assert(not poll_error, poll_error)
                assert(event == nil or type(event) == "table")
                assert(tray:set_visible(true))
                assert(tray:close())
                assert(tray:close())
                print("Lua tray lifecycle completed inside CLR host")
                """);
            Evaluate("assert(21 * 2 == 42); print('Same Lua VM still operational after tray close')");

            // Run the wintray.app shared smoke script. Derive its path
            // from the module directory: <repo>/build/Release -> <repo>/tests/app_smoke.lua
            var moduleFull = Path.GetFullPath(moduleDir);
            var parent1 = Directory.GetParent(moduleFull);
            var parent2 = parent1 != null ? Directory.GetParent(parent1.FullName) : null;
            var repoRoot = parent2 != null ? parent2.FullName : moduleFull;
            var appScript = Path.Combine(repoRoot, "tests", "app_smoke.lua").Replace('\\', '/');
            if (File.Exists(appScript))
            {
                Evaluate($"dofile([[{appScript}]])");
                Evaluate("assert(_G.__wintray_app_smoke_ok == true); print('app smoke completed inside CLR host')");
            }
            else
            {
                throw new FileNotFoundException("Required app smoke script not found", appScript);
            }
        }
        finally { close(vm); NativeLibrary.Free(dll); }
        Console.WriteLine(".NET host survived closing Lua VM");
        return 0;
    }
}
