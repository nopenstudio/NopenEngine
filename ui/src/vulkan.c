#include "nopenui/icon.h"
#define NUI_ICON_PRIMITIVES_ONLY
#include "icon_geometry.h"
#include "nopenui/vulkan.h"
#include "ui_shaders.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NUI_VERTEX_LIMIT 2000000u
#define DAMAGE_HISTORY 8u

typedef struct {
    VkImageView view;
    VkFramebuffer framebuffer;
    VkSemaphore rendered;
    uint64_t frame;
} swap_image;

typedef struct {
    VkSwapchainKHR chain;
    VkRenderPass pass, load_pass;
    VkPipeline pipeline;
    swap_image *images;
    uint32_t count;
    VkExtent2D extent;
    uint32_t srgb;
    uint64_t frame;
    VkRect2D history[DAMAGE_HISTORY];
} swap_resources;

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *mapped;
    VkDeviceSize capacity;
    VkBool32 coherent;
} vertex_buffer;

typedef struct {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkFramebuffer framebuffer;
    VkDescriptorSet descriptor;
} glass_image;

typedef struct {
    glass_image source, blurred;
    VkSampler sampler;
    VkDescriptorSet normal;
    VkDescriptorPool pool;
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout layout;
    VkPipeline pipeline;
    VkRenderPass pass;
    VkExtent2D extent;
    uint32_t cached_prefix;
    int valid;
} glass_cache;

struct nui_vk {
    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice physical;
    VkPhysicalDeviceProperties properties;
    VkDevice device;
    uint32_t family;
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer command;
    VkSemaphore acquired;
    VkFence submitted;
    VkPipelineLayout pipeline_layout;
    VkDescriptorSetLayout icon_layout;
    VkDescriptorPool icon_pool;
    VkDescriptorSet icon_set;
    glass_cache glass;
    glass_image atlas, wallpaper;
    swap_resources swap;
    vertex_buffer vertices, readback, icons;
    VkImage offscreen_image;
    VkDeviceMemory offscreen_memory;
    int offscreen, shapes;
    uint32_t width, height;
    uint64_t encode_ns;
    int recreate;
    VkBool32 incremental_present;
    nui_vk_shape_v1 *previous;
    uint32_t previous_count, previous_capacity, draw_calls;
    int retained;
};

static void destroy_swap(VkDevice device, swap_resources *swap)
{
    for (uint32_t i = 0; i < swap->count; ++i) {
        vkDestroyFramebuffer(device, swap->images[i].framebuffer, NULL);
        vkDestroyImageView(device, swap->images[i].view, NULL);
        vkDestroySemaphore(device, swap->images[i].rendered, NULL);
    }
    free(swap->images);
    vkDestroyPipeline(device, swap->pipeline, NULL);
    vkDestroyRenderPass(device, swap->load_pass, NULL);
    vkDestroyRenderPass(device, swap->pass, NULL);
    if (swap->chain)
        vkDestroySwapchainKHR(device, swap->chain, NULL);
    *swap = (swap_resources){0};
}

static void destroy_buffer(VkDevice device, vertex_buffer *buffer)
{
    if (buffer->mapped)
        vkUnmapMemory(device, buffer->memory);
    vkDestroyBuffer(device, buffer->buffer, NULL);
    vkFreeMemory(device, buffer->memory, NULL);
    *buffer = (vertex_buffer){0};
}

static void destroy_sampled_image(nui_vk *vk, glass_image *image)
{
    vkDestroyImageView(vk->device, image->view, NULL);
    vkDestroyImage(vk->device, image->image, NULL);
    vkFreeMemory(vk->device, image->memory, NULL);
    *image = (glass_image){0};
}

static void destroy_glass(nui_vk *vk)
{
    glass_cache *cache = &vk->glass;
    glass_image *images[] = {&cache->source, &cache->blurred};
    for (unsigned i = 0; i < 2; ++i) {
        glass_image *image = images[i];
        vkDestroyFramebuffer(vk->device, image->framebuffer, NULL);
        destroy_sampled_image(vk, image);
    }
    vkDestroyPipeline(vk->device, cache->pipeline, NULL);
    vkDestroyRenderPass(vk->device, cache->pass, NULL);
    vkDestroyPipelineLayout(vk->device, cache->layout, NULL);
    vkDestroyDescriptorPool(vk->device, cache->pool, NULL);
    vkDestroyDescriptorSetLayout(vk->device, cache->set_layout, NULL);
    vkDestroySampler(vk->device, cache->sampler, NULL);
    *cache = (glass_cache){0};
}

void nui_vk_destroy(nui_vk *vk)
{
    if (!vk)
        return;
    if (vk->device) {
        vkDeviceWaitIdle(vk->device);
        destroy_buffer(vk->device, &vk->vertices);
        destroy_glass(vk);
        destroy_sampled_image(vk, &vk->atlas);
        destroy_sampled_image(vk, &vk->wallpaper);
        destroy_swap(vk->device, &vk->swap);
        destroy_buffer(vk->device, &vk->readback);
        vkDestroyImage(vk->device, vk->offscreen_image, NULL);
        vkFreeMemory(vk->device, vk->offscreen_memory, NULL);
        vkDestroyPipelineLayout(vk->device, vk->pipeline_layout, NULL);
        vkDestroyDescriptorPool(vk->device, vk->icon_pool, NULL);
        vkDestroyDescriptorSetLayout(vk->device, vk->icon_layout, NULL);
        destroy_buffer(vk->device, &vk->icons);
        vkDestroyFence(vk->device, vk->submitted, NULL);
        vkDestroySemaphore(vk->device, vk->acquired, NULL);
        vkDestroyCommandPool(vk->device, vk->pool, NULL);
        vkDestroyDevice(vk->device, NULL);
    }
    if (vk->instance) {
        if (vk->surface)
            vkDestroySurfaceKHR(vk->instance, vk->surface, NULL);
        vkDestroyInstance(vk->instance, NULL);
    }
    free(vk->previous);
    free(vk);
}

static VkResult queue_family(VkPhysicalDevice physical, VkSurfaceKHR surface, uint32_t *out)
{
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, NULL);
    if (!count)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    VkQueueFamilyProperties *families = calloc(count, sizeof(*families));
    if (!families)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families);
    VkResult status = VK_ERROR_FEATURE_NOT_PRESENT;
    for (uint32_t index = 0; index < count; ++index) {
        if (!families[index].queueCount || !(families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT))
            continue;
        if (!surface) {
            *out = index;
            status = VK_SUCCESS;
            break;
        }
        VkBool32 present = VK_FALSE;
        status = vkGetPhysicalDeviceSurfaceSupportKHR(physical, index, surface, &present);
        if (status != VK_SUCCESS || present) {
            if (status == VK_SUCCESS)
                *out = index;
            break;
        }
        status = VK_ERROR_FEATURE_NOT_PRESENT;
    }
    free(families);
    return status;
}

static VkResult device_swapchain_support(VkPhysicalDevice physical, VkSurfaceKHR surface)
{
    uint32_t count;
    VkResult status = vkEnumerateDeviceExtensionProperties(physical, NULL, &count, NULL);
    if (status != VK_SUCCESS)
        return status;
    if (!count)
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkExtensionProperties *extensions = calloc(count, sizeof(*extensions));
    if (!extensions)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    status = vkEnumerateDeviceExtensionProperties(physical, NULL, &count, extensions);
    int found = 0;
    if (status == VK_SUCCESS)
        for (uint32_t index = 0; index < count; ++index)
            found |= strcmp(extensions[index].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
    free(extensions);
    if (status != VK_SUCCESS)
        return status;
    if (!found)
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    status = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, NULL);
    if (status != VK_SUCCESS)
        return status;
    return count ? VK_SUCCESS : VK_ERROR_FORMAT_NOT_SUPPORTED;
}

