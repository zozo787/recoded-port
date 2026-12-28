/*
 * The part of Vulkan 1.0 that gpu_vulkan.c uses, with the names and the layout
 * the specification gives, so that no SDK is needed to build. For 64-bit
 * machines only: every handle is a pointer there.
 */
#ifndef KH_VULKAN_PART_H
#define KH_VULKAN_PART_H

#include <stddef.h>
#include <stdint.h>

typedef void *VkHandle; /* all of them */
typedef uint32_t VkFlags;
typedef uint64_t VkDeviceSize;

enum { /* the kinds of structures */
    VK_APPLICATION_INFO = 0, VK_INSTANCE_CREATE_INFO = 1, VK_DEVICE_QUEUE_CREATE_INFO = 2, VK_DEVICE_CREATE_INFO = 3, VK_SUBMIT_INFO = 4,
    VK_MEMORY_ALLOCATE_INFO = 5, VK_MAPPED_MEMORY_RANGE = 6, VK_FENCE_CREATE_INFO = 8, VK_BUFFER_CREATE_INFO = 12, VK_SHADER_MODULE_CREATE_INFO = 16,
    VK_PIPELINE_SHADER_STAGE_CREATE_INFO = 18, VK_COMPUTE_PIPELINE_CREATE_INFO = 29, VK_PIPELINE_LAYOUT_CREATE_INFO = 30,
    VK_DESCRIPTOR_SET_LAYOUT_CREATE_INFO = 32, VK_DESCRIPTOR_POOL_CREATE_INFO = 33, VK_DESCRIPTOR_SET_ALLOCATE_INFO = 34,
    VK_WRITE_DESCRIPTOR_SET = 35, VK_COMMAND_POOL_CREATE_INFO = 39, VK_COMMAND_BUFFER_ALLOCATE_INFO = 40, VK_COMMAND_BUFFER_BEGIN_INFO = 42,
    VK_MEMORY_BARRIER = 46
};
enum { VK_DEVICE_INTEGRATED = 1, VK_DEVICE_DISCRETE = 2, VK_DEVICE_VIRTUAL = 3, VK_DEVICE_CPU = 4 };
enum { VK_QUEUE_COMPUTE = 2 };
enum { VK_MEMORY_DEVICE_LOCAL = 1, VK_MEMORY_HOST_VISIBLE = 2, VK_MEMORY_HOST_COHERENT = 4, VK_MEMORY_HOST_CACHED = 8 };
enum { VK_BUFFER_TRANSFER_SRC = 1, VK_BUFFER_TRANSFER_DST = 2, VK_BUFFER_UNIFORM = 16, VK_BUFFER_STORAGE = 32 };
enum { VK_DESCRIPTOR_STORAGE_BUFFER = 7, VK_DESCRIPTOR_UNIFORM_BUFFER_DYNAMIC = 8 };
enum { VK_SHADER_STAGE_COMPUTE = 32, VK_BIND_POINT_COMPUTE = 1 };
enum { VK_STAGE_COMPUTE_SHADER = 0x800, VK_STAGE_TRANSFER = 0x1000, VK_STAGE_HOST = 0x4000 };
enum { VK_ACCESS_SHADER_READ = 0x20, VK_ACCESS_SHADER_WRITE = 0x40, VK_ACCESS_TRANSFER_READ = 0x800, VK_ACCESS_TRANSFER_WRITE = 0x1000,
       VK_ACCESS_HOST_READ = 0x2000 };
#define VK_ALL (~(uint64_t)0)

