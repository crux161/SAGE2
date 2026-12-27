// SPDX-License-Identifier: Apache-2.0
//! `voxel_dig.h` over Svet's `svet-world`. See the header for what each function promises.
//!
//! No pointer to memory owned here leaves the library: a handle is a number looked up in one
//! table. Every entry point runs inside `guard`, so a panic becomes `VX_ERROR_INTERNAL`.

use std::collections::BTreeMap;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, RwLock};

use svet_world::layout::{Brick, Bricks, ChangeCursor, Chunk, ChunkState, brick_slot, index_in_brick};
use svet_world::persist::{decode_spill, encode_spill};
use svet_world::{
    AIR, ChunkCoord, ChunkExtent, EditError, EditOp, Fixed3, Material, MaterialFlags, MaterialId, MaterialTable, Mode,
    World, WorldSource, WorldWriter,
};

const ABI_VERSION: u32 = 1;
const EDGE: i32 = 64;
const CHUNK_VOXELS: usize = 64 * 64 * 64;
const MAX_CHUNKS: i64 = 16384;
/// Chunk coordinates stay inside the store's own coordinate limit of 2^22 voxels.
const MAX_CHUNK_COORD: i32 = 1 << 16;
const SOIL: MaterialId = 1;
const ROCK: MaterialId = 2;
const BEDROCK: MaterialId = 3;
const MATERIALS: usize = 4;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
enum Status {
    Ok = 0,
    Argument = 1,
    Handle = 2,
    Outside = 3,
    BufferSize = 4,
    Corrupt = 5,
    Internal = 6,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct VxWorldDesc {
    struct_size: u32,
    reserved: u32,
    chunk_min: [i32; 3],
    chunk_max: [i32; 3],
    ground_z: i32,
    rock_z: i32,
    bedrock_z: i32,
    reserved2: i32,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct VxDigResult {
    removed: [u32; MATERIALS],
    chunks_touched: u32,
    voxel_min: [i32; 3],
    voxel_max: [i32; 3],
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct VxChunkChange {
    chunk: [i32; 3],
    whole: u32,
    bricks: [u64; 8],
}

const _: () = {
    assert!(size_of::<VxWorldDesc>() == 48);
    assert!(size_of::<VxDigResult>() == 44);
    assert!(size_of::<VxChunkChange>() == 80);
};

/// What a world is generated from, and what a saved one starts with.
#[derive(Clone, Copy, PartialEq, Eq)]
struct Ground {
    min: [i32; 3],
    max: [i32; 3],
    ground_z: i32,
    rock_z: i32,
    bedrock_z: i32,
}

impl Ground {
    fn is_valid(&self) -> bool {
        let mut count = 1i64;
        for k in 0..3 {
            let (lo, hi) = (self.min[k], self.max[k]);
            if lo < -MAX_CHUNK_COORD || hi > MAX_CHUNK_COORD || lo >= hi {
                return false;
            }
            count *= i64::from(hi) - i64::from(lo);
            if count > MAX_CHUNKS {
                return false;
            }
        }
        self.bedrock_z <= self.rock_z && self.rock_z <= self.ground_z
    }

    fn contains(&self, c: [i32; 3]) -> bool {
        (0..3).all(|k| c[k] >= self.min[k] && c[k] < self.max[k])
    }

    fn material(&self, z: i32) -> MaterialId {
        match z {
            z if z >= self.ground_z => AIR,
            z if z >= self.rock_z => SOIL,
            z if z >= self.bedrock_z => ROCK,
            _ => BEDROCK,
        }
    }
}

/// The flat ground, with saved chunks in place of the generated ones.
struct Source {
    ground: Ground,
    saved: BTreeMap<ChunkCoord, Chunk>,
}

impl WorldSource for Source {
    fn chunk(&self, coord: ChunkCoord, out: &mut Chunk) {
        if let Some(chunk) = self.saved.get(&coord) {
            *out = chunk.clone();
            return;
        }
        for bz in 0..8 {
            let z0 = coord.0[2] * EDGE + bz * 8;
            let layers: [MaterialId; 8] = std::array::from_fn(|i| self.ground.material(z0 + i as i32));
            let brick = if layers.iter().all(|&m| m == layers[0]) {
                Brick::Uniform(layers[0])
            } else {
                Brick::from_fn(|p| layers[p[2] as usize])
            };
            for by in 0..8 {
                for bx in 0..8 {
                    out.set_brick(brick_slot([bx, by, bz]), brick.clone());
                }
            }
        }
    }
}

struct Entry {
    ground: Ground,
    world: Arc<World>,
    writer: Mutex<WorldWriter>,
}

struct Cursor {
    world_id: u64,
    world: Arc<World>,
    at: Mutex<ChangeCursor>,
}

static WORLDS: RwLock<BTreeMap<u64, Arc<Entry>>> = RwLock::new(BTreeMap::new());
static CURSORS: RwLock<BTreeMap<u64, Arc<Cursor>>> = RwLock::new(BTreeMap::new());
static NEXT_ID: AtomicU64 = AtomicU64::new(1);

type Outcome<T = ()> = Result<T, Status>;

/// Runs `f`, turning a panic into `VX_ERROR_INTERNAL`. A world whose dig panicked keeps its
/// poisoned lock, so later digs in it are refused the same way.
fn guard(f: impl FnOnce() -> Outcome) -> u32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => Status::Ok as u32,
        Ok(Err(status)) => status as u32,
        Err(_) => Status::Internal as u32,
    }
}

fn poisoned<T>(_: T) -> Status {
    Status::Internal
}

fn entry(id: u64) -> Outcome<Arc<Entry>> {
    WORLDS.read().map_err(poisoned)?.get(&id).cloned().ok_or(Status::Handle)
}

fn check<T>(p: *const T) -> Outcome {
    if p.is_null() || !p.is_aligned() { Err(Status::Argument) } else { Ok(()) }
}

fn register(source: Source) -> Outcome<u64> {
    let mut table = MaterialTable::new();
    table.push(Material::named("soil"));
    table.push(Material::named("rock"));
    let mut bedrock = Material::named("bedrock");
    bedrock.flags = MaterialFlags::INDESTRUCTIBLE;
    if table.push(bedrock) != BEDROCK {
        return Err(Status::Internal);
    }
    let ground = source.ground;
    let world = World::generate(ChunkExtent::new(ground.min, ground.max), &source, &table);
    // Nothing is streamed, so the residency handle is not kept.
    let (writer, _residency) = world.into_writer();
    let entry = Entry { ground, world: Arc::clone(writer.world()), writer: Mutex::new(writer) };
    let id = NEXT_ID.fetch_add(1, Ordering::Relaxed);
    WORLDS.write().map_err(poisoned)?.insert(id, Arc::new(entry));
    Ok(id)
}

#[unsafe(no_mangle)]
pub extern "C" fn vx_abi_version() -> u32 {
    ABI_VERSION
}

/// # Safety
/// `desc` is null or readable, `out_world` null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_world_create(desc: *const VxWorldDesc, out_world: *mut u64) -> u32 {
    guard(|| {
        check(desc)?;
        check(out_world)?;
        // SAFETY: not null and aligned; the caller passes a VxWorldDesc. The size is read first,
        // so a shorter struct from an older caller is not read past its end.
        let d = unsafe {
            if (*desc).struct_size as usize != size_of::<VxWorldDesc>() {
                return Err(Status::Argument);
            }
            *desc
        };
        let ground = Ground {
            min: d.chunk_min,
            max: d.chunk_max,
            ground_z: d.ground_z,
            rock_z: d.rock_z,
            bedrock_z: d.bedrock_z,
        };
        if d.reserved != 0 || d.reserved2 != 0 || !ground.is_valid() {
            return Err(Status::Argument);
        }
        let id = register(Source { ground, saved: BTreeMap::new() })?;
        // SAFETY: checked above.
        unsafe { out_world.write(id) };
        Ok(())
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn vx_world_destroy(world: u64) -> u32 {
    guard(|| {
        let gone = WORLDS.write().map_err(poisoned)?.remove(&world);
        CURSORS.write().map_err(poisoned)?.retain(|_, c| c.world_id != world);
        gone.map(drop).ok_or(Status::Handle)
    })
}

/// # Safety
/// `center` is null or three readable numbers, `out_result` null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_world_dig_sphere(
    world: u64,
    center: *const [i64; 3],
    radius: i64,
    out_result: *mut VxDigResult,
) -> u32 {
    guard(|| {
        check(center)?;
        if !out_result.is_null() {
            check(out_result)?;
        }
        if radius < 0 {
            return Err(Status::Argument);
        }
        // SAFETY: checked above.
        let center = unsafe { center.read() };
        let entry = entry(world)?;
        let op = EditOp::sphere(Fixed3(center), radius, Mode::Carve);
        let edit = entry.writer.lock().map_err(poisoned)?.apply(&op).map_err(|e| match e {
            EditError::NotResident(_) | EditError::OutOfRange { .. } => Status::Outside,
            _ => Status::Internal,
        })?;
        let mut result = VxDigResult { chunks_touched: edit.touched.len() as u32, ..Default::default() };
        for &(material, count) in &edit.changed_from {
            *result.removed.get_mut(usize::from(material)).ok_or(Status::Internal)? = count;
        }
        if let Some((lo, hi)) = edit.aabb {
            (result.voxel_min, result.voxel_max) = (lo.0, hi.0);
        }
        if !out_result.is_null() {
            // SAFETY: checked above.
            unsafe { out_result.write(result) };
        }
        Ok(())
    })
}

/// # Safety
/// `chunk` is null or three readable numbers, `out_voxels` null or `voxel_count` writable voxels.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_world_read_chunk(
    world: u64,
    chunk: *const [i32; 3],
    out_voxels: *mut u16,
    voxel_count: usize,
) -> u32 {
    guard(|| {
        check(chunk)?;
        check(out_voxels)?;
        let entry = entry(world)?;
        if voxel_count != CHUNK_VOXELS {
            return Err(Status::BufferSize);
        }
        // SAFETY: checked above.
        let coord = unsafe { chunk.read() };
        if !entry.ground.contains(coord) {
            return Err(Status::Outside);
        }
        let stored = entry.world.store().get(ChunkCoord(coord)).ok_or(Status::Outside)?;
        let stored = stored.read().map_err(poisoned)?;
        let mut voxels = [AIR; 512];
        for bz in 0..8usize {
            for by in 0..8usize {
                for bx in 0..8usize {
                    stored.brick(brick_slot([bx as i32, by as i32, bz as i32])).decode(&mut voxels);
                    for z in 0..8usize {
                        for y in 0..8usize {
                            let from = index_in_brick([0, y as i32, z as i32]);
                            let to = (bz * 8 + z) * 4096 + (by * 8 + y) * 64 + bx * 8;
                            // SAFETY: to + 8 <= CHUNK_VOXELS == voxel_count, and the caller's
                            // buffer cannot overlap an array on this stack.
                            unsafe { out_voxels.add(to).copy_from_nonoverlapping(voxels[from..from + 8].as_ptr(), 8) };
                        }
                    }
                }
            }
        }
        Ok(())
    })
}

/// # Safety
/// `out_cursor` is null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_cursor_create(world: u64, out_cursor: *mut u64) -> u32 {
    guard(|| {
        check(out_cursor)?;
        // Both tables stay locked, in the order destroy takes them, so no cursor outlives its world.
        let worlds = WORLDS.read().map_err(poisoned)?;
        let entry = worlds.get(&world).ok_or(Status::Handle)?;
        let cursor = Cursor { world_id: world, world: Arc::clone(&entry.world), at: Mutex::new(ChangeCursor::new()) };
        let id = NEXT_ID.fetch_add(1, Ordering::Relaxed);
        CURSORS.write().map_err(poisoned)?.insert(id, Arc::new(cursor));
        // SAFETY: checked above.
        unsafe { out_cursor.write(id) };
        Ok(())
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn vx_cursor_destroy(cursor: u64) -> u32 {
    guard(|| CURSORS.write().map_err(poisoned)?.remove(&cursor).map(drop).ok_or(Status::Handle))
}

/// # Safety
/// `out_changes` is null or `capacity` writable changes; the others are null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_cursor_next(
    cursor: u64,
    out_changes: *mut VxChunkChange,
    capacity: u32,
    out_count: *mut u32,
    out_more: *mut u32,
) -> u32 {
    guard(|| {
        check(out_changes)?;
        check(out_count)?;
        check(out_more)?;
        let cursor = CURSORS.read().map_err(poisoned)?.get(&cursor).cloned().ok_or(Status::Handle)?;
        if capacity == 0 {
            return Err(Status::BufferSize);
        }
        let mut at = cursor.at.lock().map_err(poisoned)?;
        let changes = cursor.world.changes(&mut at, capacity as usize);
        if changes.entries.len() > capacity as usize {
            return Err(Status::Internal);
        }
        for (i, change) in changes.entries.iter().enumerate() {
            if change.state != ChunkState::Full {
                return Err(Status::Internal); // nothing here unloads a chunk
            }
            let (whole, bricks) = match change.bricks {
                Bricks::Union(bricks) => (0, bricks),
                Bricks::WholeChunk => (1, [u64::MAX; 8]),
            };
            // SAFETY: i < capacity.
            unsafe { out_changes.add(i).write(VxChunkChange { chunk: change.chunk.0, whole, bricks }) };
        }
        // SAFETY: checked above.
        unsafe {
            out_count.write(changes.entries.len() as u32);
            out_more.write(u32::from(changes.more));
        }
        Ok(())
    })
}

const MAGIC: &[u8; 8] = b"VOXDIG\0\x01";
const HEADER: usize = 8 + 9 * 4 + 4;

fn save(entry: &Entry) -> Outcome<Vec<u8>> {
    // The writer's lock is held, so the chunks saved belong to one moment.
    let _writer = entry.writer.lock().map_err(poisoned)?;
    let g = &entry.ground;
    let mut out = MAGIC.to_vec();
    for v in g.min.iter().chain(&g.max).chain(&[g.ground_z, g.rock_z, g.bedrock_z]) {
        out.extend_from_slice(&v.to_le_bytes());
    }
    out.extend_from_slice(&[0; 4]);
    let mut count = 0u32;
    for coord in entry.world.store().coords() {
        let Some(chunk) = entry.world.store().get(coord) else { continue };
        let chunk = chunk.read().map_err(poisoned)?;
        if !chunk.is_edited() {
            continue;
        }
        let bytes = encode_spill(coord, &chunk, 0);
        out.extend_from_slice(&(bytes.len() as u32).to_le_bytes());
        out.extend_from_slice(&bytes);
        count += 1;
    }
    out[HEADER - 4..HEADER].copy_from_slice(&count.to_le_bytes());
    Ok(out)
}

fn load(bytes: &[u8]) -> Outcome<Source> {
    fn take<'a>(rest: &mut &'a [u8], n: usize) -> Outcome<&'a [u8]> {
        let (head, tail) = rest.split_at_checked(n).ok_or(Status::Corrupt)?;
        *rest = tail;
        Ok(head)
    }
    fn number(rest: &mut &[u8]) -> Outcome<[u8; 4]> {
        take(rest, 4)?.try_into().map_err(|_| Status::Corrupt)
    }
    let mut rest = bytes;
    if take(&mut rest, 8)? != MAGIC {
        return Err(Status::Corrupt);
    }
    let mut n = [0i32; 9];
    for v in &mut n {
        *v = i32::from_le_bytes(number(&mut rest)?);
    }
    let ground =
        Ground { min: [n[0], n[1], n[2]], max: [n[3], n[4], n[5]], ground_z: n[6], rock_z: n[7], bedrock_z: n[8] };
    if !ground.is_valid() {
        return Err(Status::Corrupt);
    }
    let count = u32::from_le_bytes(number(&mut rest)?);
    let mut saved = BTreeMap::new();
    for _ in 0..count {
        let size = u32::from_le_bytes(number(&mut rest)?) as usize;
        let (coord, chunk) = decode_spill(take(&mut rest, size)?, 0).map_err(|_| Status::Corrupt)?;
        let known = |b: &Brick| match b {
            Brick::Uniform(m) => usize::from(*m) < MATERIALS,
            b => (0..512).all(|i| usize::from(b.get(i)) < MATERIALS),
        };
        // Ascending order also rules out a chunk saved twice.
        let ascending = saved.last_key_value().is_none_or(|(last, _)| *last < coord);
        if !ground.contains(coord.0) || !ascending || !chunk.bricks().iter().all(known) {
            return Err(Status::Corrupt);
        }
        saved.insert(coord, chunk);
    }
    if !rest.is_empty() {
        return Err(Status::Corrupt);
    }
    Ok(Source { ground, saved })
}

