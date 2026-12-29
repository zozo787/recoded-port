/*
 * The 3D drawn by the graphics chip (gpu.h), with Vulkan's compute programs, on
 * Windows and on a Mac. Windows has Vulkan with the chip's driver. macOS has
 * none: there it is MoltenVK, which the application brings along and which gives
 * the work to Metal. The library is opened when Vulkan is first chosen.
 *
 * vulkan_program.h is the program, compiled beforehand (tools/shader_spirv.py).
 */
#include "gpu.h"
#include "vulkan_part.h"
#include "vulkan_program.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void *open_library(const char *path)
{
    return (void *)LoadLibraryA(path ? path : "vulkan-1.dll");
}

static void *function_in(void *library, const char *name)
{
    return (void *)GetProcAddress((HMODULE)library, name);
}
#else
#include <dlfcn.h>
static void *open_library(const char *path)
{
#if defined(__APPLE__)
    setenv("MVK_CONFIG_FAST_MATH_ENABLED", "0", 1); /* as in mac/gpu_metal.c */
    setenv("MVK_CONFIG_LOG_LEVEL", "1", 0);         /* errors only */
    return dlopen(path ? path : "@executable_path/../Frameworks/libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
#else
    return dlopen(path ? path : "libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
}

static void *function_in(void *library, const char *name)
{
    return dlsym(library, name);
}
#endif

#define DECLARED(R, name, takes) static R (*vk##name) takes;
VULKAN_INSTANCE(DECLARED)

#define PIXELS (342 * 4 * 192 * 4)
#define SET_BYTES 256 /* for the settings of each run: every chip can begin one there */
#define MOST_RUNS (2 * GPU_TEXTURES + 1)

/* A list of numbers of 32 bits: written by the processor, kept by the chip, or read back. */
typedef struct {
    VkHandle buffer, memory;
    void *here;
    int coherent, on_chip;
} List;
enum { IN_SETTINGS, IN_HEADS, IN_POINTS, IN_TILES, IN_TEXELS, IN_CUTS, IN_MEMORY, LISTS }; /* the program's bindings; what it writes comes after */
static List lists[LISTS], picture, back;
static VkHandle device, queue, layout, commands, fence, draw, make, cut, sets[3]; /* sets: by what is written, texels, cuts, picture */
static VkPhysicalDeviceMemoryProperties memories;

static int list_new(List *l, VkDeviceSize bytes, VkFlags usage, const VkFlags *wanted)
{
    VkBufferCreateInfo b = {.sType = VK_BUFFER_CREATE_INFO, .size = bytes, .usage = usage};
    VkMemoryRequirements needs;
    if (vkCreateBuffer(device, &b, 0, &l->buffer))
        return 0;
    vkGetBufferMemoryRequirements(device, l->buffer, &needs);
    for (; *wanted; wanted++) /* the best kind first */
        for (uint32_t i = 0; i < memories.typeCount; i++) {
            VkFlags is = memories.types[i].flags;
            VkMemoryAllocateInfo a = {.sType = VK_MEMORY_ALLOCATE_INFO, .size = needs.size, .type = i};
            if (!(needs.types >> i & 1) || (is & *wanted) != *wanted || vkAllocateMemory(device, &a, 0, &l->memory))
                continue;
            l->coherent = (is & VK_MEMORY_HOST_COHERENT) != 0;
            l->on_chip = (is & VK_MEMORY_DEVICE_LOCAL) != 0;
            return !vkBindBufferMemory(device, l->buffer, l->memory, 0)
                   && (!(*wanted & VK_MEMORY_HOST_VISIBLE) || !vkMapMemory(device, l->memory, 0, VK_ALL, 0, &l->here));
        }
    return 0;
}

static const VkFlags written[] = {VK_MEMORY_HOST_VISIBLE | VK_MEMORY_HOST_COHERENT | VK_MEMORY_DEVICE_LOCAL,
                                  VK_MEMORY_HOST_VISIBLE | VK_MEMORY_HOST_COHERENT, 0},
                     kept[] = {VK_MEMORY_DEVICE_LOCAL, VK_MEMORY_HOST_VISIBLE, 0},
                     reread[] = {VK_MEMORY_HOST_VISIBLE | VK_MEMORY_HOST_CACHED | VK_MEMORY_DEVICE_LOCAL,
                                 VK_MEMORY_HOST_VISIBLE | VK_MEMORY_HOST_CACHED, VK_MEMORY_HOST_VISIBLE | VK_MEMORY_HOST_COHERENT, 0};

static int make_lists(void)
{
    static const unsigned numbers[LISTS] = {MOST_RUNS * SET_BYTES / 4, GPU_HEADS, GPU_POINTS, GPU_TILES, GPU_TEXELS, GPU_TEXELS, GPU_MEMORY / 4};
    for (int i = 0; i < LISTS; i++)
        if (!list_new(&lists[i], numbers[i] * 4ull, i == IN_SETTINGS ? VK_BUFFER_UNIFORM : VK_BUFFER_STORAGE, i == IN_TEXELS || i == IN_CUTS ? kept : written))
            return 0;
    /* Where the chip and the processor share their memory, the picture is drawn
       where it is read; elsewhere it is copied at the end. */
    return list_new(&back, PIXELS * 4ull, VK_BUFFER_STORAGE | VK_BUFFER_TRANSFER_DST, reread)
           && (back.on_chip || list_new(&picture, PIXELS * 4ull, VK_BUFFER_STORAGE | VK_BUFFER_TRANSFER_SRC, kept));
}

static int make_sets(VkHandle of)
{
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_UNIFORM_BUFFER_DYNAMIC, 3}, {VK_DESCRIPTOR_STORAGE_BUFFER, 3 * LISTS}};
    VkDescriptorPoolCreateInfo p = {.sType = VK_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 3, .sizeCount = 2, .sizes = sizes};
    VkHandle pool, layouts[3] = {of, of, of};
    VkDescriptorSetAllocateInfo a = {.sType = VK_DESCRIPTOR_SET_ALLOCATE_INFO, .count = 3, .layouts = layouts};
    if (vkCreateDescriptorPool(device, &p, 0, &pool))
        return 0;
    a.pool = pool;
    if (vkAllocateDescriptorSets(device, &a, sets))
        return 0;
    const List *to[] = {&lists[IN_TEXELS], &lists[IN_CUTS], back.on_chip ? &back : &picture};
    for (int s = 0; s < 3; s++)
        for (uint32_t i = 0; i <= LISTS; i++) {
            VkDescriptorBufferInfo b = {i < LISTS ? lists[i].buffer : to[s]->buffer, 0, i == IN_SETTINGS ? GPU_PARAMS * 4 : VK_ALL};
            VkWriteDescriptorSet w = {.sType = VK_WRITE_DESCRIPTOR_SET, .set = sets[s], .binding = i, .count = 1, .buffers = &b,
                                      .type = i == IN_SETTINGS ? VK_DESCRIPTOR_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_STORAGE_BUFFER};
            vkUpdateDescriptorSets(device, 1, &w, 0, 0);
        }
    return 1;
}