typedef struct { int sType; const void *pNext; const char *app; uint32_t appVersion; const char *engine; uint32_t engineVersion, apiVersion; } VkApplicationInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; const VkApplicationInfo *app; uint32_t layerCount; const char *const *layers; uint32_t extensionCount; const char *const *extensions; } VkInstanceCreateInfo;
typedef struct { uint32_t apiVersion, driverVersion, vendorID, deviceID; int deviceType; char deviceName[256]; uint8_t uuid[16]; uint32_t limits[133]; } VkPhysicalDeviceProperties;
enum { VK_MAX_STORAGE_BUFFER_RANGE = 8, VK_MAX_PER_STAGE_DESCRIPTOR_STORAGE_BUFFERS = 20 }; /* where they are in limits */
typedef struct { VkFlags flags; uint32_t count, timestampBits, granularity[3]; } VkQueueFamilyProperties;
typedef struct { uint32_t typeCount; struct { VkFlags flags; uint32_t heap; } types[32]; uint32_t heapCount; struct { VkDeviceSize size; VkFlags flags; } heaps[16]; } VkPhysicalDeviceMemoryProperties;
typedef struct { char name[256]; uint32_t version; } VkExtensionProperties;
typedef struct { int sType; const void *pNext; VkFlags flags; uint32_t family, count; const float *priorities; } VkDeviceQueueCreateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; uint32_t queueCount; const VkDeviceQueueCreateInfo *queues; uint32_t layerCount; const char *const *layers; uint32_t extensionCount; const char *const *extensions; const void *features; } VkDeviceCreateInfo;
typedef struct { int sType; const void *pNext; uint32_t waitCount; const VkHandle *waits; const VkFlags *stages; uint32_t commandCount; const VkHandle *commands; uint32_t signalCount; const VkHandle *signals; } VkSubmitInfo;
typedef struct { int sType; const void *pNext; VkDeviceSize size; uint32_t type; } VkMemoryAllocateInfo;
typedef struct { int sType; const void *pNext; VkHandle memory; VkDeviceSize offset, size; } VkMappedMemoryRange;
typedef struct { VkDeviceSize size, alignment; uint32_t types; } VkMemoryRequirements;
typedef struct { int sType; const void *pNext; VkFlags flags; } VkFenceCreateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; VkDeviceSize size; VkFlags usage; int sharing; uint32_t familyCount; const uint32_t *families; } VkBufferCreateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; size_t codeSize; const uint32_t *code; } VkShaderModuleCreateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; int stage; VkHandle module; const char *name; const void *constants; } VkPipelineShaderStageCreateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; VkPipelineShaderStageCreateInfo stage; VkHandle layout, base; int32_t baseIndex; } VkComputePipelineCreateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; uint32_t setCount; const VkHandle *sets; uint32_t constantCount; const void *constants; } VkPipelineLayoutCreateInfo;
typedef struct { uint32_t binding; int type; uint32_t count; VkFlags stages; const VkHandle *samplers; } VkDescriptorSetLayoutBinding;
typedef struct { int sType; const void *pNext; VkFlags flags; uint32_t count; const VkDescriptorSetLayoutBinding *bindings; } VkDescriptorSetLayoutCreateInfo;
typedef struct { int type; uint32_t count; } VkDescriptorPoolSize;
typedef struct { int sType; const void *pNext; VkFlags flags; uint32_t maxSets, sizeCount; const VkDescriptorPoolSize *sizes; } VkDescriptorPoolCreateInfo;
typedef struct { int sType; const void *pNext; VkHandle pool; uint32_t count; const VkHandle *layouts; } VkDescriptorSetAllocateInfo;
typedef struct { VkHandle buffer; VkDeviceSize offset, range; } VkDescriptorBufferInfo;
typedef struct { int sType; const void *pNext; VkHandle set; uint32_t binding, element, count; int type; const void *images; const VkDescriptorBufferInfo *buffers; const VkHandle *views; } VkWriteDescriptorSet;
typedef struct { int sType; const void *pNext; VkFlags flags; uint32_t family; } VkCommandPoolCreateInfo;
typedef struct { int sType; const void *pNext; VkHandle pool; int level; uint32_t count; } VkCommandBufferAllocateInfo;
typedef struct { int sType; const void *pNext; VkFlags flags; const void *inheritance; } VkCommandBufferBeginInfo;
typedef struct { int sType; const void *pNext; VkFlags from, to; } VkMemoryBarrier;
typedef struct { VkDeviceSize from, to, size; } VkBufferCopy;

