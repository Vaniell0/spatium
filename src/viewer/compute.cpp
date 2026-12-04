#include <spatium/viewer/compute.hpp>

#include "vk_check.hpp"

#include <shaderc/shaderc.hpp>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace spatium::viewer::compute {

namespace {

// Where the caches live: SPATIUM_CACHE_DIR, else $XDG_CACHE_HOME/spatium, else ~/.cache/spatium; empty when SPATIUM_NO_CACHE is set.
std::filesystem::path cache_dir() {
    if (std::getenv("SPATIUM_NO_CACHE")) return {};
    if (const char* d = std::getenv("SPATIUM_CACHE_DIR")) return d;
    if (const char* x = std::getenv("XDG_CACHE_HOME")) return std::filesystem::path(x) / "spatium";
    if (const char* h = std::getenv("HOME")) return std::filesystem::path(h) / ".cache" / "spatium";
    return {};
}

// A file written whole or not at all: a half-written cache must never be read (written beside, then renamed).
void write_file(const std::filesystem::path& p, const void* data, std::size_t bytes) {
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    const auto tmp = p.string() + ".tmp" + std::to_string(reinterpret_cast<std::uintptr_t>(data) & 0xffff);
    {
        std::ofstream f(tmp, std::ios::binary);
        f.write(static_cast<const char*>(data), std::streamsize(bytes));
        if (!f) return;
    }
    std::filesystem::rename(tmp, p, ec);
}

std::vector<char> read_file(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return {};
    std::vector<char> v(std::size_t(f.tellg()));
    f.seekg(0);
    f.read(v.data(), std::streamsize(v.size()));
    return f ? v : std::vector<char>{};
}

// A device name as a file name part.
std::string file_part(std::string n) {
    for (char& c : n) if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    return n;
}

// 128 bits of the source text (two FNV-1a runs with different bases): the key of a compiled module.
std::string source_key(const char* src) {
    std::uint64_t a = 1469598103934665603ull, b = 0x9e3779b97f4a7c15ull;
    for (const char* p = src; *p; ++p) {
        a = (a ^ std::uint8_t(*p)) * 1099511628211ull;
        b = (b ^ std::uint8_t(*p)) * 0x100000001b3ull + 0x7f4a7c15ull;
    }
    char buf[40];
    std::snprintf(buf, sizeof buf, "%016llx%016llx", static_cast<unsigned long long>(a), static_cast<unsigned long long>(b));
    return buf;
}

std::vector<std::uint32_t> compile(const char* src, const char* tag) {
    // the compiled SPIR-V, keyed by the source; the key carries the compile settings' version so a change of them never reads the old one
    const auto dir = cache_dir();
    std::filesystem::path file;
    if (!dir.empty()) {
        file = dir / "spv" / ("v1-" + source_key(src) + ".spv");
        const auto bytes = read_file(file);
        if (!bytes.empty() && bytes.size() % 4 == 0) {
            std::vector<std::uint32_t> spv(bytes.size() / 4);
            std::memcpy(spv.data(), bytes.data(), bytes.size());
            if (spv[0] == 0x07230203u) return spv;   // SPIR-V's magic
        }
    }
    shaderc::Compiler compiler;
    shaderc::CompileOptions opts;
    opts.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    opts.SetOptimizationLevel(shaderc_optimization_level_performance);
    auto res = compiler.CompileGlslToSpv(src, shaderc_compute_shader, tag, opts);
    if (res.GetCompilationStatus() != shaderc_compilation_status_success)
        throw std::runtime_error(std::string("shader ") + tag + ": " + res.GetErrorMessage());
    std::vector<std::uint32_t> spv{res.cbegin(), res.cend()};
    if (!file.empty()) write_file(file, spv.data(), spv.size() * sizeof(std::uint32_t));
    return spv;
}

int rank(VkPhysicalDeviceType t) {
    switch (t) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 3;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 1;
        default:                                     return 0;
    }
}

}  // namespace

Context::Context(const char* app_name) { init_(app_name, {}, nullptr, nullptr); }