static VkHandle pipeline(const unsigned *code, size_t bytes, const char *entry)
{
    VkShaderModuleCreateInfo m = {.sType = VK_SHADER_MODULE_CREATE_INFO, .codeSize = bytes, .code = code};
    VkComputePipelineCreateInfo p = {.sType = VK_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout, .baseIndex = -1,
                                     .stage = {.sType = VK_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE, .name = entry}};
    VkHandle made = 0;
    return vkCreateShaderModule(device, &m, 0, &p.stage.module) || vkCreateComputePipelines(device, 0, 1, &p, 0, &made) ? 0 : made;
}

static int make_programs(void)
{
    VkDescriptorSetLayoutBinding b[LISTS + 1];
    VkHandle set;
    for (uint32_t i = 0; i <= LISTS; i++)
        b[i] = (VkDescriptorSetLayoutBinding){i, i == IN_SETTINGS ? VK_DESCRIPTOR_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE, 0};
    VkDescriptorSetLayoutCreateInfo s = {.sType = VK_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .count = LISTS + 1, .bindings = b};
    if (vkCreateDescriptorSetLayout(device, &s, 0, &set))
        return 0;
    VkPipelineLayoutCreateInfo l = {.sType = VK_PIPELINE_LAYOUT_CREATE_INFO, .setCount = 1, .sets = &set};
    return !vkCreatePipelineLayout(device, &l, 0, &layout) && (make = pipeline(spirv_make, sizeof spirv_make, "make"))
           && (cut = pipeline(spirv_cut, sizeof spirv_cut, "cut")) && (draw = pipeline(spirv_draw, sizeof spirv_draw, "draw")) && make_sets(set);
}