static unsigned device_score(VkPhysicalDeviceType type, VkBool32 allow_software)
{
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 5;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 4;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return allow_software ? 3 : 0;
    case VK_PHYSICAL_DEVICE_TYPE_OTHER: return allow_software ? 2 : 0;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return allow_software ? 1 : 0;
    default: return 0;
    }
}

static VkResult choose_device(nui_vk *vk, VkBool32 allow_software)
{
    uint32_t count;
    VkResult status = vkEnumeratePhysicalDevices(vk->instance, &count, NULL);
    if (status != VK_SUCCESS || !count)
        return status == VK_SUCCESS ? VK_ERROR_INITIALIZATION_FAILED : status;
    VkPhysicalDevice *devices = calloc(count, sizeof(*devices));
    if (!devices)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    status = vkEnumeratePhysicalDevices(vk->instance, &count, devices);
    unsigned best = 0;
    if (status == VK_SUCCESS) {
        for (uint32_t index = 0; index < count; ++index) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(devices[index], &props);
            unsigned score = device_score(props.deviceType, allow_software);
            if (score <= best)
                continue;
            uint32_t family;
            status = queue_family(devices[index], vk->surface, &family);
            if (status == VK_ERROR_FEATURE_NOT_PRESENT)
                continue;
            if (status != VK_SUCCESS)
                break;
            if (vk->offscreen) {
                VkFormatProperties format;
                vkGetPhysicalDeviceFormatProperties(devices[index], VK_FORMAT_B8G8R8A8_SRGB, &format);
                if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT))
                    continue;
            } else {
                status = device_swapchain_support(devices[index], vk->surface);
                if (status == VK_ERROR_EXTENSION_NOT_PRESENT || status == VK_ERROR_FORMAT_NOT_SUPPORTED)
                    continue;
                if (status != VK_SUCCESS)
                    break;
            }
            vk->physical = devices[index];
            vk->properties = props;
            vk->family = family;
            best = score;
        }
        if (status == VK_SUCCESS || status == VK_ERROR_FEATURE_NOT_PRESENT ||
            status == VK_ERROR_EXTENSION_NOT_PRESENT || status == VK_ERROR_FORMAT_NOT_SUPPORTED)
            status = best ? VK_SUCCESS : VK_ERROR_FEATURE_NOT_PRESENT;
    }
    free(devices);
    return status;
}

static VkBool32 incremental_present(VkPhysicalDevice physical)
{
    uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, NULL) != VK_SUCCESS || !count)
        return VK_FALSE;
    VkExtensionProperties *properties = calloc(count, sizeof(*properties));
    if (!properties)
        return VK_FALSE;
    VkBool32 found = VK_FALSE;
    if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, properties) == VK_SUCCESS)
        for (uint32_t i = 0; i < count; ++i)
            if (!strcmp(properties[i].extensionName, VK_KHR_INCREMENTAL_PRESENT_EXTENSION_NAME))
                found = VK_TRUE;
    free(properties);
    return found;
}

static VkResult create_icon_geometry(nui_vk *vk);

static VkResult create_device(nui_vk *vk)
{
    float priority = 1;
    VkDeviceQueueCreateInfo queue = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = vk->family, .queueCount = 1, .pQueuePriorities = &priority
    };
    const char *extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_INCREMENTAL_PRESENT_EXTENSION_NAME};
    vk->incremental_present = !vk->offscreen && incremental_present(vk->physical);
    VkDeviceCreateInfo device = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue,
        .enabledExtensionCount = vk->offscreen ? 0u : 1u + vk->incremental_present,
        .ppEnabledExtensionNames = vk->offscreen ? NULL : extensions
    };
    VkResult status = vkCreateDevice(vk->physical, &device, NULL, &vk->device);
    if (status != VK_SUCCESS)
        return status;
    vkGetDeviceQueue(vk->device, vk->family, 0, &vk->queue);
    VkCommandPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = vk->family
    };
    status = vkCreateCommandPool(vk->device, &pool, NULL, &vk->pool);
    if (status != VK_SUCCESS)
        return status;
    VkCommandBufferAllocateInfo command = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = vk->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1
    };
    status = vkAllocateCommandBuffers(vk->device, &command, &vk->command);
    if (status != VK_SUCCESS)
        return status;
    VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (!vk->offscreen) {
        status = vkCreateSemaphore(vk->device, &sem, NULL, &vk->acquired);
        if (status != VK_SUCCESS)
            return status;
    }
    VkFenceCreateInfo fence = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT
    };
    status = vkCreateFence(vk->device, &fence, NULL, &vk->submitted);
    if (status != VK_SUCCESS)
        return status;
    status = create_icon_geometry(vk);
    if (status != VK_SUCCESS)
        return status;
    VkPushConstantRange range = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .size = 12};
    VkPipelineLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &vk->icon_layout,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &range
    };
    return vkCreatePipelineLayout(vk->device, &layout, NULL, &vk->pipeline_layout);
}

static VkResult create_renderer(const nui_vk_host *host, VkBool32 allow_software, nui_vk **out)
{
    if (!out || (host && (!host->surface || (host->extension_count && !host->extensions))))
        return VK_ERROR_INITIALIZATION_FAILED;
    nui_vk *vk = calloc(1, sizeof(*vk));
    if (!vk)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    vk->previous_capacity = 262144;
    vk->previous = malloc(sizeof(*vk->previous) * vk->previous_capacity);
    if (!vk->previous) {
        free(vk);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    vk->offscreen = !host;
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "NopenUI",
        .pEngineName = "NopenEngine", .apiVersion = VK_API_VERSION_1_0
    };
    VkInstanceCreateInfo inst = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
        .enabledExtensionCount = host ? host->extension_count : 0,
        .ppEnabledExtensionNames = host ? host->extensions : NULL
    };
    VkResult status = vkCreateInstance(&inst, NULL, &vk->instance);
    if (status == VK_SUCCESS && host)
        status = host->surface(host->user, vk->instance, &vk->surface);
    if (status == VK_SUCCESS)
        status = choose_device(vk, allow_software);
    if (status == VK_SUCCESS)
        status = create_device(vk);
    if (status != VK_SUCCESS) {
        nui_vk_destroy(vk);
        return status;
    }
    *out = vk;
    return VK_SUCCESS;
}

VkResult nui_vk_create(const nui_vk_host *host, nui_vk **out)
{
    if (!host)
        return VK_ERROR_INITIALIZATION_FAILED;
    return create_renderer(host, host->allow_software, out);
}

VkResult nui_vk_create_offscreen(VkBool32 allow_software, nui_vk **out)
{
    return create_renderer(NULL, allow_software, out);
}

const VkPhysicalDeviceProperties *nui_vk_device(const nui_vk *vk)
{
    return vk ? &vk->properties : NULL;
}

void nui_vk_resize(nui_vk *vk)
{
    if (vk)
        vk->recreate = 1;
}