/// # Safety
/// `out_bytes` is null or `capacity` writable bytes, `out_size` null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_world_save(world: u64, out_bytes: *mut u8, capacity: usize, out_size: *mut usize) -> u32 {
    guard(|| {
        check(out_size)?;
        if out_bytes.is_null() && capacity != 0 {
            return Err(Status::Argument);
        }
        let bytes = save(&*entry(world)?)?;
        // SAFETY: checked above.
        unsafe { out_size.write(bytes.len()) };
        if capacity < bytes.len() {
            return Err(Status::BufferSize);
        }
        // SAFETY: the buffer holds at least `bytes.len()` bytes and is not ours.
        unsafe { out_bytes.copy_from_nonoverlapping(bytes.as_ptr(), bytes.len()) };
        Ok(())
    })
}

/// # Safety
/// `bytes` is null or `size` readable bytes, `out_world` null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_world_load(bytes: *const u8, size: usize, out_world: *mut u64) -> u32 {
    guard(|| {
        check(bytes)?;
        check(out_world)?;
        if size > isize::MAX as usize {
            return Err(Status::Argument);
        }
        // SAFETY: not null, and the caller gives `size` readable bytes for the call.
        let id = register(load(unsafe { std::slice::from_raw_parts(bytes, size) })?)?;
        // SAFETY: checked above.
        unsafe { out_world.write(id) };
        Ok(())
    })
}

/// # Safety
/// `out_hash` is null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vx_world_hash(world: u64, out_hash: *mut u64) -> u32 {
    guard(|| {
        check(out_hash)?;
        let entry = entry(world)?;
        let _writer = entry.writer.lock().map_err(poisoned)?;
        // SAFETY: checked above.
        unsafe { out_hash.write(entry.world.voxel_hash()) };
        Ok(())
    })
}

/// Panics while holding the world's dig lock, as a bug in an edit would.
#[cfg(feature = "test-panic")]
#[unsafe(no_mangle)]
pub extern "C" fn vx_test_panic(world: u64) -> u32 {
    guard(|| {
        let entry = entry(world)?;
        let _writer = entry.writer.lock().map_err(poisoned)?;
        panic!("vx_test_panic: this panic is part of the test");
    })
}