/* The chip that is likely the quickest: 0 when none can. */
static VkHandle best_chip(VkHandle instance, uint32_t *family, char *name, unsigned size)
{
    VkHandle chips[16], best = 0;
    uint32_t count = 16;
    int most = 0;
    if (vkEnumeratePhysicalDevices(instance, &count, chips) < 0)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties is;
        VkQueueFamilyProperties families[16];
        uint32_t queues = 16, with = 0;
        vkGetPhysicalDeviceProperties(chips[i], &is);
        vkGetPhysicalDeviceQueueFamilyProperties(chips[i], &queues, families);
        while (with < queues && !(families[with].flags & VK_QUEUE_COMPUTE))
            with++;
        int worth = is.deviceType == VK_DEVICE_DISCRETE ? 4 : is.deviceType == VK_DEVICE_INTEGRATED ? 3
                    : is.deviceType != VK_DEVICE_CPU ? 2 : getenv("KH_GPU") != 0; /* the processor posing as a chip: for the tests */
        if (worth <= most || with == queues || is.limits[VK_MAX_STORAGE_BUFFER_RANGE] < GPU_TEXELS * 4u
            || is.limits[VK_MAX_PER_STAGE_DESCRIPTOR_STORAGE_BUFFERS] < LISTS)
            continue;
        most = worth, best = chips[i], *family = with;
        snprintf(name, size, "%.100s", is.deviceName);
    }
    return best;
}

static int open_device(VkHandle chip, uint32_t family)
{
    static const char portable[] = "VK_KHR_portability_subset"; /* MoltenVK wants it asked for */
    float first = 1;
    const char *extension = portable;
    uint32_t count = 0;
    VkExtensionProperties *all = 0;
    VkDeviceQueueCreateInfo q = {.sType = VK_DEVICE_QUEUE_CREATE_INFO, .family = family, .count = 1, .priorities = &first};
    VkDeviceCreateInfo d = {.sType = VK_DEVICE_CREATE_INFO, .queueCount = 1, .queues = &q, .extensions = &extension};
    vkEnumerateDeviceExtensionProperties(chip, 0, &count, 0);
    if (count && (all = calloc(count, sizeof *all)) && vkEnumerateDeviceExtensionProperties(chip, 0, &count, all) >= 0)
        for (uint32_t i = 0; i < count; i++)
            if (!strcmp(all[i].name, portable))
                d.extensionCount = 1;
    free(all);
    if (vkCreateDevice(chip, &d, 0, &device))
        return 0;
    vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo p = {.sType = VK_COMMAND_POOL_CREATE_INFO, .flags = 2 /* begun again each time */, .family = family};
    VkCommandBufferAllocateInfo c = {.sType = VK_COMMAND_BUFFER_ALLOCATE_INFO, .count = 1};
    VkFenceCreateInfo f = {.sType = VK_FENCE_CREATE_INFO};
    return !vkCreateCommandPool(device, &p, 0, &c.pool) && !vkAllocateCommandBuffers(device, &c, &commands) && !vkCreateFence(device, &f, 0, &fence);
}