static VkResult surface_format(nui_vk *vk, VkSurfaceFormatKHR *out)
{
    uint32_t count;
    VkResult status = vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical, vk->surface, &count, NULL);
    if (status != VK_SUCCESS || !count)
        return status == VK_SUCCESS ? VK_ERROR_FORMAT_NOT_SUPPORTED : status;
    VkSurfaceFormatKHR *formats = calloc(count, sizeof(*formats));
    if (!formats)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    status = vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical, vk->surface, &count, formats);
    if (status == VK_SUCCESS) {
        const VkFormat preferences[] = {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB,
                                        VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
        int found = 0;
        if (count == 1 && formats[0].format == VK_FORMAT_UNDEFINED &&
            formats[0].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            *out = (VkSurfaceFormatKHR){preferences[0], formats[0].colorSpace};
            found = 1;
        }
        for (size_t preference = 0; !found && preference < sizeof(preferences) / sizeof(preferences[0]); ++preference) {
            for (uint32_t i = 0; i < count; ++i) {
                if (formats[i].format == preferences[preference] &&
                    formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                    *out = formats[i];
                    found = 1;
                    break;
                }
            }
        }
        if (!found)
            status = VK_ERROR_FORMAT_NOT_SUPPORTED;
    }
    free(formats);
    return status;
}

static VkResult render_pass(nui_vk *vk, swap_resources *swap, VkFormat format, int load, int sampled)
{
    VkAttachmentDescription attachment = {
        .format = format, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = load
            ? (vk->offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
            : VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = sampled ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : vk->offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
    };
    VkAttachmentReference reference = {.attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1, .pColorAttachments = &reference
    };
    VkSubpassDependency dependencies[] = {
        {.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                         (vk->offscreen ? VK_PIPELINE_STAGE_TRANSFER_BIT : 0),
         .srcAccessMask = vk->offscreen ? VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0,
         .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        {.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT}
    };
    if (vk->offscreen) {
        dependencies[0].srcStageMask |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[0].srcAccessMask |= VK_ACCESS_SHADER_READ_BIT;
        dependencies[1].dstStageMask |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].dstAccessMask |= VK_ACCESS_SHADER_READ_BIT;
    }
    VkRenderPassCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1,
        .pAttachments = &attachment, .subpassCount = 1, .pSubpasses = &subpass,
        .dependencyCount = vk->offscreen ? 2u : 1u, .pDependencies = dependencies
    };
    return vkCreateRenderPass(vk->device, &info, NULL, load ? &swap->load_pass : &swap->pass);
}

static VkResult render_pipeline(nui_vk *vk, swap_resources *swap, int glass)
{
    VkShaderModule vert = VK_NULL_HANDLE, frag = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo shader = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = vk->shapes ? sizeof(nui_shape_vert_spv) : sizeof(nui_vert_spv),
        .pCode = vk->shapes ? nui_shape_vert_spv : nui_vert_spv
    };
    VkResult status = vkCreateShaderModule(vk->device, &shader, NULL, &vert);
    if (status != VK_SUCCESS)
        return status;
    shader.codeSize = glass ? sizeof(nui_glass_frag_spv) : vk->shapes ? sizeof(nui_shape_frag_spv) : sizeof(nui_frag_spv);
    shader.pCode = glass ? nui_glass_frag_spv : vk->shapes ? nui_shape_frag_spv : nui_frag_spv;
    status = vkCreateShaderModule(vk->device, &shader, NULL, &frag);
    if (status != VK_SUCCESS) {
        vkDestroyShaderModule(vk->device, vert, NULL);
        return status;
    }
    VkPipelineShaderStageCreateInfo stages[] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = vert, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = frag, .pName = "main"}
    };
    VkVertexInputBindingDescription binding = {
        .stride = vk->shapes ? sizeof(nui_vk_shape_v1) : sizeof(nui_vk_vertex),
        .inputRate = vk->shapes ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX
    };
    VkVertexInputAttributeDescription attributes[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(nui_vk_vertex, position)},
        {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(nui_vk_vertex, color)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(nui_vk_vertex, center_offset)},
        {3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(nui_vk_vertex, half_size)},
        {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(nui_vk_vertex, radius)}
    };
    VkVertexInputAttributeDescription instance[11];
    for (uint32_t i = 0; i < 11; ++i)
        instance[i] = (VkVertexInputAttributeDescription){i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, i * 16};
    _Static_assert(sizeof(nui_vk_shape_v1) == 11 * 16, "shape vertex ABI");
    VkPipelineVertexInputStateCreateInfo input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = vk->shapes ? 11u : 5u,
        .pVertexAttributeDescriptions = vk->shapes ? instance : attributes
    };
    VkPipelineInputAssemblyStateCreateInfo assembly = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
    };
    VkPipelineViewportStateCreateInfo viewport = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1
    };
    VkPipelineRasterizationStateCreateInfo raster = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1
    };
    VkPipelineMultisampleStateCreateInfo samples = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT
    };
    VkPipelineColorBlendAttachmentState attachment = {
        .blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT
    };
    VkPipelineColorBlendStateCreateInfo blend = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &attachment
    };
    const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = states
    };
    VkGraphicsPipelineCreateInfo pipeline = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
        .pVertexInputState = &input, .pInputAssemblyState = &assembly, .pViewportState = &viewport,
        .pRasterizationState = &raster, .pMultisampleState = &samples, .pColorBlendState = &blend,
        .pDynamicState = &dynamic, .layout = glass ? vk->glass.layout : vk->pipeline_layout, .renderPass = swap->pass
    };
    status = vkCreateGraphicsPipelines(vk->device, VK_NULL_HANDLE, 1, &pipeline, NULL, &swap->pipeline);
    vkDestroyShaderModule(vk->device, frag, NULL);
    vkDestroyShaderModule(vk->device, vert, NULL);
    return status;
}

static VkResult create_images(nui_vk *vk, swap_resources *swap, VkFormat format)
{
    uint32_t count;
    VkResult status = vkGetSwapchainImagesKHR(vk->device, swap->chain, &count, NULL);
    if (status != VK_SUCCESS || !count)
        return status == VK_SUCCESS ? VK_ERROR_INITIALIZATION_FAILED : status;
    VkImage *images = calloc(count, sizeof(*images));
    swap->images = calloc(count, sizeof(*swap->images));
    if (!images || !swap->images) {
        free(images);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    status = vkGetSwapchainImagesKHR(vk->device, swap->chain, &count, images);
    if (status != VK_SUCCESS) {
        free(images);
        return status;
    }
    swap->count = count;
    VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < count; ++i) {
        swap_image *target = &swap->images[i];
        VkImageViewCreateInfo view = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1}
        };
        status = vkCreateImageView(vk->device, &view, NULL, &target->view);
        if (status != VK_SUCCESS)
            break;
        VkFramebufferCreateInfo framebuffer = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = swap->pass,
            .attachmentCount = 1, .pAttachments = &target->view, .layers = 1,
            .width = swap->extent.width, .height = swap->extent.height
        };
        status = vkCreateFramebuffer(vk->device, &framebuffer, NULL, &target->framebuffer);
        if (status != VK_SUCCESS)
            break;
        status = vkCreateSemaphore(vk->device, &sem, NULL, &target->rendered);
        if (status != VK_SUCCESS)
            break;
    }
    free(images);
    return status;
}

static uint32_t clamp_extent(uint32_t size, uint32_t min, uint32_t max)
{
    return size < min ? min : (size > max ? max : size);
}

