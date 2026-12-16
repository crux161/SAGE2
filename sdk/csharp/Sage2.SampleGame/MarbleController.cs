// SPDX-License-Identifier: Apache-2.0
// M2 Playable MarbleCourse fixture (inspired by legacy SAGE M37 MarbleCourse).
// Compiled identically for CoreCLR JIT hot-reload and .NET 10 Native AOT with
// zero runtime reflection; inspector metadata is emitted by Sage2.SourceGen.
using Sage2.Bindings;

namespace Sage2.SampleGame;

[Sage2Script("MarbleController")]
public sealed partial class MarbleController
{
    [Sage2Inspect("Roll Force", Min = 2f, Max = 60f, Step = 1f)]
    public float RollForce = 18.0f;

    [Sage2Inspect("Jump Impulse", Min = 1f, Max = 25f, Step = 0.5f)]
    public float JumpImpulse = 6.5f;

    [Sage2Inspect("Respawn Y", Min = -20f, Max = 0f, Step = 0.5f)]
    public float RespawnHeight = -3.0f;

    [Sage2Inspect("Max Speed", Min = 2f, Max = 40f, Step = 1f)]
    public float MaxSpeed = 12.0f;

    private ulong marbleEntity = Abi.InvalidEntity;
    private ulong floorEntity = Abi.InvalidEntity;
    private ulong goalEntity = Abi.InvalidEntity;
    private ulong bumperEntity = Abi.InvalidEntity;
    private uint score;
    private uint contactsSeen;
    private uint respawns;
    private uint ticks;
    private bool grounded;
    private bool goalTriggered;
    private bool active;

    private static readonly Sage2Vec3 SpawnPos = new() { x = -1.6f, y = 1.25f, z = 0.0f };

    public unsafe int Init(Sage2EngineApi* api, Sage2GameplayApi* gp, ulong engine, int revision)
    {
        if (api == null || gp == null) return Abi.Argument;

        // Register all Roslyn-generated script types & inspector properties over C11 ABI.
        int r = Sage2GeneratedRegistry.RegisterAll(gp, engine);
        if (r != Abi.Ok) return r;
        r = SyncFromEngine(gp, engine);
        if (r != Abi.Ok) return r;

        // Resolve cooked or showcase mesh/material handles if available (optional for headless physics tests).
        ulong sphereMesh = 0, boxMesh = 0, quadMesh = 0;
        ulong glassMat = 0, floorMat = 0, goalMat = 0, bumperMat = 0;
        const ulong kShowcaseBase = 0x534147454D310000UL;
        _ = api->asset_find(engine, kShowcaseBase + 1, Abi.Mesh, &quadMesh);
        _ = api->asset_find(engine, kShowcaseBase + 2, Abi.Mesh, &sphereMesh);
        _ = api->asset_find(engine, kShowcaseBase + 3, Abi.Mesh, &boxMesh);
        _ = api->asset_find(engine, kShowcaseBase + 11, Abi.Material, &floorMat);
        _ = api->asset_find(engine, kShowcaseBase + 16, Abi.Material, &glassMat);
        if (glassMat == 0) _ = api->asset_find(engine, kShowcaseBase + 12, Abi.Material, &glassMat);
        _ = api->asset_find(engine, kShowcaseBase + 14, Abi.Material, &goalMat);
        _ = api->asset_find(engine, kShowcaseBase + 13, Abi.Material, &bumperMat);

        // 1. Static checkerboard course floor (box centered at y=-0.25, top surface at y=0.0)
        r = SpawnBody(api, gp, engine,
            new Sage2Vec3 { x = 0f, y = -0.25f, z = 0f },
            new Sage2Vec3 { x = 1.0f, y = 1.0f, z = 1.0f },
            quadMesh, floorMat,
            new Sage2PhysicsBodyDesc
            {
                shape_type = GameplayAbi.ShapeBox,
                motion_type = GameplayAbi.MotionStatic,
                is_sensor = 0,
                half_extents = new Sage2Vec3 { x = 6.0f, y = 0.25f, z = 6.0f },
                mass = 0f,
                friction = 0.65f,
                restitution = 0.25f,
            },
            out floorEntity);
        if (r != Abi.Ok) return r;

        // 2. Dynamic Glass/Chrome Marble
        r = SpawnBody(api, gp, engine,
            SpawnPos,
            new Sage2Vec3 { x = 0.72f, y = 0.72f, z = 0.72f },
            sphereMesh, glassMat,
            new Sage2PhysicsBodyDesc
            {
                shape_type = GameplayAbi.ShapeSphere,
                motion_type = GameplayAbi.MotionDynamic,
                is_sensor = 0,
                half_extents = new Sage2Vec3 { x = 0.40f, y = 0.40f, z = 0.40f },
                mass = 1.5f,
                friction = 0.5f,
                restitution = 0.42f,
                linear_damping = 0.15f,
                angular_damping = 0.15f,
            },
            out marbleEntity);
        if (r != Abi.Ok) return r;

        // 3. Static Bumper obstacle
        r = SpawnBody(api, gp, engine,
            new Sage2Vec3 { x = 0.2f, y = 0.45f, z = 1.2f },
            new Sage2Vec3 { x = 0.8f, y = 0.9f, z = 0.8f },
            boxMesh, bumperMat,
            new Sage2PhysicsBodyDesc
            {
                shape_type = GameplayAbi.ShapeBox,
                motion_type = GameplayAbi.MotionStatic,
                is_sensor = 0,
                half_extents = new Sage2Vec3 { x = 0.4f, y = 0.45f, z = 0.4f },
                friction = 0.4f,
                restitution = 0.8f,
            },
            out bumperEntity);
        if (r != Abi.Ok) return r;

        // 4. Goal trigger sensor volume
        r = SpawnBody(api, gp, engine,
            new Sage2Vec3 { x = 2.0f, y = 0.45f, z = 0.0f },
            new Sage2Vec3 { x = 0.9f, y = 0.9f, z = 0.9f },
            boxMesh, goalMat,
            new Sage2PhysicsBodyDesc
            {
                shape_type = GameplayAbi.ShapeBox,
                motion_type = GameplayAbi.MotionStatic,
                is_sensor = 1,
                half_extents = new Sage2Vec3 { x = 0.65f, y = 0.65f, z = 0.65f },
                friction = 0f,
                restitution = 0f,
            },
            out goalEntity);
        if (r != Abi.Ok) return r;

        score = 0; contactsSeen = 0; respawns = 0; ticks = 0;
        grounded = false; goalTriggered = false; active = true;
        Log(api, engine, revision == 1 ? "marble:init:v1"u8 : "marble:init:v2"u8);
        return Abi.Ok;
    }

