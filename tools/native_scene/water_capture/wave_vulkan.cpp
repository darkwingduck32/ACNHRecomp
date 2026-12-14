#include <vulkan/vulkan.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

#include "wave_field_spv.h"

struct Parameters {
    std::array<std::int32_t, 2> extent;
    std::array<std::int32_t, 2> height_step;
    std::array<std::int32_t, 2> normal_step;
    std::uint32_t repeat_axes;
    std::uint32_t toward_zero;
    float lag, height_gain, neighbor_gain, normal_scale;
    std::array<float, 2> normal_span;
    std::uint32_t phase{};
};
static_assert(sizeof(Parameters) == 60);

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed (" + std::to_string(result) + ")");
}

struct Buffer {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    void* mapped{};
};

class Compute {
public:
    Compute() = default;
    Compute(const Compute&) = delete;
    Compute& operator=(const Compute&) = delete;

    ~Compute() {
        if (device_) {
            vkDeviceWaitIdle(device_);
            for (const auto& buffer : buffers_) {
                if (buffer.mapped) vkUnmapMemory(device_, buffer.memory);
                if (buffer.buffer) vkDestroyBuffer(device_, buffer.buffer, nullptr);
                if (buffer.memory) vkFreeMemory(device_, buffer.memory, nullptr);
            }
            if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
            if (shader_) vkDestroyShaderModule(device_, shader_, nullptr);
            if (layout_) vkDestroyPipelineLayout(device_, layout_, nullptr);
            if (pool_) vkDestroyDescriptorPool(device_, pool_, nullptr);
            if (bindings_) vkDestroyDescriptorSetLayout(device_, bindings_, nullptr);
            if (commands_) vkDestroyCommandPool(device_, commands_, nullptr);
            vkDestroyDevice(device_, nullptr);
        }
        if (instance_) vkDestroyInstance(instance_, nullptr);
    }

    void initialize(VkDeviceSize bytes) {
        const VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "Native water field",
                                            1, nullptr, 0, VK_API_VERSION_1_0};
        VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instance_info.pApplicationInfo = &application;
        check(vkCreateInstance(&instance_info, nullptr, &instance_), "create instance");
        std::uint32_t device_count = 0;
        check(vkEnumeratePhysicalDevices(instance_, &device_count, nullptr), "count physical devices");
        std::vector<VkPhysicalDevice> candidates(device_count);
        check(vkEnumeratePhysicalDevices(instance_, &device_count, candidates.data()), "enumerate physical devices");
        for (VkPhysicalDevice candidate : candidates) {
            std::uint32_t count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
            for (std::uint32_t index = 0; index < count; ++index) {
                if (families[index].queueCount && (families[index].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                    physical_ = candidate;
                    family_ = index;
                    break;
                }
            }
            if (physical_) break;
        }
        if (!physical_) throw std::runtime_error("no Vulkan compute device");
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical_, &properties);
        if (bytes > properties.limits.maxStorageBufferRange)
            throw std::runtime_error("wave field exceeds the device storage range");
        std::cout << "device=" << properties.deviceName << '\n';