// The constructor with a window is in present.cpp, the one file that knows the
// windowing library: a program that only computes links none.
void Context::init_(const char* app_name, std::span<const char* const> instance_exts,
                    SurfaceMaker make_surface, void* window) {
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.pApplicationName = app_name;
    ai.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &ai;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(instance_exts.size());
    ci.ppEnabledExtensionNames = instance_exts.data();
    check(vkCreateInstance(&ci, nullptr, &instance_), "vkCreateInstance");
    if (make_surface) surface_ = make_surface(instance_, window);

    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    std::vector<VkPhysicalDevice> devs(count);
    vkEnumeratePhysicalDevices(instance_, &count, devs.data());

    const bool allow_cpu = std::getenv("SPATIUM_VK_ALLOW_CPU") != nullptr;
    // With a window the one queue also draws ImGui and presents, so it
    // must be a graphics queue the surface accepts, not just a compute one.
    const VkQueueFlags need = surface_ ? (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)
                                     : VK_QUEUE_COMPUTE_BIT;
    int best = -1;
    for (auto pd : devs) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd, &p);
        int r = rank(p.deviceType);
        if (r == 0 && !allow_cpu) continue;
        std::uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qs.data());
        for (std::uint32_t i = 0; i < qn; ++i) {
            if ((qs[i].queueFlags & need) != need || qs[i].timestampValidBits == 0) continue;
            if (surface_) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface_, &present);
                if (!present) continue;
            }
            if (r > best) {
                best = r;
                physical_ = pd;
                family_ = i;
                name_ = p.deviceName;
                ns_per_tick_ = p.limits.timestampPeriod;
            }
            break;
        }
    }
    if (!physical_)
        throw std::runtime_error("no GPU with a suitable queue (a CPU implementation is refused "
                                 "unless SPATIUM_VK_ALLOW_CPU is set)");

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family_;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    const char* dev_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = surface_ ? 1 : 0;
    di.ppEnabledExtensionNames = dev_exts;
    check(vkCreateDevice(physical_, &di, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, family_, 0, &queue_);

    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = family_;
    check(vkCreateCommandPool(device_, &pi, nullptr, &pool_), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandPool = pool_;
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device_, &ca, &cmd_), "vkAllocateCommandBuffers");
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    check(vkCreateFence(device_, &fi, nullptr, &fence_), "vkCreateFence");
    VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qp.queryCount = 2;
    check(vkCreateQueryPool(device_, &qp, nullptr, &timestamps_), "vkCreateQueryPool");
}

