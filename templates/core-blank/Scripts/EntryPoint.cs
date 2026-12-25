using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Sage2.Bindings;

[assembly: Sage2Game(typeof(Sage2Starter.EntryPoint))]

namespace Sage2Starter;

// The bridge between the engine and GameMode. The same code runs in SAGE·Lab (CoreCLR, with
// reload) and in the shipped game (Native AOT). Gameplay belongs in GameMode.cs.
public static unsafe class EntryPoint
{
    private static Sage2EngineApi engineApi;
    private static Sage2GameplayApi gameplayApi;
    private static ulong engineToken;
    private static GameMode? game;

    public static Sage2GameApi Create() => new()
    {
        abi_version = Abi.Version,
        struct_size = (uint)sizeof(Sage2GameApi),
        init = &Init, shutdown = &Shutdown, update = &Update, fixed_update = &FixedUpdate
    };

    [UnmanagedCallersOnly(EntryPoint = "sage2_game_get_api", CallConvs = [typeof(CallConvCdecl)])]
    public static int GetApi(uint version, uint size, Sage2GameApi* output)
    {
        if (output == null) return Abi.Argument;
        if (version != Abi.Version) return Abi.VersionMismatch;
        if (size < sizeof(Sage2GameApi)) return Abi.BufferSize;
        *output = Create();
        return Abi.Ok;
    }

    // No exception may leave a function that the engine calls.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Init(void* user, Sage2EngineApi* engine, ulong token)
    {
        try
        {
            if (game != null) return Abi.AlreadyExists;
            var gameplay = (Sage2GameplayApi*)user;
            if (engine == null || gameplay == null) return Abi.Argument;
            if (engine->abi_version != Abi.Version || gameplay->abi_version != GameplayAbi.Version) return Abi.VersionMismatch;
            if (engine->struct_size < sizeof(Sage2EngineApi) || gameplay->struct_size < sizeof(Sage2GameplayApi)) return Abi.BufferSize;
            engineApi = *engine;
            gameplayApi = *gameplay;
            engineToken = token;
            var created = new GameMode();
            int result;
            fixed (Sage2EngineApi* e = &engineApi)
            fixed (Sage2GameplayApi* g = &gameplayApi)
            {
                result = Sage2GeneratedRegistry.RegisterAll(g, token);
                if (result == Abi.Ok) result = created.SyncFromEngine(g, token);
                if (result == Abi.Ok) result = created.Start(e, g, token);
            }
            if (result == Abi.Ok) game = created;
            return result;
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Update(void* user, float dt)
    {
        try
        {
            if (game == null || !float.IsFinite(dt) || dt < 0) return Abi.Argument;
            fixed (Sage2EngineApi* e = &engineApi)
            fixed (Sage2GameplayApi* g = &gameplayApi)
                return game.Update(e, g, engineToken, dt);
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FixedUpdate(void* user, float dt)
    {
        try
        {
            if (game == null || !float.IsFinite(dt) || dt < 0) return Abi.Argument;
            fixed (Sage2EngineApi* e = &engineApi)
            fixed (Sage2GameplayApi* g = &gameplayApi)
                return game.FixedUpdate(e, g, engineToken, dt);
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Shutdown(void* user)
    {
        try
        {
            fixed (Sage2EngineApi* e = &engineApi)
            fixed (Sage2GameplayApi* g = &gameplayApi)
                game?.Stop(e, g, engineToken);
        }
        catch (Exception) { }
        finally { game = null; engineApi = default; gameplayApi = default; engineToken = 0; }
    }
}