    public unsafe int FixedUpdate(Sage2EngineApi* api, Sage2GameplayApi* gp, ulong engine, float dt, int revision)
    {
        if (!active || api == null || gp == null || !float.IsFinite(dt) || dt <= 0f) return Abi.Argument;

        // Pull live SAGE·Lab Inspector values (Roslyn-generated, zero reflection).
        _ = SyncFromEngine(gp, engine);

        Sage2InputState input = default;
        _ = gp->input_get(engine, &input);

        if ((input.buttons & GameplayAbi.InputBtnReset) != 0)
        {
            _ = Respawn(api, gp, engine);
        }

        // Apply rolling force scaled by authored RollForce (and revision multiplier so v2 hot-reload is observable).
        float forceScale = RollForce * (revision == 2 ? 1.25f : 1.0f);
        if (MathF.Abs(input.move_x) > 1e-3f || MathF.Abs(input.move_y) > 1e-3f)
        {
            Sage2Vec3 lv = default, av = default;
            _ = gp->physics_get_velocities(engine, marbleEntity, &lv, &av);
            float speed = MathF.Sqrt(lv.x * lv.x + lv.z * lv.z);
            if (speed < MaxSpeed)
            {
                Sage2Vec3 force = new() { x = input.move_x * forceScale, y = 0f, z = input.move_y * forceScale };
                _ = gp->physics_add_force(engine, marbleEntity, &force);
            }
        }

        if ((input.buttons & GameplayAbi.InputBtnJump) != 0 && grounded)
        {
            Sage2Vec3 imp = new() { x = 0f, y = JumpImpulse, z = 0f };
            _ = gp->physics_add_impulse(engine, marbleEntity, &imp);
            grounded = false;
        }

        // Step authoritative Jolt world and sync transforms -> EnTT.
        int stepRes = gp->physics_step(engine, dt);
        if (stepRes != Abi.Ok) return stepRes;

        // Drain Jolt contacts on the scripting thread.
        Sage2ContactEvent* contacts = stackalloc Sage2ContactEvent[64];
        uint count = 0;
        if (gp->physics_drain_contacts(engine, contacts, 64, &count) == Abi.Ok && count > 0)
        {
            contactsSeen += count;
            for (uint i = 0; i < count; ++i)
            {
                ulong a = contacts[i].entity_a;
                ulong b = contacts[i].entity_b;
                bool involvesMarble = a == marbleEntity || b == marbleEntity;
                if (!involvesMarble) continue;
                ulong other = a == marbleEntity ? b : a;
                if (other == floorEntity) grounded = true;
                if (other == goalEntity && contacts[i].is_trigger != 0 && !goalTriggered)
                {
                    goalTriggered = true;
                    ++score;
                    Log(api, engine, "marble:goal"u8);
                }
            }
        }

        // Fall-out respawn check (resets pose AND linear/angular velocities).
        Sage2Transform xf = default;
        if (api->transform_get(engine, marbleEntity, &xf) == Abi.Ok && xf.position.y < RespawnHeight)
        {
            _ = Respawn(api, gp, engine);
        }

        ++ticks;
        return Abi.Ok;
    }