typedef void (*VkFunction)(void);
/* The functions: what each gives, its name without "vk", what it takes. */
#define VULKAN_INSTANCE(F) \
    F(int, EnumeratePhysicalDevices, (VkHandle instance, uint32_t *count, VkHandle *devices)) \
    F(void, GetPhysicalDeviceProperties, (VkHandle chip, VkPhysicalDeviceProperties *)) \
    F(void, GetPhysicalDeviceQueueFamilyProperties, (VkHandle chip, uint32_t *count, VkQueueFamilyProperties *)) \
    F(void, GetPhysicalDeviceMemoryProperties, (VkHandle chip, VkPhysicalDeviceMemoryProperties *)) \
    F(int, EnumerateDeviceExtensionProperties, (VkHandle chip, const char *layer, uint32_t *count, VkExtensionProperties *)) \
    F(int, CreateDevice, (VkHandle chip, const VkDeviceCreateInfo *, const void *, VkHandle *)) \
    F(void, GetDeviceQueue, (VkHandle device, uint32_t family, uint32_t index, VkHandle *)) \
    F(int, CreateBuffer, (VkHandle device, const VkBufferCreateInfo *, const void *, VkHandle *)) \
    F(void, GetBufferMemoryRequirements, (VkHandle device, VkHandle buffer, VkMemoryRequirements *)) \
    F(int, AllocateMemory, (VkHandle device, const VkMemoryAllocateInfo *, const void *, VkHandle *)) \
    F(int, BindBufferMemory, (VkHandle device, VkHandle buffer, VkHandle memory, VkDeviceSize offset)) \
    F(int, MapMemory, (VkHandle device, VkHandle memory, VkDeviceSize offset, VkDeviceSize size, VkFlags, void **)) \
    F(int, InvalidateMappedMemoryRanges, (VkHandle device, uint32_t count, const VkMappedMemoryRange *)) \
    F(int, CreateShaderModule, (VkHandle device, const VkShaderModuleCreateInfo *, const void *, VkHandle *)) \
    F(int, CreateDescriptorSetLayout, (VkHandle device, const VkDescriptorSetLayoutCreateInfo *, const void *, VkHandle *)) \
    F(int, CreatePipelineLayout, (VkHandle device, const VkPipelineLayoutCreateInfo *, const void *, VkHandle *)) \
    F(int, CreateComputePipelines, (VkHandle device, VkHandle cache, uint32_t count, const VkComputePipelineCreateInfo *, const void *, VkHandle *)) \
    F(int, CreateDescriptorPool, (VkHandle device, const VkDescriptorPoolCreateInfo *, const void *, VkHandle *)) \
    F(int, AllocateDescriptorSets, (VkHandle device, const VkDescriptorSetAllocateInfo *, VkHandle *)) \
    F(void, UpdateDescriptorSets, (VkHandle device, uint32_t writes, const VkWriteDescriptorSet *, uint32_t copies, const void *)) \
    F(int, CreateCommandPool, (VkHandle device, const VkCommandPoolCreateInfo *, const void *, VkHandle *)) \
    F(int, AllocateCommandBuffers, (VkHandle device, const VkCommandBufferAllocateInfo *, VkHandle *)) \
    F(int, CreateFence, (VkHandle device, const VkFenceCreateInfo *, const void *, VkHandle *)) \
    F(int, ResetFences, (VkHandle device, uint32_t count, const VkHandle *)) \
    F(int, WaitForFences, (VkHandle device, uint32_t count, const VkHandle *, uint32_t all, uint64_t nanoseconds)) \
    F(int, QueueSubmit, (VkHandle queue, uint32_t count, const VkSubmitInfo *, VkHandle fence)) \
    F(int, BeginCommandBuffer, (VkHandle commands, const VkCommandBufferBeginInfo *)) \
    F(int, EndCommandBuffer, (VkHandle commands)) \
    F(void, CmdBindPipeline, (VkHandle commands, int point, VkHandle pipeline)) \
    F(void, CmdBindDescriptorSets, (VkHandle commands, int point, VkHandle layout, uint32_t first, uint32_t count, const VkHandle *, uint32_t offsets, const uint32_t *)) \
    F(void, CmdDispatch, (VkHandle commands, uint32_t x, uint32_t y, uint32_t z)) \
    F(void, CmdPipelineBarrier, (VkHandle commands, VkFlags from, VkFlags to, VkFlags, uint32_t count, const VkMemoryBarrier *, uint32_t buffers, const void *, uint32_t images, const void *)) \
    F(void, CmdCopyBuffer, (VkHandle commands, VkHandle from, VkHandle to, uint32_t count, const VkBufferCopy *))

#endif