static VkResult create_swap(nui_vk *vk, uint32_t width, uint32_t height)
{
    VkSurfaceCapabilitiesKHR caps;
    VkResult status = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk->physical, vk->surface, &caps);
    if (status != VK_SUCCESS)
        return status;
    swap_resources next = {0};
    next.extent = caps.currentExtent;
    if (next.extent.width == UINT32_MAX)
        next.extent = (VkExtent2D){clamp_extent(width, caps.minImageExtent.width, caps.maxImageExtent.width),
                                   clamp_extent(height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    if (!next.extent.width || !next.extent.height)
        return VK_NOT_READY;
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    VkSurfaceFormatKHR format;
    status = surface_format(vk, &format);
    if (status != VK_SUCCESS)
        return status;
    next.srgb = format.format == VK_FORMAT_B8G8R8A8_SRGB || format.format == VK_FORMAT_R8G8B8A8_SRGB;
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount)
        count = caps.maxImageCount;
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    while (alpha < VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR && !(caps.supportedCompositeAlpha & alpha))
        alpha = (VkCompositeAlphaFlagBitsKHR)(alpha << 1);
    if (vk->swap.chain) {
        status = vkDeviceWaitIdle(vk->device);
        if (status != VK_SUCCESS)
            return status;
    }
    VkSwapchainCreateInfoKHR swap = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = vk->surface, .minImageCount = count, .imageFormat = format.format,
        .imageColorSpace = format.colorSpace, .imageExtent = next.extent, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform, .compositeAlpha = alpha, .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE, .oldSwapchain = vk->swap.chain
    };
    status = vkCreateSwapchainKHR(vk->device, &swap, NULL, &next.chain);
    /* Vulkan retires oldSwapchain even when creation fails. */
    destroy_swap(vk->device, &vk->swap);
    if (status == VK_SUCCESS)
        status = render_pass(vk, &next, format.format, 0, 0);
    if (status == VK_SUCCESS)
        status = render_pass(vk, &next, format.format, 1, 0);
    if (status == VK_SUCCESS)
        status = render_pipeline(vk, &next, 0);
    if (status == VK_SUCCESS)
        status = create_images(vk, &next, format.format);
    if (status != VK_SUCCESS) {
        destroy_swap(vk->device, &next);
        return status;
    }
    vk->swap = next;
    vk->retained = 0;
    vk->width = width;
    vk->height = height;
    vk->recreate = 0;
    return VK_SUCCESS;
}

static VkResult reserve_buffer(nui_vk *vk, vertex_buffer *target, VkDeviceSize bytes, VkBufferUsageFlags usage)
{
    if (target->capacity >= bytes)
        return VK_SUCCESS;
    VkDeviceSize capacity = 65536;
    while (capacity < bytes)
        capacity *= 2;
    vertex_buffer buffer = {.capacity = capacity};
    VkBufferCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = capacity,
        .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE
    };
    VkResult status = vkCreateBuffer(vk->device, &info, NULL, &buffer.buffer);
    if (status != VK_SUCCESS)
        return status;
    VkMemoryRequirements required;
    vkGetBufferMemoryRequirements(vk->device, buffer.buffer, &required);
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(vk->physical, &memory);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        VkMemoryPropertyFlags flags = memory.memoryTypes[i].propertyFlags;
        if (!(required.memoryTypeBits & (1u << i)) || !(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
            continue;
        type = i;
        buffer.coherent = (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
        if (buffer.coherent)
            break;
    }
    if (type == UINT32_MAX) {
        destroy_buffer(vk->device, &buffer);
        return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    VkMemoryAllocateInfo allocation = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = required.size, .memoryTypeIndex = type
    };
    status = vkAllocateMemory(vk->device, &allocation, NULL, &buffer.memory);
    if (status == VK_SUCCESS)
        status = vkBindBufferMemory(vk->device, buffer.buffer, buffer.memory, 0);
    if (status == VK_SUCCESS)
        status = vkMapMemory(vk->device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped);
    if (status != VK_SUCCESS) {
        destroy_buffer(vk->device, &buffer);
        return status;
    }
    destroy_buffer(vk->device, target);
    *target = buffer;
    return VK_SUCCESS;
}

static VkResult create_icon_geometry(nui_vk *vk)
{
    _Static_assert(sizeof(nui_icon_primitive_v1) == 32 &&
                   offsetof(nui_icon_primitive_v1, kind) == 28, "std430 icon primitive");
    VkResult status = reserve_buffer(vk, &vk->icons, sizeof(icon_primitives), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    if (status != VK_SUCCESS)
        return status;
    memcpy(vk->icons.mapped, icon_primitives, sizeof(icon_primitives));
    if (!vk->icons.coherent) {
        VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                     .memory = vk->icons.memory, .size = VK_WHOLE_SIZE};
        status = vkFlushMappedMemoryRanges(vk->device, 1, &range);
        if (status != VK_SUCCESS)
            return status;
    }

    VkDescriptorSetLayoutBinding binding = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                                             VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &binding
    };
    status = vkCreateDescriptorSetLayout(vk->device, &layout, NULL, &vk->icon_layout);
    if (status != VK_SUCCESS)
        return status;
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
    VkDescriptorPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1,
        .poolSizeCount = 1, .pPoolSizes = &size
    };
    status = vkCreateDescriptorPool(vk->device, &pool, NULL, &vk->icon_pool);
    if (status != VK_SUCCESS)
        return status;
    VkDescriptorSetAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = vk->icon_pool,
        .descriptorSetCount = 1, .pSetLayouts = &vk->icon_layout
    };
    status = vkAllocateDescriptorSets(vk->device, &allocate, &vk->icon_set);
    if (status == VK_SUCCESS) {
        VkDescriptorBufferInfo info = {vk->icons.buffer, 0, sizeof(icon_primitives)};
        VkWriteDescriptorSet write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = vk->icon_set,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &info
        };
        vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    }
    return status;
}

static VkResult make_sampled_image(nui_vk *vk, glass_image *image, VkExtent2D extent, VkFormat format,
                                   VkImageUsageFlags usage)
{
    VkImageCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = format, .extent = {extent.width, extent.height, 1},
        .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT
    };
    VkResult status = vkCreateImage(vk->device, &info, NULL, &image->image);
    if (status != VK_SUCCESS)
        return status;
    VkMemoryRequirements need;
    VkPhysicalDeviceMemoryProperties memory;
    vkGetImageMemoryRequirements(vk->device, image->image, &need);
    vkGetPhysicalDeviceMemoryProperties(vk->physical, &memory);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
        if (need.memoryTypeBits & (1u << i)) {
            type = i;
            if (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
                break;
        }
    if (type == UINT32_MAX)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    VkMemoryAllocateInfo allocation = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = need.size, .memoryTypeIndex = type
    };
    status = vkAllocateMemory(vk->device, &allocation, NULL, &image->memory);
    if (status == VK_SUCCESS)
        status = vkBindImageMemory(vk->device, image->image, image->memory, 0);
    if (status != VK_SUCCESS)
        return status;
    VkImageViewCreateInfo view = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = info.format,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1}
    };
    return vkCreateImageView(vk->device, &view, NULL, &image->view);
}

static VkResult make_glass_image(nui_vk *vk, glass_image *image)
{
    glass_cache *cache = &vk->glass;
    VkResult status = make_sampled_image(vk, image, cache->extent, VK_FORMAT_B8G8R8A8_SRGB,
                                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    if (status != VK_SUCCESS)
        return status;
    VkFramebufferCreateInfo framebuffer = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = cache->pass,
        .attachmentCount = 1, .pAttachments = &image->view, .layers = 1,
        .width = cache->extent.width, .height = cache->extent.height
    };
    return vkCreateFramebuffer(vk->device, &framebuffer, NULL, &image->framebuffer);
}

