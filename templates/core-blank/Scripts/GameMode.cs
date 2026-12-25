using Sage2.Bindings;

namespace Sage2Starter;

// A ball that circles above the floor. Fields marked [Sage2Inspect] appear in SAGE·Lab.
[Sage2Script("GameMode")]
public sealed unsafe partial class GameMode
{
    [Sage2Inspect("Radius", Min = 0f, Max = 5f, Step = 0.1f)]
    public float Radius = 1.5f;

    [Sage2Inspect("Speed", Min = -5f, Max = 5f, Step = 0.1f)]
    public float Speed = 1f;

    private ulong ball = Abi.InvalidEntity;
    private float angle;

    public int Start(Sage2EngineApi* api, Sage2GameplayApi* gameplay, ulong engine)
    {
        ulong created;
        int result = api->entity_create(engine, &created);
        if (result != Abi.Ok) return result;
        ball = created;
        result = Place(api, engine);
        if (result != Abi.Ok) return result;

        // Built-in shape and material. They are absent when the game runs without a renderer.
        Sage2Renderable look = default;
        if (api->asset_find(engine, BuiltIn.Sphere, Abi.Mesh, &look.mesh) == Abi.Ok &&
            api->asset_find(engine, BuiltIn.Chrome, Abi.Material, &look.material) == Abi.Ok)
            result = api->renderable_set(engine, ball, &look);
        Log(api, engine, "Sage2Starter: started"u8);
        return result;
    }

    // Once per drawn frame.
    public int Update(Sage2EngineApi* api, Sage2GameplayApi* gameplay, ulong engine, float dt) => Abi.Ok;

    // 60 times per second, whatever the frame rate. Gameplay and physics belong here.
    public int FixedUpdate(Sage2EngineApi* api, Sage2GameplayApi* gameplay, ulong engine, float dt)
    {
        angle += Speed * dt;
        return Place(api, engine);
    }

    public void Stop(Sage2EngineApi* api, Sage2GameplayApi* gameplay, ulong engine)
    {
        if (ball != Abi.InvalidEntity) _ = api->entity_destroy(engine, ball);
        ball = Abi.InvalidEntity;
        Log(api, engine, "Sage2Starter: stopped"u8);
    }

    private int Place(Sage2EngineApi* api, ulong engine)
    {
        var pose = new Sage2Transform
        {
            position = new Sage2Vec3 { x = Radius * MathF.Cos(angle), y = 0.5f, z = Radius * MathF.Sin(angle) },
            rotation = new Sage2Quat { w = 1f },
            scale = new Sage2Vec3 { x = 0.6f, y = 0.6f, z = 0.6f }
        };
        return api->transform_set(engine, ball, &pose);
    }

    private static void Log(Sage2EngineApi* api, ulong engine, ReadOnlySpan<byte> text)
    {
        fixed (byte* data = text)
            _ = api->log(engine, Abi.Info, new Sage2StringView { data = data, len = (uint)text.Length });
    }
}
