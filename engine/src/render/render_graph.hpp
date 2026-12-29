// SPDX-License-Identifier: Apache-2.0
// M5 Production Vulkan 1.3+ Render Graph (zero exceptions, zero RTTI, editor-agnostic).
// Salvages legacy M33 generational handles, RAW/WAR/WAW barrier derivation, LOAD_OP_LOAD
// continuation, indirect argument resources, atomic ping-pong bind_imports, and transient
// physical aliasing, upgraded directly onto Vulkan 1.3+ Sync2, Dynamic Rendering, VMA, and
// per-pass hardware timestamp queries.
#pragma once

#include <sage2/sage2_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#ifdef SAGE2_WITH_GRAPHICS
#include <volk.h>
#include <vk_mem_alloc.h>
#endif

namespace sage2::render {

using GraphResourceId = std::uint64_t;
using GraphPassId = std::uint64_t;
inline constexpr GraphResourceId kInvalidGraphResource = 0;
inline constexpr GraphPassId kInvalidGraphPass = 0;

enum class GraphResourceKind : std::uint8_t {
    Buffer = 0,
    Image = 1,
};

enum class GraphPassKind : std::uint8_t {
    Raster = 0,
    Compute = 1,
    Transfer = 2,
    External = 3,
};

enum class GraphQueueKind : std::uint8_t {
    Graphics = 0,
    AsyncCompute = 1,
    Transfer = 2,
};

enum GraphResourceFlags : std::uint32_t {
    kGraphTransient  = 0u,
    kGraphPersistent = 1u << 0,
    kGraphExport     = 1u << 1,
};

enum GraphUseFlags : std::uint32_t {
    kGraphUseNone         = 0u,
    kGraphUseDiscardAfter = 1u << 0,
    kGraphUseLoadOpLoad   = 1u << 1, // Attachment continuation (M6 two-pass culling)
};

// Unified resource access domain (maps 1:1 to Vulkan 1.3 Sync2 stage/access/layout).
enum class GraphAccess : std::uint32_t {
    Undefined = 0,
    // Image accesses
    ComputeStorageWrite,
    ComputeStorageReadWrite,
    ComputeSampledRead,
    FragmentSampledRead,
    ColorAttachmentRead,
    ColorAttachmentWrite,
    ColorAttachmentReadWrite,
    DepthAttachmentRead,
    DepthAttachmentWrite,
    DepthAttachmentReadWrite,
    DepthSampledComputeRead,
    ImageTransferSrc,
    ImageTransferDst,
    Present,
    // Buffer accesses
    BufferStorageRead,
    BufferStorageWrite,
    BufferStorageReadWrite,
    BufferUniformRead,
    BufferVertexRead,
    BufferIndexRead,
    BufferIndirectRead,
    BufferTransferSrc,
    BufferTransferDst,
    BufferHostRead,
    BufferHostWrite,
};

[[nodiscard]] constexpr bool is_image_access(GraphAccess a) noexcept {
    return a >= GraphAccess::ComputeStorageWrite && a <= GraphAccess::Present;
}

[[nodiscard]] constexpr bool is_buffer_access(GraphAccess a) noexcept {
    return a >= GraphAccess::BufferStorageRead && a <= GraphAccess::BufferHostWrite;
}

[[nodiscard]] constexpr bool is_write_access(GraphAccess a) noexcept {
    switch (a) {
    case GraphAccess::ComputeStorageWrite:
    case GraphAccess::ComputeStorageReadWrite:
    case GraphAccess::ColorAttachmentWrite:
    case GraphAccess::ColorAttachmentReadWrite:
    case GraphAccess::DepthAttachmentWrite:
    case GraphAccess::DepthAttachmentReadWrite:
    case GraphAccess::ImageTransferDst:
    case GraphAccess::BufferStorageWrite:
    case GraphAccess::BufferStorageReadWrite:
    case GraphAccess::BufferTransferDst:
    case GraphAccess::BufferHostWrite:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] constexpr bool is_read_access(GraphAccess a) noexcept {
    switch (a) {
    case GraphAccess::ComputeStorageReadWrite:
    case GraphAccess::ComputeSampledRead:
    case GraphAccess::FragmentSampledRead:
    case GraphAccess::ColorAttachmentRead:
    case GraphAccess::ColorAttachmentReadWrite:
    case GraphAccess::DepthAttachmentRead:
    case GraphAccess::DepthAttachmentReadWrite:
    case GraphAccess::ImageTransferSrc:
    case GraphAccess::Present:
    case GraphAccess::BufferStorageRead:
    case GraphAccess::BufferStorageReadWrite:
    case GraphAccess::BufferUniformRead:
    case GraphAccess::BufferVertexRead:
    case GraphAccess::BufferIndexRead:
    case GraphAccess::BufferIndirectRead:
    case GraphAccess::BufferTransferSrc:
    case GraphAccess::BufferHostRead:
        return true;
    default:
        return false;
    }
}

struct GraphImageDesc {
    std::uint32_t width{1};
    std::uint32_t height{1};
    std::uint32_t depth{1};
    std::uint32_t layers{1};
    std::uint32_t mip_levels{1};
    std::uint32_t vk_format{0};       // VkFormat value (e.g. VK_FORMAT_R16G16B16A16_SFLOAT)
    std::uint32_t vk_usage{0};        // VkImageUsageFlags
    std::uint32_t vk_aspect{1};       // VkImageAspectFlags (1 = COLOR, 2 = DEPTH)
    std::uint32_t bytes_per_pixel{4}; // Used for logical/physical size estimation
};

struct GraphBufferDesc {
    std::uint64_t size_bytes{0};
    std::uint32_t vk_usage{0};        // VkBufferUsageFlags
    bool host_visible{false};
};

struct GraphImportBinding {
    GraphResourceId resource{kInvalidGraphResource};
    std::uint64_t native_handle{0};   // VkImage or VkBuffer cast to uint64_t (or logical ID in CPU tests)
    std::uint64_t native_view{0};     // Optional VkImageView cast to uint64_t
    GraphAccess initial_access{GraphAccess::Undefined};
    bool defined{false};
};

struct GraphBarrierDesc {
    std::uint32_t pass_order_index{UINT32_MAX}; // UINT32_MAX = final export transition
    std::uint32_t resource_index{0};
    GraphAccess before{GraphAccess::Undefined};
    GraphAccess after{GraphAccess::Undefined};
    // How the memory was last used in this frame, if another transient had it before. Its contents are given up, its use is waited for.
    GraphAccess handed_over{GraphAccess::Undefined};
};

class RenderGraph;

struct GraphPassExecContext {
    RenderGraph* graph{nullptr};
    std::uint32_t pass_order_index{0};
    GraphQueueKind actual_queue{GraphQueueKind::Graphics};
#ifdef SAGE2_WITH_GRAPHICS
    VkCommandBuffer cmd{VK_NULL_HANDLE};
    const VolkDeviceTable* d{nullptr};
#endif
};

using GraphPassRecordFn = Sage2Result (*)(const GraphPassExecContext& ctx, void* user_data) noexcept;

struct RenderGraphConfig {
    std::uint32_t max_passes{64};
    std::uint32_t max_resources{128};
    std::uint32_t max_uses{1024};
    std::uint32_t max_physical{128};
    std::uint64_t memory_budget_bytes{512ull << 20};
    bool has_async_compute_queue{false};
    bool has_dedicated_transfer_queue{false};
};

class RenderGraph {
public:
    explicit RenderGraph(const RenderGraphConfig& config = {});
    ~RenderGraph();
    RenderGraph(const RenderGraph&) = delete;
    RenderGraph& operator=(const RenderGraph&) = delete;

#ifdef SAGE2_WITH_GRAPHICS
    void attach_vulkan(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator,
                       float timestamp_period_ns) noexcept;
    void detach_vulkan() noexcept;
#endif

    // Resets logical graph definitions (advances epoch, invalidating prior IDs; retains physical pool).
    Sage2Result reset() noexcept;
    // Releases completed/unused physical VMA allocations (must be called while idle after reset).
    Sage2Result trim(std::uint64_t completed_serial) noexcept;

    [[nodiscard]] GraphResourceId create_image(const char* name, const GraphImageDesc& desc,
                                               std::uint32_t flags = kGraphTransient);
    [[nodiscard]] GraphResourceId create_buffer(const char* name, const GraphBufferDesc& desc,
                                                std::uint32_t flags = kGraphTransient);

    [[nodiscard]] GraphResourceId import_image(const char* name, const GraphImageDesc& desc,
                                               std::uint64_t native_image, std::uint64_t native_view,
                                               GraphAccess initial_access, bool defined);
    [[nodiscard]] GraphResourceId import_buffer(const char* name, const GraphBufferDesc& desc,
                                                std::uint64_t native_buffer,
                                                GraphAccess initial_access, bool defined);

    // Atomic allocation-free ping-pong swap for imported cross-frame history / Hi-Z resources.
    [[nodiscard]] Sage2Result bind_imports(std::span<const GraphImportBinding> bindings) noexcept;

    [[nodiscard]] GraphPassId add_pass(const char* name, GraphPassKind kind, GraphQueueKind queue,
                                       GraphPassRecordFn record, void* user_data);
    [[nodiscard]] Sage2Result use(GraphPassId pass, GraphResourceId resource,
                                  GraphAccess access, std::uint32_t use_flags = kGraphUseNone);
    [[nodiscard]] Sage2Result add_dependency(GraphPassId after, GraphPassId before);
    [[nodiscard]] Sage2Result export_resource(GraphResourceId resource, GraphAccess final_access);
    [[nodiscard]] Sage2Result set_external_contract(GraphPassId pass, GraphQueueKind actual_queue);
    [[nodiscard]] Sage2Result acknowledge_external() noexcept;

    // Derives RAW/WAR/WAW edges, topologically sorts passes, assigns transient physical aliases,
    // and precomputes all Sync2 barrier transitions.
    [[nodiscard]] Sage2Result compile(std::uint64_t completed_serial = 0);

    // Executes compiled passes in topological order (CPU-only when cmd is null, or full Vulkan Sync2).
    [[nodiscard]] Sage2Result execute(std::uint64_t submission_serial
#ifdef SAGE2_WITH_GRAPHICS
                                      , VkCommandBuffer cmd = VK_NULL_HANDLE,
                                      VkQueryPool timestamp_pool = VK_NULL_HANDLE
#endif
    );

#ifdef SAGE2_WITH_GRAPHICS
    // Resolves hardware Vulkan timestamp ticks from the completed query pool into per-pass timings.
    void resolve_gpu_timestamps(VkQueryPool timestamp_pool) noexcept;
    [[nodiscard]] VkImage vk_image(GraphResourceId id) const noexcept;
    [[nodiscard]] VkImageView vk_image_view(GraphResourceId id) const noexcept;
    [[nodiscard]] VkBuffer vk_buffer(GraphResourceId id) const noexcept;
#endif

    [[nodiscard]] std::uint32_t physical_slot(GraphResourceId id) const noexcept;
    [[nodiscard]] std::uint64_t native_handle(GraphResourceId id) const noexcept;
    [[nodiscard]] Sage2RenderGraphStats stats() const noexcept { return stats_; }
    [[nodiscard]] std::span<const Sage2GpuPassTiming> pass_timings() const noexcept { return pass_timings_; }
    [[nodiscard]] std::span<const GraphBarrierDesc> compiled_barriers() const noexcept { return barriers_; }
    [[nodiscard]] std::span<const std::uint32_t> execution_order() const noexcept { return order_; }
    [[nodiscard]] const std::string& last_error() const noexcept { return error_; }

    // Stable structural JSON plan (passes, queues, dependencies, physical aliases, Sync2 barriers).
    [[nodiscard]] std::string export_json() const;

private:
    static constexpr std::uint32_t kNoSlot = UINT32_MAX;

    struct ResourceNode {
        char name[48]{};
        GraphResourceKind kind{GraphResourceKind::Buffer};
        std::uint32_t flags{0};
        bool imported{false};
        bool initially_defined{false};
        GraphAccess initial_access{GraphAccess::Undefined};
        GraphAccess final_access{GraphAccess::Undefined};
        GraphImageDesc img_desc{};
        GraphBufferDesc buf_desc{};
        std::uint64_t estimated_bytes{0};
        std::uint64_t native_handle{0};
        std::uint64_t native_view{0};
        std::uint32_t physical_slot{kNoSlot};
        std::uint32_t first_pass{kNoSlot};
        std::uint32_t last_pass{0};
    };

    struct PassNode {
        char name[48]{};
        GraphPassKind kind{GraphPassKind::Compute};
        GraphQueueKind requested_queue{GraphQueueKind::Graphics};
        GraphQueueKind actual_queue{GraphQueueKind::Graphics};
        GraphPassRecordFn record{nullptr};
        void* user_data{nullptr};
        bool external_contract{false};
    };

    struct UseNode {
        std::uint32_t pass{0};
        std::uint32_t resource{0};
        GraphAccess access{GraphAccess::Undefined};
        std::uint32_t flags{0};
    };

    struct PhysicalSlot {
        bool occupied{false};
        GraphResourceKind kind{GraphResourceKind::Buffer};
        GraphImageDesc img_desc{};
        GraphBufferDesc buf_desc{};
        std::uint64_t bytes{0};
        std::uint64_t last_serial{0};
        std::uint64_t native_handle{0};
        std::uint64_t native_view{0};
#ifdef SAGE2_WITH_GRAPHICS
        VmaAllocation vma_alloc{VK_NULL_HANDLE};
#endif
    };

    static std::uint64_t next_epoch() noexcept;
    [[nodiscard]] GraphResourceId make_resource_id(std::uint32_t index) const noexcept;
    [[nodiscard]] GraphPassId make_pass_id(std::uint32_t index) const noexcept;
    [[nodiscard]] std::uint32_t resolve_id(std::uint64_t id, bool expect_pass) const noexcept;
    Sage2Result fail(Sage2Result code, std::string msg) noexcept;
    static bool compatible_physical(const PhysicalSlot& slot, const ResourceNode& res) noexcept;
    Sage2Result allocate_physical(std::uint64_t completed_serial);
    void drop_physical(std::uint32_t slot_index) noexcept;

#ifdef SAGE2_WITH_GRAPHICS
    void emit_vk_barriers(VkCommandBuffer cmd, std::span<const GraphBarrierDesc> batch) const noexcept;
#endif

    RenderGraphConfig cfg_{};
    std::uint64_t epoch_{0};
    bool compiled_{false};
    bool executing_{false};
    std::uint32_t current_pass_{kNoSlot};
    bool external_ack_{false};
    std::string error_;
    Sage2RenderGraphStats stats_{};

    std::vector<ResourceNode> resources_;
    std::vector<PassNode> passes_;
    std::vector<UseNode> uses_;
    std::vector<PhysicalSlot> physical_;
    std::vector<std::uint8_t> explicit_edges_;
    std::vector<std::uint8_t> edges_;
    std::vector<std::uint32_t> order_;
    std::vector<GraphBarrierDesc> barriers_;
    std::vector<Sage2GpuPassTiming> pass_timings_;

#ifdef SAGE2_WITH_GRAPHICS
    VkDevice vk_device_{VK_NULL_HANDLE};
    const VolkDeviceTable* vk_d_{nullptr};
    VmaAllocator vk_allocator_{nullptr};
    float timestamp_period_ns_{1.0f};
#endif
};

} // namespace sage2::render