static VkResult create_glass(nui_vk *vk)
{
    glass_cache *cache = &vk->glass;
    cache->extent = (VkExtent2D){(vk->width + 3) / 4, (vk->height + 3) / 4};
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}
    };
    VkDescriptorSetLayoutCreateInfo set = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = bindings
    };
    VkResult status = vkCreateDescriptorSetLayout(vk->device, &set, NULL, &cache->set_layout);
    VkPushConstantRange range = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .size = 12};
    VkDescriptorSetLayout pipeline_sets[] = {vk->icon_layout, cache->set_layout};
    VkPipelineLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2,
        .pSetLayouts = pipeline_sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &range
    };
    if (status == VK_SUCCESS)
        status = vkCreatePipelineLayout(vk->device, &layout, NULL, &cache->layout);
    swap_resources pass = {0};
    if (status == VK_SUCCESS)
        status = render_pass(vk, &pass, VK_FORMAT_B8G8R8A8_SRGB, 0, 1);
    cache->pass = pass.pass;
    if (status == VK_SUCCESS)
        status = render_pipeline(vk, &pass, 1);
    cache->pipeline = pass.pipeline;
    if (status == VK_SUCCESS)
        status = make_glass_image(vk, &cache->source);
    if (status == VK_SUCCESS)
        status = make_glass_image(vk, &cache->blurred);
    VkSamplerCreateInfo sampler = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
    };
    if (status == VK_SUCCESS)
        status = vkCreateSampler(vk->device, &sampler, NULL, &cache->sampler);
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 9};
    VkDescriptorPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 3,
        .poolSizeCount = 1, .pPoolSizes = &size
    };
    if (status == VK_SUCCESS)
        status = vkCreateDescriptorPool(vk->device, &pool, NULL, &cache->pool);
    VkDescriptorSetLayout layouts[] = {cache->set_layout, cache->set_layout, cache->set_layout};
    VkDescriptorSetAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = cache->pool,
        .descriptorSetCount = 3, .pSetLayouts = layouts
    };
    VkDescriptorSet sets[3];
    if (status == VK_SUCCESS)
        status = vkAllocateDescriptorSets(vk->device, &allocate, sets);
    if (status != VK_SUCCESS) {
        destroy_glass(vk);
        return status;
    }
    cache->source.descriptor = sets[0];
    cache->blurred.descriptor = sets[1];
    VkImageView texture = vk->atlas.view ? vk->atlas.view : vk->wallpaper.view;
    cache->normal = texture ? sets[2] : VK_NULL_HANDLE;
    VkImageView views[] = {cache->source.view, cache->blurred.view, texture};
    for (unsigned i = 0; i < (texture ? 3u : 2u); ++i) {
        VkDescriptorImageInfo info[] = {
            {cache->sampler, views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {cache->sampler, vk->atlas.view ? vk->atlas.view : views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {cache->sampler, vk->wallpaper.view ? vk->wallpaper.view : views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
        };
        VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[i], .dstBinding = 0,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &info[0]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[i], .dstBinding = 1,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &info[1]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[i], .dstBinding = 2,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &info[2]}
        };
        vkUpdateDescriptorSets(vk->device, 3, writes, 0, NULL);
    }
    return VK_SUCCESS;
}

static VkResult upload_vertices(nui_vk *vk, const void *vertices, uint32_t count, const nui_vk_shape_v1 *extra)
{
    VkDeviceSize bytes = (VkDeviceSize)count * (vk->shapes ? sizeof(nui_vk_shape_v1) : sizeof(nui_vk_vertex));
    if (bytes) {
        VkDeviceSize required = bytes + (extra ? sizeof(*extra) : 0);
        if (vk->shapes && required <= (VkDeviceSize)(vk->previous_capacity + 1) * sizeof(nui_vk_shape_v1))
            required = (VkDeviceSize)(vk->previous_capacity + 1) * sizeof(nui_vk_shape_v1);
        VkResult status = reserve_buffer(vk, &vk->vertices, required, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        if (status != VK_SUCCESS)
            return status;
        memcpy(vk->vertices.mapped, vertices, (size_t)bytes);
        if (extra)
            memcpy((unsigned char *)vk->vertices.mapped + bytes, extra, sizeof(*extra));
        if (!vk->vertices.coherent) {
            VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                         .memory = vk->vertices.memory, .size = VK_WHOLE_SIZE};
            status = vkFlushMappedMemoryRanges(vk->device, 1, &range);
            if (status != VK_SUCCESS)
                return status;
        }
    }
    return VK_SUCCESS;
}

static VkRect2D unite(VkRect2D a, VkRect2D b)
{
    if (!a.extent.width || !a.extent.height)
        return b;
    if (!b.extent.width || !b.extent.height)
        return a;
    uint32_t x1 = (uint32_t)a.offset.x + a.extent.width, y1 = (uint32_t)a.offset.y + a.extent.height;
    uint32_t bx1 = (uint32_t)b.offset.x + b.extent.width, by1 = (uint32_t)b.offset.y + b.extent.height;
    if (bx1 > x1) x1 = bx1;
    if (by1 > y1) y1 = by1;
    if (b.offset.x < a.offset.x) a.offset.x = b.offset.x;
    if (b.offset.y < a.offset.y) a.offset.y = b.offset.y;
    a.extent = (VkExtent2D){x1 - (uint32_t)a.offset.x, y1 - (uint32_t)a.offset.y};
    return a;
}

static VkRect2D full_rect(const nui_vk *vk)
{
    return (VkRect2D){.extent = vk->swap.extent};
}

/* Conservative pixel bounds of exactly the quad produced by shape.vert,
 * including antialiasing, glyph spans, clips and shifted Gaussian shadow. */
static VkRect2D bounds(const nui_vk_shape_v1 *shape, VkExtent2D extent)
{
    float bleed = shape->radii[0] < 0 ? 0 : shape->effect[2] > 0 ? shape->effect[2] * 3.6f + 1 : 1;
    uint32_t xy[2][2];
    for (unsigned axis = 0; axis < 2; ++axis) {
        float begin = shape->box[axis] - bleed;
        float end = shape->box[axis] + shape->box[axis+2] + bleed + (axis && shape->radii[0] >= 0 ? shape->effect[2] : 0);
        if (!isfinite(begin) || !isfinite(end) || !isfinite(shape->clip[axis]) || !isfinite(shape->clip[axis+2]))
            return (VkRect2D){.extent = extent};
        if (begin < shape->clip[axis]) begin = shape->clip[axis];
        if (end > shape->clip[axis+2]) end = shape->clip[axis+2];
        uint32_t limit = axis ? extent.height : extent.width;
        if (end <= begin || end <= 0 || begin >= limit)
            return (VkRect2D){0};
        xy[axis][0] = begin <= 0 ? 0 : (uint32_t)begin;
        xy[axis][1] = end >= limit ? limit : (uint32_t)end + (end != (float)(uint32_t)end);
    }
    return (VkRect2D){{(int32_t)xy[0][0], (int32_t)xy[1][0]},
                      {xy[0][1]-xy[0][0], xy[1][1]-xy[1][0]}};
}

static VkRect2D batch_damage(const nui_vk *vk, const nui_vk_shape_v1 *shapes, uint32_t count)
{
    if (!vk->retained || vk->width != vk->swap.extent.width || vk->height != vk->swap.extent.height)
        return full_rect(vk);
    uint32_t first = 0, before = vk->previous_count, after = count;
    while (first < before && first < after && !memcmp(&vk->previous[first], &shapes[first], sizeof(*shapes)))
        ++first;
    while (before > first && after > first && !memcmp(&vk->previous[before-1], &shapes[after-1], sizeof(*shapes))) {
        --before;
        --after;
    }
    VkRect2D damage = {0};
    if (before == after) {
        for (uint32_t i = first; i < before; ++i)
            if (memcmp(&vk->previous[i], &shapes[i], sizeof(*shapes))) {
                damage = unite(damage, bounds(&vk->previous[i], vk->swap.extent));
                damage = unite(damage, bounds(&shapes[i], vk->swap.extent));
            }
    } else {
        for (uint32_t i = first; i < before; ++i)
            damage = unite(damage, bounds(&vk->previous[i], vk->swap.extent));
        for (uint32_t i = first; i < after; ++i)
            damage = unite(damage, bounds(&shapes[i], vk->swap.extent));
    }
    return damage;
}