    public unsafe void Shutdown(Sage2EngineApi* api, Sage2GameplayApi* gp, ulong engine, int revision)
    {
        if (!active) return;
        if (gp != null) _ = gp->physics_quiesce(engine);
        if (api != null)
        {
            if (score > 0) Log(api, engine, "marble:scored"u8);
            if (respawns > 0) Log(api, engine, "marble:respawned"u8);
            if (contactsSeen > 0) Log(api, engine, "marble:contacts"u8);
            Log(api, engine, revision == 1 ? "marble:shutdown:v1"u8 : "marble:shutdown:v2"u8);
            DestroyIfValid(api, engine, ref marbleEntity);
            DestroyIfValid(api, engine, ref bumperEntity);
            DestroyIfValid(api, engine, ref goalEntity);
            DestroyIfValid(api, engine, ref floorEntity);
        }
        active = false;
    }

    private unsafe int Respawn(Sage2EngineApi* api, Sage2GameplayApi* gp, ulong engine)
    {
        Sage2Transform pose = new()
        {
            position = SpawnPos,
            rotation = new Sage2Quat { x = 0f, y = 0f, z = 0f, w = 1f },
            scale = new Sage2Vec3 { x = 0.72f, y = 0.72f, z = 0.72f },
        };
        Sage2Vec3 zero = default;
        int r = gp->physics_reset_pose(engine, marbleEntity, &pose, &zero, &zero);
        if (r == Abi.Ok)
        {
            ++respawns;
            grounded = false;
            goalTriggered = false;
            Log(api, engine, "marble:reset"u8);
        }
        return r;
    }

    private static unsafe int SpawnBody(
        Sage2EngineApi* api, Sage2GameplayApi* gp, ulong engine,
        Sage2Vec3 pos, Sage2Vec3 scale, ulong mesh, ulong mat,
        Sage2PhysicsBodyDesc desc, out ulong entity)
    {
        entity = Abi.InvalidEntity;
        ulong e = Abi.InvalidEntity;
        int r = api->entity_create(engine, &e);
        if (r != Abi.Ok) return r;
        Sage2Transform xf = new()
        {
            position = pos,
            rotation = new Sage2Quat { x = 0f, y = 0f, z = 0f, w = 1f },
            scale = scale,
        };
        r = api->transform_set(engine, e, &xf);
        if (r != Abi.Ok) { _ = api->entity_destroy(engine, e); return r; }
        if (mesh != 0 && mat != 0)
        {
            Sage2Renderable rend = new() { mesh = mesh, material = mat };
            _ = api->renderable_set(engine, e, &rend);
        }
        r = gp->physics_body_add(engine, e, &desc);
        if (r != Abi.Ok) { _ = api->entity_destroy(engine, e); return r; }
        entity = e;
        return Abi.Ok;
    }

    private static unsafe void DestroyIfValid(Sage2EngineApi* api, ulong engine, ref ulong entity)
    {
        if (entity != Abi.InvalidEntity)
        {
            _ = api->entity_destroy(engine, entity);
            entity = Abi.InvalidEntity;
        }
    }

    private static unsafe void Log(Sage2EngineApi* api, ulong engine, ReadOnlySpan<byte> bytes)
    {
        fixed (byte* data = bytes)
            _ = api->log(engine, Abi.Info, new Sage2StringView { data = data, len = (uint)bytes.Length });
    }
}