static int vulkan_open(char *what, unsigned size)
{
    void *library = open_library(getenv("KH_VULKAN"));
    VkFunction (*get)(VkHandle, const char *) = 0;
    if (library)
        get = (VkFunction(*)(VkHandle, const char *))function_in(library, "vkGetInstanceProcAddr");
    int (*create)(const VkInstanceCreateInfo *, const void *, VkHandle *) = 0;
    if (get)
        create = (int (*)(const VkInstanceCreateInfo *, const void *, VkHandle *))get(0, "vkCreateInstance");
    if (!create) {
        snprintf(what, size, "there is no Vulkan here");
        return 0;
    }
    VkApplicationInfo app = {.sType = VK_APPLICATION_INFO, .app = "Re:coded", .apiVersion = 1u << 22};
    VkInstanceCreateInfo i = {.sType = VK_INSTANCE_CREATE_INFO, .app = &app};
    VkHandle instance = 0, chip;
    int went = create(&i, 0, &instance);
    if (went) {
        snprintf(what, size, "Vulkan does not start (%d)", went);
        return 0;
    }
#define FOUND(R, name, takes) \
    if (!(vk##name = (R(*) takes)get(instance, "vk" #name))) { \
        snprintf(what, size, "Vulkan has no " #name); \
        return 0; \
    }
    VULKAN_INSTANCE(FOUND)
    char name[104];
    uint32_t family;
    if (!(chip = best_chip(instance, &family, name, sizeof name))) {
        snprintf(what, size, "no chip for Vulkan");
        return 0;
    }
    vkGetPhysicalDeviceMemoryProperties(chip, &memories);
    if (!open_device(chip, family))
        snprintf(what, size, "%s does not start", name);
    else if (!make_lists())
        snprintf(what, size, "no room in %s", name);
    else if (!make_programs())
        snprintf(what, size, "%s refuses the program", name);
    else {
        snprintf(what, size, "%s", name);
        return 1;
    }
    return 0;
}

/* What was written there is seen by what comes next. */
static void then(VkFlags stage, VkFlags wrote, VkFlags next, VkFlags reads)
{
    VkMemoryBarrier b = {.sType = VK_MEMORY_BARRIER, .from = wrote, .to = reads};
    vkCmdPipelineBarrier(commands, stage, next, 0, 1, &b, 0, 0, 0, 0);
}

/* Runs a program over so many pixels. */
static void run(VkHandle with, VkHandle set, const unsigned *params, int width, int height, uint32_t *runs)
{
    uint32_t at = (*runs)++ * SET_BYTES;
    memcpy((char *)lists[IN_SETTINGS].here + at, params, GPU_PARAMS * 4);
    vkCmdBindPipeline(commands, VK_BIND_POINT_COMPUTE, with);
    vkCmdBindDescriptorSets(commands, VK_BIND_POINT_COMPUTE, layout, 0, 1, &set, 1, &at);
    vkCmdDispatch(commands, (uint32_t)(width + 7) / 8, (uint32_t)(height + 7) / 8, 1);
}

static int vulkan_begin(const GpuFrame *g)
{
    unsigned params[GPU_PARAMS];
    uint32_t runs = 0;
    VkCommandBufferBeginInfo b = {.sType = VK_COMMAND_BUFFER_BEGIN_INFO, .flags = 1 /* for one time */};
    memcpy(params, g->params, sizeof params);
    memcpy(lists[IN_HEADS].here, g->heads, g->head_count * 4ull);
    memcpy(lists[IN_POINTS].here, g->points, g->point_count * 4ull);
    memcpy(lists[IN_TILES].here, g->tiles, g->tile_count * 4ull);
    if (g->memory)
        memcpy(lists[IN_MEMORY].here, g->memory, GPU_MEMORY);
    if (vkBeginCommandBuffer(commands, &b))
        return 0;
    for (int step = 0; step < 1 + (g->params[3] != 0) && g->texture_count; step++) {
        for (int i = 0; i < g->texture_count; i++) {
            const GpuTexture *t = &g->textures[i];
            params[12] = t->at, params[13] = t->param, params[14] = t->palbase, params[15] = t->width;
            run(step ? cut : make, sets[step], params, (int)t->width, (int)t->height, &runs);
        }
        then(VK_STAGE_COMPUTE_SHADER, VK_ACCESS_SHADER_WRITE, VK_STAGE_COMPUTE_SHADER, VK_ACCESS_SHADER_READ);
    }
    run(draw, sets[2], params, g->width, g->height, &runs);
    if (back.on_chip) {
        then(VK_STAGE_COMPUTE_SHADER, VK_ACCESS_SHADER_WRITE, VK_STAGE_HOST, VK_ACCESS_HOST_READ);
    } else {
        VkBufferCopy all = {.size = (VkDeviceSize)(g->width * g->height) * 4};
        then(VK_STAGE_COMPUTE_SHADER, VK_ACCESS_SHADER_WRITE, VK_STAGE_TRANSFER, VK_ACCESS_TRANSFER_READ);
        vkCmdCopyBuffer(commands, picture.buffer, back.buffer, 1, &all);
        then(VK_STAGE_TRANSFER, VK_ACCESS_TRANSFER_WRITE, VK_STAGE_HOST, VK_ACCESS_HOST_READ);
    }
    VkSubmitInfo s = {.sType = VK_SUBMIT_INFO, .commandCount = 1, .commands = &commands};
    return !vkEndCommandBuffer(commands) && !vkResetFences(device, 1, &fence) && !vkQueueSubmit(queue, 1, &s, fence);
}

static const unsigned *vulkan_end(void)
{
    VkMappedMemoryRange whole = {.sType = VK_MAPPED_MEMORY_RANGE, .memory = back.memory, .size = VK_ALL};
    if (vkWaitForFences(device, 1, &fence, 1, 10000000000ull) || (!back.coherent && vkInvalidateMappedMemoryRanges(device, 1, &whole)))
        return 0;
    return back.here;
}

#if defined(__APPLE__)
#define NAME "Vulkan (MoltenVK)"
#else
#define NAME "Vulkan"
#endif
const GpuEngine gpu_vulkan = {NAME, vulkan_open, vulkan_begin, vulkan_end};