static void remember_batch(nui_vk *vk, const nui_vk_shape_v1 *batch, uint32_t count)
{
    if (count > vk->previous_capacity) {
        /* Larger external batches remain valid but require a full repaint. */
        vk->retained = 0;
        vk->previous_count = 0;
        return;
    }
    if (count)
        memcpy(vk->previous, batch, (size_t)count * sizeof(*batch));
    vk->previous_count = count;
    vk->retained = 1;
}

static int partial_rect(const nui_vk *vk, VkRect2D rect)
{
    return rect.extent.width != vk->swap.extent.width || rect.extent.height != vk->swap.extent.height;
}

static void draw_batch(nui_vk *vk, VkRenderPass pass, VkFramebuffer framebuffer, VkExtent2D extent,
                       VkRect2D scissor, VkDescriptorSet descriptor, uint32_t first, uint32_t count,
                       int load, float width, float height)
{
    VkClearValue clear = {.color.float32 = {0, 0, 0, 1}};
    VkRenderPassBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = framebuffer,
        .renderArea = scissor, .clearValueCount = 1, .pClearValues = &clear
    };
    vkCmdBeginRenderPass(vk->command, &begin, VK_SUBPASS_CONTENTS_INLINE);
    if (load) {
        VkClearAttachment background = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .clearValue = clear};
        VkClearRect area = {.rect = scissor, .layerCount = 1};
        vkCmdClearAttachments(vk->command, 1, &background, 1, &area);
    }
    if (count) {
        VkViewport viewport = {.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1};
        VkDeviceSize offset = 0;
        VkPipelineLayout layout = descriptor ? vk->glass.layout : vk->pipeline_layout;
        struct { float x, y; uint32_t srgb; } params = {2.0f / width, 2.0f / height, vk->swap.srgb};
        vkCmdBindPipeline(vk->command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          descriptor ? vk->glass.pipeline : vk->swap.pipeline);
        if (vk->shapes)
            vkCmdBindDescriptorSets(vk->command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &vk->icon_set, 0, NULL);
        if (descriptor)
            vkCmdBindDescriptorSets(vk->command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &descriptor, 0, NULL);
        vkCmdSetViewport(vk->command, 0, 1, &viewport);
        vkCmdSetScissor(vk->command, 0, 1, &scissor);
        vkCmdPushConstants(vk->command, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(params), &params);
        vkCmdBindVertexBuffers(vk->command, 0, 1, &vk->vertices.buffer, &offset);
        vkCmdDraw(vk->command, vk->shapes ? 6 : count, vk->shapes ? count : 1, 0, first);
        ++vk->draw_calls;
    }
    vkCmdEndRenderPass(vk->command);
}

static VkResult record(nui_vk *vk, uint32_t image, uint32_t count, VkRect2D scissor, int load,
                       uint32_t backdrop, int refresh_blur)
{
    VkResult status = vkResetCommandBuffer(vk->command, 0);
    if (status != VK_SUCCESS)
        return status;
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
    };
    status = vkBeginCommandBuffer(vk->command, &begin);
    if (status != VK_SUCCESS)
        return status;
    if (refresh_blur) {
        glass_cache *cache = &vk->glass;
        VkRect2D full = {.extent = cache->extent};
        draw_batch(vk, cache->pass, cache->source.framebuffer, cache->extent, full, cache->normal,
                   0, backdrop, 0, (float)vk->width, (float)vk->height);
        draw_batch(vk, cache->pass, cache->blurred.framebuffer, cache->extent, full, cache->source.descriptor,
                   count, 1, 0, (float)cache->extent.width, (float)cache->extent.height);
    }
    draw_batch(vk, load ? vk->swap.load_pass : vk->swap.pass, vk->swap.images[image].framebuffer,
               vk->swap.extent, scissor, backdrop ? vk->glass.blurred.descriptor : vk->shapes ? vk->glass.normal : VK_NULL_HANDLE,
               0, count, load, (float)vk->width, (float)vk->height);
    if (vk->offscreen) {
        VkBufferImageCopy region = {
            .bufferOffset = ((VkDeviceSize)(uint32_t)scissor.offset.y * vk->width +
                             (uint32_t)scissor.offset.x) * 4,
            .bufferRowLength = vk->width,
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageOffset = {scissor.offset.x, scissor.offset.y, 0},
            .imageExtent = {scissor.extent.width, scissor.extent.height, 1}
        };
        vkCmdCopyImageToBuffer(vk->command, vk->offscreen_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               vk->readback.buffer, 1, &region);
        VkBufferMemoryBarrier barrier = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = vk->readback.buffer, .size = VK_WHOLE_SIZE
        };
        vkCmdPipelineBarrier(vk->command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 0, NULL, 1, &barrier, 0, NULL);
    }
    return vkEndCommandBuffer(vk->command);
}

static uint64_t nanoseconds(void)
{
    struct timespec now;
#ifdef __ANDROID__
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
#else
    if (!timespec_get(&now, TIME_UTC))
#endif
        return 0;
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}

static uint64_t elapsed(uint64_t start)
{
    uint64_t end = nanoseconds();
    return end > start ? end - start : 0;
}

uint64_t nui_vk_encode_ns(const nui_vk *vk)
{
    return vk ? vk->encode_ns : 0;
}