Context::~Context() {
    if (device_) {
        vkDeviceWaitIdle(device_);
        if (pcache_handle_) {
            std::size_t n = 0;
            const auto dir = cache_dir();
            if (!dir.empty() && vkGetPipelineCacheData(device_, pcache_handle_, &n, nullptr) == VK_SUCCESS && n > 0) {
                std::vector<char> data(n);
                if (vkGetPipelineCacheData(device_, pcache_handle_, &n, data.data()) == VK_SUCCESS)
                    write_file(dir / ("pipelines-" + file_part(name_) + ".bin"), data.data(), n);
            }
            vkDestroyPipelineCache(device_, pcache_handle_, nullptr);
        }
        vkDestroyQueryPool(device_, timestamps_, nullptr);
        vkDestroyFence(device_, fence_, nullptr);
        vkDestroyCommandPool(device_, pool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    if (instance_) vkDestroyInstance(instance_, nullptr);
}

// The driver validates what it reads (header: vendor, device, cache UUID) and takes an empty cache when the data is not its own.
VkPipelineCache Context::pcache_() {
    if (pcache_loaded_) return pcache_handle_;
    pcache_loaded_ = true;
    const auto dir = cache_dir();
    if (dir.empty()) return pcache_handle_;
    const auto bytes = read_file(dir / ("pipelines-" + file_part(name_) + ".bin"));
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = bytes.size();
    ci.pInitialData = bytes.empty() ? nullptr : bytes.data();
    if (vkCreatePipelineCache(device_, &ci, nullptr, &pcache_handle_) != VK_SUCCESS) pcache_handle_ = VK_NULL_HANDLE;
    return pcache_handle_;
}

std::uint32_t Context::memory_type_(std::uint32_t bits) const {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(physical_, &mp);
    const VkMemoryPropertyFlags need =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    // Device-local as well when it exists, which on an integrated GPU it
    // does for the same heap.
    for (int pass = 0; pass < 2; ++pass) {
        const VkMemoryPropertyFlags want =
            pass == 0 ? need | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : need;
        for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    }
    throw std::runtime_error("no host-visible coherent memory type");
}

void Context::begin_() {
    check(vkResetCommandBuffer(cmd_, 0), "vkResetCommandBuffer");
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(cmd_, &bi), "vkBeginCommandBuffer");
    vkCmdResetQueryPool(cmd_, timestamps_, 0, 2);
    vkCmdWriteTimestamp(cmd_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestamps_, 0);
}

double Context::end_and_wait_() {
    vkCmdWriteTimestamp(cmd_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, 1);
    check(vkEndCommandBuffer(cmd_), "vkEndCommandBuffer");
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd_;
    check(vkResetFences(device_, 1, &fence_), "vkResetFences");
    check(vkQueueSubmit(queue_, 1, &si, fence_), "vkQueueSubmit");
    check(vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    std::uint64_t ticks[2] = {};
    check(vkGetQueryPoolResults(device_, timestamps_, 0, 2, sizeof ticks, ticks,
                                sizeof(std::uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
          "vkGetQueryPoolResults");
    return static_cast<double>(ticks[1] - ticks[0]) * ns_per_tick_ * 1e-6;
}

Buffer::Buffer(Context& ctx, std::size_t bytes) : device_(ctx.device_), bytes_(bytes) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = bytes;
    // Transfer-source too, so a pixel buffer can be copied into a swapchain
    // image, and transfer-destination, so a buffer can be cleared by the
    // device; neither costs anything on a buffer that is never used so.
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
               VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(device_, &bi, nullptr, &buffer_), "vkCreateBuffer");
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device_, buffer_, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = ctx.memory_type_(req.memoryTypeBits);
    check(vkAllocateMemory(device_, &ai, nullptr, &memory_), "vkAllocateMemory");
    check(vkBindBufferMemory(device_, buffer_, memory_, 0), "vkBindBufferMemory");
    check(vkMapMemory(device_, memory_, 0, VK_WHOLE_SIZE, 0, &mapped_), "vkMapMemory");
}

Buffer::Buffer(Buffer&& o) noexcept
    : device_(o.device_), buffer_(o.buffer_), memory_(o.memory_), mapped_(o.mapped_),
      bytes_(o.bytes_) {
    o.buffer_ = VK_NULL_HANDLE;
    o.memory_ = VK_NULL_HANDLE;
    o.mapped_ = nullptr;
}

Buffer::~Buffer() {
    if (!device_) return;
    if (memory_) {
        vkUnmapMemory(device_, memory_);
        vkFreeMemory(device_, memory_, nullptr);
    }
    if (buffer_) vkDestroyBuffer(device_, buffer_, nullptr);
}

Kernel::Kernel(Context& ctx, const char* glsl, const char* tag, std::uint32_t buffers,
               std::uint32_t push_bytes)
    : device_(ctx.device_), buffers_(buffers), push_bytes_(push_bytes) {
    std::vector<VkDescriptorSetLayoutBinding> binds(buffers);
    for (std::uint32_t i = 0; i < buffers; ++i) {
        binds[i].binding = i;
        binds[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        binds[i].descriptorCount = 1;
        binds[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = buffers;
    li.pBindings = binds.data();
    check(vkCreateDescriptorSetLayout(device_, &li, nullptr, &set_layout_), "set layout");

    VkPushConstantRange pr{VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &set_layout_;
    pl.pushConstantRangeCount = push_bytes ? 1 : 0;
    pl.pPushConstantRanges = &pr;
    check(vkCreatePipelineLayout(device_, &pl, nullptr, &layout_), "pipeline layout");

    const auto spv = compile(glsl, tag);
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = spv.size() * sizeof(std::uint32_t);
    mi.pCode = spv.data();
    VkShaderModule mod{};
    check(vkCreateShaderModule(device_, &mi, nullptr, &mod), "shader module");
    VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cp.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cp.stage.module = mod;
    cp.stage.pName = "main";
    cp.layout = layout_;
    const VkResult r = vkCreateComputePipelines(device_, ctx.pcache_(), 1, &cp, nullptr, &pipeline_);
    vkDestroyShaderModule(device_, mod, nullptr);
    check(r, "compute pipeline");

    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, buffers};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 1;
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &ps;
    check(vkCreateDescriptorPool(device_, &dp, nullptr, &pool_), "descriptor pool");
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = pool_;
    da.descriptorSetCount = 1;
    da.pSetLayouts = &set_layout_;
    check(vkAllocateDescriptorSets(device_, &da, &set_), "descriptor set");
}

Kernel::~Kernel() {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
}

void Kernel::bind(std::span<Buffer* const> buffers) {
    if (buffers.size() != buffers_) throw std::runtime_error("Kernel::bind: wrong buffer count");
    std::vector<VkDescriptorBufferInfo> infos(buffers_);
    std::vector<VkWriteDescriptorSet> writes(buffers_);
    for (std::uint32_t i = 0; i < buffers_; ++i) {
        infos[i] = {buffers[i]->handle(), 0, VK_WHOLE_SIZE};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = set_;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &infos[i];
    }
    vkUpdateDescriptorSets(device_, buffers_, writes.data(), 0, nullptr);
}

void Kernel::dispatch(VkCommandBuffer cmd, const void* push, std::uint32_t gx,
                      std::uint32_t gy, std::uint32_t gz) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
    if (push_bytes_) vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes_, push);
    vkCmdDispatch(cmd, gx, gy, gz);
}

}  // namespace spatium::viewer::compute
