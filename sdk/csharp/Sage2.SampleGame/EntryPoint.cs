// SPDX-License-Identifier: Apache-2.0
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Sage2.Bindings;

namespace Sage2.SampleGame;

// The exact same source is JIT-loaded and Native AOT-published. No reflection,
// P/Invoke resolver or native-library ownership exists in gameplay.
public static unsafe class EntryPoint
{
    public const ulong FixtureGuid = 0xfedcba9876543210;
    private static Sage2EngineApi engineApi;
    private static ulong engine, entity = Abi.InvalidEntity, mesh;
    private static uint updates, fixedUpdates;
    private static bool initialized;
#if SAGE2_GAME_V2
    private const int Revision = 2;
#else
    private const int Revision = 1;
#endif

    public static Sage2GameApi Create() => new()
    {
#if SAGE2_GAME_BAD_ABI
        abi_version = 99,
#else
        abi_version = Abi.Version,
#endif
        struct_size = (uint)sizeof(Sage2GameApi),
        user_data = null, init = &Init, shutdown = &Shutdown,
        update = &Update, fixed_update = &FixedUpdate
    };

    [UnmanagedCallersOnly(EntryPoint = "sage2_game_get_api", CallConvs = [typeof(CallConvCdecl)])]
    public static int GetApi(uint version, uint size, Sage2GameApi* output)
    {
        try
        {
            if (output == null) return Abi.Argument;
            if (version != Abi.Version) return Abi.VersionMismatch;
            if (size < sizeof(Sage2GameApi)) return Abi.BufferSize;
            *output = Create();
            return Abi.Ok;
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Init(void* user, Sage2EngineApi* api, ulong engineToken)
    {
        try
        {
            if (initialized) return Abi.AlreadyExists;
            if (user != null || api == null) return Abi.Argument;
            if (api->abi_version != Abi.Version) return Abi.VersionMismatch;
            if (api->struct_size < sizeof(Sage2EngineApi)) return Abi.BufferSize;
            if (api->entity_create == null || api->entity_destroy == null || api->transform_get == null ||
                api->transform_set == null || api->asset_find == null || api->asset_get_info == null ||
                api->transforms_read == null || api->log == null || api->timing_get == null) return Abi.Argument;
            ulong handle = 0;
            int result = api->asset_find(engineToken, FixtureGuid, Abi.Mesh, &handle);
            if (result != Abi.Ok) return result;
            Sage2AssetInfo info;
            result = api->asset_get_info(engineToken, handle, &info);
            if (result != Abi.Ok || info.guid != FixtureGuid || info.type != Abi.Mesh || info.data.user_tag != 42)
                return Abi.InvalidHandle;
            ulong created = Abi.InvalidEntity;
            result = api->entity_create(engineToken, &created);
            if (result != Abi.Ok) return result;
            engineApi = *api; engine = engineToken; entity = created; mesh = handle;
            updates = fixedUpdates = 0; initialized = true;
            Log(Revision == 1 ? "game:init:v1"u8 : "game:init:v2"u8);
            return Abi.Ok;
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Update(void* user, float dt)
    {
        try
        {
            if (!initialized || user != null || !float.IsFinite(dt) || dt < 0) return Abi.Argument;
            ulong id = entity;
            Sage2Transform transform;
            int result = engineApi.transforms_read(engine, &id, 1, &transform);
            if (result != Abi.Ok) return result;
            Sage2AssetInfo info;
            result = engineApi.asset_get_info(engine, mesh, &info);
            if (result != Abi.Ok) return result;
            transform.position.x += Revision * dt;
            result = engineApi.transform_set(engine, entity, &transform);
            if (result == Abi.Ok) ++updates;
            return result;
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FixedUpdate(void* user, float dt)
    {
        try
        {
            if (!initialized || user != null || !float.IsFinite(dt) || dt < 0) return Abi.Argument;
            Sage2Transform transform;
            int result = engineApi.transform_get(engine, entity, &transform);
            if (result != Abi.Ok) return result;
            transform.position.y += 2 * dt;
            result = engineApi.transform_set(engine, entity, &transform);
            if (result == Abi.Ok) ++fixedUpdates;
            return result;
        }
        catch (Exception) { return Abi.Argument; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Shutdown(void* user)
    {
        try
        {
            if (!initialized || user != null) return;
            if (updates == 60 && fixedUpdates == 60) Log("game:60-ticks"u8);
            Log(Revision == 1 ? "game:shutdown:v1"u8 : "game:shutdown:v2"u8);
            _ = engineApi.entity_destroy(engine, entity);
        }
        catch (Exception) { /* Foreign exceptions never cross the C11 boundary. */ }
        finally
        {
            engineApi = default; engine = mesh = 0; entity = Abi.InvalidEntity;
            updates = fixedUpdates = 0; initialized = false;
        }
    }

    private static void Log(ReadOnlySpan<byte> bytes)
    {
        fixed (byte* data = bytes)
            _ = engineApi.log(engine, Abi.Info, new Sage2StringView { data = data, len = (uint)bytes.Length });
    }
}