static VkResult draw(nui_vk *vk, uint32_t width, uint32_t height, const void *vertices,
                     uint32_t count, int shapes, VkBool32 paced)
{
    if (vk)
        vk->draw_calls = 0;
    if (!vk || vk->offscreen || (count && !vertices) || count > NUI_VERTEX_LIMIT || (!shapes && count % 3))
        return VK_ERROR_INITIALIZATION_FAILED;
    if (!width || !height)
        return VK_NOT_READY;
    VkResult status = paced ? vkGetFenceStatus(vk->device, vk->submitted) :
        vkWaitForFences(vk->device, 1, &vk->submitted, VK_TRUE, 100000000);
    if (status == VK_TIMEOUT || status == VK_NOT_READY)
        return VK_NOT_READY;
    if (status != VK_SUCCESS)
        return status;
    if (vk->shapes != shapes) {
        vk->shapes = shapes;
        vk->recreate = 1;
    }
    if (vk->recreate || !vk->swap.chain || width != vk->width || height != vk->height) {
        status = create_swap(vk, width, height);
        if (status == VK_ERROR_OUT_OF_DATE_KHR)
            return VK_NOT_READY;
        if (status != VK_SUCCESS)
            return status;
    }
    VkRect2D damage = shapes ? batch_damage(vk, vertices, count) : full_rect(vk);
    if (!damage.extent.width || !damage.extent.height) {
        remember_batch(vk, vertices, count);
        vk->encode_ns = 0;
        return VK_SUCCESS;
    }
    uint32_t image;
    status = vkAcquireNextImageKHR(vk->device, vk->swap.chain, paced ? 0 : 100000000,
                                   vk->acquired, VK_NULL_HANDLE, &image);
    if (status == VK_ERROR_OUT_OF_DATE_KHR) {
        vk->recreate = 1;
        return VK_NOT_READY;
    }
    if (status == VK_TIMEOUT || status == VK_NOT_READY)
        return VK_NOT_READY;
    if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR)
        return status;
    int suboptimal = status == VK_SUBOPTIMAL_KHR;
    uint64_t started = nanoseconds();
    status = upload_vertices(vk, vertices, count, NULL);
    vk->encode_ns = elapsed(started);
    if (status != VK_SUCCESS)
        return status;
    swap_image *target = &vk->swap.images[image];
    uint64_t frame = vk->swap.frame + 1;
    VkRect2D repaint = full_rect(vk);
    if (shapes && target->frame && frame - target->frame <= DAMAGE_HISTORY) {
        repaint = damage;
        for (uint64_t i = target->frame + 1; i < frame; ++i)
            repaint = unite(repaint, vk->swap.history[i % DAMAGE_HISTORY]);
    }
    started = nanoseconds();
    status = record(vk, image, count, repaint, partial_rect(vk, repaint), 0, 0);
    vk->encode_ns += elapsed(started);
    if (status != VK_SUCCESS)
        return status;
    status = vkResetFences(vk->device, 1, &vk->submitted);
    if (status != VK_SUCCESS)
        return status;
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphore rendered = vk->swap.images[image].rendered;
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1, .pWaitSemaphores = &vk->acquired, .pWaitDstStageMask = &stage,
        .commandBufferCount = 1, .pCommandBuffers = &vk->command,
        .signalSemaphoreCount = 1, .pSignalSemaphores = &rendered
    };
    status = vkQueueSubmit(vk->queue, 1, &submit, vk->submitted);
    if (status != VK_SUCCESS)
        return status;
    vk->swap.frame = target->frame = frame;
    vk->swap.history[frame % DAMAGE_HISTORY] = damage;
    if (shapes)
        remember_batch(vk, vertices, count);
    /* Report visual changes since the previous present, not older buffer repair. */
    VkRectLayerKHR area = {.offset = damage.offset, .extent = damage.extent};
    VkPresentRegionKHR region = {.rectangleCount = 1, .pRectangles = &area};
    VkPresentRegionsKHR regions = {.sType = VK_STRUCTURE_TYPE_PRESENT_REGIONS_KHR,
                                   .swapchainCount = 1, .pRegions = &region};
    /* A render-complete semaphore is reused only after its image is acquired again. */
    VkPresentInfoKHR present = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .pNext = vk->incremental_present ? &regions : NULL,
        .waitSemaphoreCount = 1, .pWaitSemaphores = &rendered,
        .swapchainCount = 1, .pSwapchains = &vk->swap.chain, .pImageIndices = &image
    };
    status = vkQueuePresentKHR(vk->queue, &present);
    if (status == VK_ERROR_OUT_OF_DATE_KHR || (!paced &&
        (status == VK_SUBOPTIMAL_KHR || (status == VK_SUCCESS && suboptimal)))) {
        vk->recreate = 1;
        return VK_NOT_READY;
    }
    return status == VK_SUBOPTIMAL_KHR ? VK_SUCCESS : status;
}

VkResult nui_vk_draw(nui_vk *vk, uint32_t width, uint32_t height, const nui_vk_vertex *vertices, uint32_t count)
{
    return draw(vk, width, height, vertices, count, 0, VK_FALSE);
}

VkResult nui_vk_draw_shapes_v1(nui_vk *vk, uint32_t width, uint32_t height, const nui_vk_shape_v1 *shapes, uint32_t count)
{
    return draw(vk, width, height, shapes, count, 1, VK_FALSE);
}

VkResult nui_vk_try_draw_shapes_v1(nui_vk *vk, uint32_t width, uint32_t height,
                                   const nui_vk_shape_v1 *shapes, uint32_t count)
{
    return draw(vk, width, height, shapes, count, 1, VK_TRUE);
}

static VkResult create_offscreen(nui_vk *vk, uint32_t width, uint32_t height)
{
    destroy_glass(vk);
    destroy_swap(vk->device, &vk->swap);
    vkDestroyImage(vk->device, vk->offscreen_image, NULL);
    vkFreeMemory(vk->device, vk->offscreen_memory, NULL);
    vk->offscreen_image = VK_NULL_HANDLE;
    vk->offscreen_memory = VK_NULL_HANDLE;
    vk->width = vk->height = 0;
    vk->retained = 0;

    VkFormat format = VK_FORMAT_B8G8R8A8_SRGB;
    VkImageCreateInfo image = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format,
        .extent = {width, height, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
    };
    VkResult status = vkCreateImage(vk->device, &image, NULL, &vk->offscreen_image);
    if (status != VK_SUCCESS)
        return status;
    VkMemoryRequirements requirements;
    VkPhysicalDeviceMemoryProperties memory;
    vkGetImageMemoryRequirements(vk->device, vk->offscreen_image, &requirements);
    vkGetPhysicalDeviceMemoryProperties(vk->physical, &memory);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
        if (requirements.memoryTypeBits & (1u << i)) {
            type = i;
            if (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
                break;
        }
    if (type == UINT32_MAX)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    VkMemoryAllocateInfo allocation = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = requirements.size, .memoryTypeIndex = type
    };
    status = vkAllocateMemory(vk->device, &allocation, NULL, &vk->offscreen_memory);
    if (status == VK_SUCCESS)
        status = vkBindImageMemory(vk->device, vk->offscreen_image, vk->offscreen_memory, 0);
    if (status == VK_SUCCESS)
        status = render_pass(vk, &vk->swap, format, 0, 0);
    if (status == VK_SUCCESS)
        status = render_pass(vk, &vk->swap, format, 1, 0);
    if (status == VK_SUCCESS)
        status = render_pipeline(vk, &vk->swap, 0);
    if (status != VK_SUCCESS)
        return status;
    vk->swap.images = calloc(1, sizeof(*vk->swap.images));
    if (!vk->swap.images)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    vk->swap.count = 1;
    swap_image *target = vk->swap.images;
    VkImageViewCreateInfo view = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = vk->offscreen_image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1}
    };
    status = vkCreateImageView(vk->device, &view, NULL, &target->view);
    if (status != VK_SUCCESS)
        return status;
    VkFramebufferCreateInfo framebuffer = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = vk->swap.pass,
        .attachmentCount = 1, .pAttachments = &target->view, .layers = 1, .width = width, .height = height
    };
    status = vkCreateFramebuffer(vk->device, &framebuffer, NULL, &target->framebuffer);
    if (status == VK_SUCCESS)
        status = reserve_buffer(vk, &vk->readback, (VkDeviceSize)width * height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    if (status == VK_SUCCESS) {
        vk->swap.extent = (VkExtent2D){width, height};
        vk->swap.srgb = 1;
        vk->width = width;
        vk->height = height;
    }
    return status;
}