        const float priority = 1;
        const VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0,
                                                 family_, 1, &priority};
        VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        check(vkCreateDevice(physical_, &device_info, nullptr, &device_), "create device");
        vkGetDeviceQueue(device_, family_, 0, &queue_);
        VkCommandPoolCreateInfo command_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        command_info.queueFamilyIndex = family_;
        check(vkCreateCommandPool(device_, &command_info, nullptr, &commands_), "create command pool");
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = commands_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(device_, &allocate, &command_), "allocate command buffer");

        std::array<VkDescriptorSetLayoutBinding, 4> bindings;
        for (std::uint32_t index = 0; index < bindings.size(); ++index)
            bindings[index] = {index, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo binding_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        binding_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        binding_info.pBindings = bindings.data();
        check(vkCreateDescriptorSetLayout(device_, &binding_info, nullptr, &bindings_), "create set layout");
        const VkDescriptorPoolSize sizes{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, static_cast<std::uint32_t>(bindings.size())};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.maxSets = 1;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &sizes;
        check(vkCreateDescriptorPool(device_, &pool_info, nullptr, &pool_), "create descriptor pool");
        VkDescriptorSetAllocateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sets.descriptorPool = pool_;
        sets.descriptorSetCount = 1;
        sets.pSetLayouts = &bindings_;
        check(vkAllocateDescriptorSets(device_, &sets, &set_), "allocate descriptor set");

        std::array<VkDescriptorBufferInfo, 4> ranges;
        std::array<VkWriteDescriptorSet, 4> writes;
        for (std::uint32_t index = 0; index < buffers_.size(); ++index) {
            make_buffer(buffers_[index], bytes);
            ranges[index] = {buffers_[index].buffer, 0, bytes};
            writes[index] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, index, 0, 1,
                             VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &ranges[index], nullptr};
        }
        vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Parameters)};
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &bindings_;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push;
        check(vkCreatePipelineLayout(device_, &layout_info, nullptr, &layout_), "create pipeline layout");
        const VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0,
                                            sizeof(wave_field_spv), wave_field_spv};
        check(vkCreateShaderModule(device_, &code, nullptr, &shader_), "create shader module");
        VkComputePipelineCreateInfo pipeline_info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipeline_info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                               VK_SHADER_STAGE_COMPUTE_BIT, shader_, "main", nullptr};
        pipeline_info.layout = layout_;
        check(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline_),
              "create compute pipeline");
    }

    void run(Parameters parameters, std::span<const std::uint32_t> history,
             std::span<const std::uint32_t> injection, std::ostream& output) {
        std::memcpy(buffers_[0].mapped, history.data(), history.size_bytes());
        std::memcpy(buffers_[1].mapped, injection.data(), injection.size_bytes());
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                             VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        check(vkBeginCommandBuffer(command_, &begin), "begin command buffer");
        vkCmdBindPipeline(command_, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
        vkCmdBindDescriptorSets(command_, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
        dispatch(parameters);
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        parameters.phase = 1;
        dispatch(parameters);
        barrier(VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
        check(vkEndCommandBuffer(command_), "end command buffer");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command_;
        check(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "submit compute");
        check(vkDeviceWaitIdle(device_), "wait for compute");
        for (unsigned index : {2u, 3u})
            output.write(static_cast<const char*>(buffers_[index].mapped), history.size_bytes());
    }

private:
    void make_buffer(Buffer& buffer, VkDeviceSize size) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        check(vkCreateBuffer(device_, &info, nullptr, &buffer.buffer), "create buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer.buffer, &requirements);
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory);
        std::uint32_t type = 0;
        constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        while (type < memory.memoryTypeCount && (!(requirements.memoryTypeBits & (1u << type)) ||
               (memory.memoryTypes[type].propertyFlags & flags) != flags)) ++type;
        if (type == memory.memoryTypeCount) throw std::runtime_error("no coherent storage buffer memory");
        const VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, type};
        check(vkAllocateMemory(device_, &allocation, nullptr, &buffer.memory), "allocate buffer");
        check(vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0), "bind buffer");
        check(vkMapMemory(device_, buffer.memory, 0, size, 0, &buffer.mapped), "map buffer");
    }

    void dispatch(const Parameters& parameters) {
        vkCmdPushConstants(command_, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(parameters), &parameters);
        vkCmdDispatch(command_, (parameters.extent[0] + 7) / 8, (parameters.extent[1] + 7) / 8, 1);
    }

    void barrier(VkPipelineStageFlags destination, VkAccessFlags access) {
        const VkMemoryBarrier scope{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, access};
        vkCmdPipelineBarrier(command_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, destination, 0,
                             1, &scope, 0, nullptr, 0, nullptr);
    }

    VkInstance instance_{};
    VkPhysicalDevice physical_{};
    std::uint32_t family_{};
    VkDevice device_{};
    VkQueue queue_{};
    VkCommandPool commands_{};
    VkCommandBuffer command_{};
    VkDescriptorSetLayout bindings_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet set_{};
    VkPipelineLayout layout_{};
    VkShaderModule shader_{};
    VkPipeline pipeline_{};
    std::array<Buffer, 4> buffers_{};
};

int run(const std::filesystem::path& fixture, const std::filesystem::path& output) {
    std::ifstream file(fixture, std::ios::binary);
    std::array<char, 4> tag{};
    Parameters parameters{};
    file.read(tag.data(), tag.size());
    file.read(reinterpret_cast<char*>(&parameters), sizeof(parameters) - sizeof(parameters.phase));
    if (!file || tag != std::array{'N', 'W', 'F', '1'} || parameters.repeat_axes > 3 || parameters.toward_zero > 1)
        throw std::runtime_error("invalid wave field header");
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto extent = parameters.extent[axis];
        if (extent < 1 || extent > 1024 || parameters.height_step[axis] < 1 ||
            parameters.height_step[axis] > extent || parameters.normal_step[axis] < 1 ||
            parameters.normal_step[axis] > extent || parameters.normal_span[axis] <= 0 ||
            !std::isfinite(parameters.normal_span[axis]))
            throw std::runtime_error("invalid wave field extent or offset");
    }
    if (!std::isfinite(parameters.lag) || !std::isfinite(parameters.height_gain) ||
        !std::isfinite(parameters.neighbor_gain) || !std::isfinite(parameters.normal_scale))
        throw std::runtime_error("invalid wave field coefficient");
    const auto pixels = static_cast<std::size_t>(parameters.extent[0]) * parameters.extent[1];
    std::vector<std::uint32_t> history(pixels), injection(pixels);
    const auto bytes = pixels * sizeof(std::uint32_t);
    file.read(reinterpret_cast<char*>(history.data()), bytes);
    file.read(reinterpret_cast<char*>(injection.data()), bytes);
    if (!file || file.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("invalid wave field input length");
    std::ofstream result(output, std::ios::binary);
    if (!result) throw std::runtime_error("cannot open output");
    Compute compute;
    compute.initialize(bytes);
    compute.run(parameters, history, injection, result);
    result.close();
    if (!result) throw std::runtime_error("could not write output");
    return 0;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 3) {
        std::cerr << "usage: native_wave_field <input.nwf> <output.rg16>\n";
        return 2;
    }
    try {
        return run(argv[1], argv[2]);
    } catch (const std::exception& error) {
        std::cerr << "native_wave_field: " << error.what() << '\n';
        return 1;
    }
}