static VkResult readback(nui_vk *vk, uint32_t width, uint32_t height,
                         const void *vertices, uint32_t count, const void **pixels, int shapes,
                         int force_full, nui_vk_damage_v1 *result, uint32_t backdrop)
{
    if (vk)
        vk->draw_calls = 0;
    if (!vk || !vk->offscreen || !pixels || (count && !vertices) || count > NUI_VERTEX_LIMIT || (!shapes && count % 3) ||
        !width || !height || width > 4096 || height > 4096 || width > vk->properties.limits.maxImageDimension2D ||
        height > vk->properties.limits.maxImageDimension2D)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult status;
    if (width != vk->width || height != vk->height || vk->shapes != shapes) {
        vk->shapes = shapes;
        status = create_offscreen(vk, width, height);
        if (status != VK_SUCCESS)
            return status;
    }
    int refresh_blur = 0;
    nui_vk_shape_v1 filter = {0};
    if (shapes && (backdrop || vk->atlas.view || vk->wallpaper.view) && !vk->glass.pipeline) {
        status = create_glass(vk);
        if (status != VK_SUCCESS)
            return status;
    }
    if (backdrop) {
        refresh_blur = !vk->glass.valid || !vk->retained || vk->glass.cached_prefix != backdrop ||
            memcmp(vk->previous, vertices, (size_t)backdrop * sizeof(nui_vk_shape_v1)) != 0;
        if (refresh_blur) {
            filter.radii[0] = -5;
            filter.box[2] = filter.clip[2] = (float)vk->glass.extent.width;
            filter.box[3] = filter.clip[3] = (float)vk->glass.extent.height;
        }
    } else {
        vk->glass.valid = 0;
    }
    VkRect2D rect = shapes && !force_full ? batch_damage(vk, vertices, count) : full_rect(vk);
    if (refresh_blur && !force_full) {
        const nui_vk_shape_v1 *batch = vertices;
        for (uint32_t index = backdrop; index < count; ++index)
            if (batch[index].radii[0] == -6)
                rect = unite(rect, bounds(&batch[index], vk->swap.extent));
    }
    if (!rect.extent.width || !rect.extent.height) {
        if (shapes)
            remember_batch(vk, vertices, count);
        *pixels = vk->readback.mapped;
        if (result) *result = (nui_vk_damage_v1){0};
        return VK_SUCCESS;
    }
    int load = partial_rect(vk, rect);
    status = upload_vertices(vk, vertices, count, refresh_blur ? &filter : NULL);
    if (status == VK_SUCCESS)
        status = record(vk, 0, count, rect, load, backdrop, refresh_blur);
    if (status == VK_SUCCESS)
        status = vkResetFences(vk->device, 1, &vk->submitted);
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .commandBufferCount = 1, .pCommandBuffers = &vk->command};
    if (status == VK_SUCCESS)
        status = vkQueueSubmit(vk->queue, 1, &submit, vk->submitted);
    if (status == VK_SUCCESS)
        status = vkWaitForFences(vk->device, 1, &vk->submitted, VK_TRUE, UINT64_MAX);
    if (status == VK_SUCCESS && !vk->readback.coherent) {
        VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                     .memory = vk->readback.memory, .size = VK_WHOLE_SIZE};
        status = vkInvalidateMappedMemoryRanges(vk->device, 1, &range);
    }
    if (status == VK_SUCCESS) {
        if (refresh_blur) {
            vk->glass.cached_prefix = backdrop;
            vk->glass.valid = 1;
        }
        if (shapes)
            remember_batch(vk, vertices, count);
        if (result)
            *result = (nui_vk_damage_v1){rect, (VkBool32)load};
        *pixels = vk->readback.mapped;
    }
    return status;
}

VkResult nui_vk_readback(nui_vk *vk, uint32_t width, uint32_t height,
                        const nui_vk_vertex *vertices, uint32_t count, const void **pixels)
{
    return readback(vk, width, height, vertices, count, pixels, 0, 1, NULL, 0);
}

VkResult nui_vk_read_shapes_v1(nui_vk *vk, uint32_t width, uint32_t height,
                              const nui_vk_shape_v1 *shapes, uint32_t count, const void **pixels)
{
    return readback(vk, width, height, shapes, count, pixels, 1, 1, NULL, 0);
}

uint32_t nui_vk_draw_calls(const nui_vk *vk)
{
    return vk ? vk->draw_calls : 0;
}

VkResult nui_vk_read_shapes_damage_v1(nui_vk *vk, uint32_t width, uint32_t height,
    const nui_vk_shape_v1 *shapes, uint32_t count, VkBool32 force_full,
    const void **pixels, nui_vk_damage_v1 *damage)
{
    return readback(vk, width, height, shapes, count, pixels, 1, force_full, damage, 0);
}


VkResult nui_vk_read_glass_v1(nui_vk *vk, uint32_t width, uint32_t height,
    const nui_vk_shape_v1 *shapes, uint32_t count, uint32_t backdrop, VkBool32 force_full,
    const void **pixels, nui_vk_damage_v1 *damage)
{
    if (!backdrop || backdrop >= count || backdrop > 262144)
        return VK_ERROR_INITIALIZATION_FAILED;
    return readback(vk, width, height, shapes, count, pixels, 1, force_full, damage, backdrop);
}


static VkResult upload_texture(nui_vk *vk, glass_image *image, uint32_t width, uint32_t height,
                               const uint8_t *rgba, VkFormat format)
{
    if (!vk->offscreen || !width || !height || width > 4096 || height > 4096 ||
        width > vk->properties.limits.maxImageDimension2D ||
        height > vk->properties.limits.maxImageDimension2D || !rgba || image->image)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkExtent2D extent = {width, height};
    VkResult status = make_sampled_image(vk, image, extent, format, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    vertex_buffer upload = {0};
    VkDeviceSize bytes = (VkDeviceSize)width * height * 4;
    if (status == VK_SUCCESS)
        status = reserve_buffer(vk, &upload, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (status == VK_SUCCESS) {
        memcpy(upload.mapped, rgba, (size_t)bytes);
        if (!upload.coherent) {
            VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                                         .memory = upload.memory, .size = VK_WHOLE_SIZE};
            status = vkFlushMappedMemoryRanges(vk->device, 1, &range);
        }
    }
    if (status == VK_SUCCESS)
        status = vkResetCommandBuffer(vk->command, 0);
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
    };
    if (status == VK_SUCCESS)
        status = vkBeginCommandBuffer(vk->command, &begin);
    if (status == VK_SUCCESS) {
        VkImageMemoryBarrier barrier = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image->image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
        };
        vkCmdPipelineBarrier(vk->command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, NULL, 0, NULL, 1, &barrier);
        VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                    .imageExtent = {width, height, 1}};
        vkCmdCopyBufferToImage(vk->command, upload.buffer, image->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1, &region);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(vk->command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, NULL, 0, NULL, 1, &barrier);
        status = vkEndCommandBuffer(vk->command);
    }
    if (status == VK_SUCCESS) {
        VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                               .commandBufferCount = 1, .pCommandBuffers = &vk->command};
        status = vkQueueSubmit(vk->queue, 1, &submit, VK_NULL_HANDLE);
        if (status == VK_SUCCESS)
            status = vkQueueWaitIdle(vk->queue);
    }
    destroy_buffer(vk->device, &upload);
    if (status == VK_SUCCESS) {
        destroy_glass(vk);
        vk->retained = 0;
    } else {
        destroy_sampled_image(vk, image);
    }
    return status;
}

VkResult nui_vk_load_msdf(nui_vk *vk, uint32_t width, uint32_t height, const uint8_t *rgba)
{
    if (!vk || width > 2048 || height > 2048)
        return VK_ERROR_INITIALIZATION_FAILED;
    return upload_texture(vk, &vk->atlas, width, height, rgba, VK_FORMAT_R8G8B8A8_UNORM);
}

VkResult nui_vk_load_wallpaper(nui_vk *vk, uint32_t width, uint32_t height, const uint8_t *rgba)
{
    if (!vk)
        return VK_ERROR_INITIALIZATION_FAILED;
    return upload_texture(vk, &vk->wallpaper, width, height, rgba, VK_FORMAT_R8G8B8A8_SRGB);
}
