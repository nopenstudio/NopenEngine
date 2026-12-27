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
    swap_resources swap;
    vertex_buffer vertices, readback;
    VkImage offscreen_image;
    VkDeviceMemory offscreen_memory;
    int offscreen, shapes;
    uint32_t width, height;
    uint64_t encode_ns;
    int recreate;
    VkBool32 incremental_present;
    nui_vk_shape_v1 *previous;
    uint32_t previous_count, previous_capacity;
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

void nui_vk_destroy(nui_vk *vk)
{
    if (!vk)
        return;
    if (vk->device) {
        vkDeviceWaitIdle(vk->device);
        destroy_buffer(vk->device, &vk->vertices);
        destroy_swap(vk->device, &vk->swap);
        destroy_buffer(vk->device, &vk->readback);
        vkDestroyImage(vk->device, vk->offscreen_image, NULL);
        vkFreeMemory(vk->device, vk->offscreen_memory, NULL);
        vkDestroyPipelineLayout(vk->device, vk->pipeline_layout, NULL);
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
    VkPushConstantRange range = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .size = 12};
    VkPipelineLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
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

static VkResult render_pass(nui_vk *vk, swap_resources *swap, VkFormat format, int load)
{
    VkAttachmentDescription attachment = {
        .format = format, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = load
            ? (vk->offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
            : VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = vk->offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
    };
    VkAttachmentReference reference = {.attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1, .pColorAttachments = &reference
    };
    const VkSubpassDependency dependencies[] = {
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
    VkRenderPassCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1,
        .pAttachments = &attachment, .subpassCount = 1, .pSubpasses = &subpass,
        .dependencyCount = vk->offscreen ? 2u : 1u, .pDependencies = dependencies
    };
    return vkCreateRenderPass(vk->device, &info, NULL, load ? &swap->load_pass : &swap->pass);
}

static VkResult render_pipeline(nui_vk *vk, swap_resources *swap)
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
    shader.codeSize = vk->shapes ? sizeof(nui_shape_frag_spv) : sizeof(nui_frag_spv);
    shader.pCode = vk->shapes ? nui_shape_frag_spv : nui_frag_spv;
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
        .pDynamicState = &dynamic, .layout = vk->pipeline_layout, .renderPass = swap->pass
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
    status = vkDeviceWaitIdle(vk->device);
    if (status != VK_SUCCESS)
        return status;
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
        status = render_pass(vk, &next, format.format, 0);
    if (status == VK_SUCCESS)
        status = render_pass(vk, &next, format.format, 1);
    if (status == VK_SUCCESS)
        status = render_pipeline(vk, &next);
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

static VkResult upload_vertices(nui_vk *vk, const void *vertices, uint32_t count)
{
    VkDeviceSize bytes = (VkDeviceSize)count * (vk->shapes ? sizeof(nui_vk_shape_v1) : sizeof(nui_vk_vertex));
    if (bytes) {
        VkResult status = reserve_buffer(vk, &vk->vertices, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        if (status != VK_SUCCESS)
            return status;
        memcpy(vk->vertices.mapped, vertices, (size_t)bytes);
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
        float end = shape->box[axis] + shape->box[axis+2] + bleed + (axis ? shape->effect[2] : 0);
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
        void *copy = realloc(vk->previous, (size_t)count * sizeof(*batch));
        if (!copy) {
            vk->retained = 0;
            return;
        }
        vk->previous = copy;
        vk->previous_capacity = count;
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

static VkResult record(nui_vk *vk, uint32_t image, uint32_t count, VkRect2D scissor, int load)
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
    VkClearValue clear = {.color.float32 = {0, 0, 0, 1}};
    VkRenderPassBeginInfo pass = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = load ? vk->swap.load_pass : vk->swap.pass, .framebuffer = vk->swap.images[image].framebuffer,
        .renderArea = scissor, .clearValueCount = 1, .pClearValues = &clear
    };
    vkCmdBeginRenderPass(vk->command, &pass, VK_SUBPASS_CONTENTS_INLINE);
    if (load) {
        VkClearAttachment background = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .clearValue = clear};
        VkClearRect area = {.rect = scissor, .layerCount = 1};
        vkCmdClearAttachments(vk->command, 1, &background, 1, &area);
    }
    if (count) {
        VkViewport viewport = {.width = (float)vk->swap.extent.width,
                               .height = (float)vk->swap.extent.height, .maxDepth = 1};
        VkDeviceSize offset = 0;
        struct { float x, y; uint32_t srgb; } params = {2.0f / vk->width, 2.0f / vk->height, vk->swap.srgb};
        vkCmdBindPipeline(vk->command, VK_PIPELINE_BIND_POINT_GRAPHICS, vk->swap.pipeline);
        vkCmdSetViewport(vk->command, 0, 1, &viewport);
        vkCmdSetScissor(vk->command, 0, 1, &scissor);
        vkCmdPushConstants(vk->command, vk->pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(params), &params);
        vkCmdBindVertexBuffers(vk->command, 0, 1, &vk->vertices.buffer, &offset);
        vkCmdDraw(vk->command, vk->shapes ? 6 : count, vk->shapes ? count : 1, 0, 0);
    }
    vkCmdEndRenderPass(vk->command);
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
    if (!timespec_get(&now, TIME_UTC))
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

static VkResult draw(nui_vk *vk, uint32_t width, uint32_t height, const void *vertices, uint32_t count, int shapes)
{
    if (!vk || vk->offscreen || (count && !vertices) || count > NUI_VERTEX_LIMIT || (!shapes && count % 3))
        return VK_ERROR_INITIALIZATION_FAILED;
    if (!width || !height)
        return VK_NOT_READY;
    VkResult status = vkWaitForFences(vk->device, 1, &vk->submitted, VK_TRUE, 100000000);
    if (status == VK_TIMEOUT)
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
    uint64_t started = nanoseconds();
    status = upload_vertices(vk, vertices, count);
    vk->encode_ns = elapsed(started);
    if (status != VK_SUCCESS)
        return status;
    uint32_t image;
    status = vkAcquireNextImageKHR(vk->device, vk->swap.chain, 100000000, vk->acquired, VK_NULL_HANDLE, &image);
    if (status == VK_ERROR_OUT_OF_DATE_KHR) {
        vk->recreate = 1;
        return VK_NOT_READY;
    }
    if (status == VK_TIMEOUT)
        return VK_NOT_READY;
    if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR)
        return status;
    int suboptimal = status == VK_SUBOPTIMAL_KHR;
    swap_image *target = &vk->swap.images[image];
    uint64_t frame = vk->swap.frame + 1;
    VkRect2D repaint = full_rect(vk);
    if (shapes && target->frame && frame - target->frame <= DAMAGE_HISTORY) {
        repaint = damage;
        for (uint64_t i = target->frame + 1; i < frame; ++i)
            repaint = unite(repaint, vk->swap.history[i % DAMAGE_HISTORY]);
    }
    started = nanoseconds();
    status = record(vk, image, count, repaint, partial_rect(vk, repaint));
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
    if (status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_SUBOPTIMAL_KHR ||
        (status == VK_SUCCESS && suboptimal)) {
        vk->recreate = 1;
        return VK_NOT_READY;
    }
    return status;
}

VkResult nui_vk_draw(nui_vk *vk, uint32_t width, uint32_t height, const nui_vk_vertex *vertices, uint32_t count)
{
    return draw(vk, width, height, vertices, count, 0);
}

VkResult nui_vk_draw_shapes_v1(nui_vk *vk, uint32_t width, uint32_t height, const nui_vk_shape_v1 *shapes, uint32_t count)
{
    return draw(vk, width, height, shapes, count, 1);
}

static VkResult create_offscreen(nui_vk *vk, uint32_t width, uint32_t height)
{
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
        status = render_pass(vk, &vk->swap, format, 0);
    if (status == VK_SUCCESS)
        status = render_pass(vk, &vk->swap, format, 1);
    if (status == VK_SUCCESS)
        status = render_pipeline(vk, &vk->swap);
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
                         int force_full, nui_vk_damage_v1 *result)
{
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
    VkRect2D rect = shapes && !force_full ? batch_damage(vk, vertices, count) : full_rect(vk);
    if (!rect.extent.width || !rect.extent.height) {
        remember_batch(vk, vertices, count);
        *pixels = vk->readback.mapped;
        if (result) *result = (nui_vk_damage_v1){0};
        return VK_SUCCESS;
    }
    int load = partial_rect(vk, rect);
    status = upload_vertices(vk, vertices, count);
    if (status == VK_SUCCESS)
        status = record(vk, 0, count, rect, load);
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
    return readback(vk, width, height, vertices, count, pixels, 0, 1, NULL);
}

VkResult nui_vk_read_shapes_v1(nui_vk *vk, uint32_t width, uint32_t height,
                              const nui_vk_shape_v1 *shapes, uint32_t count, const void **pixels)
{
    return readback(vk, width, height, shapes, count, pixels, 1, 1, NULL);
}

VkResult nui_vk_read_shapes_damage_v1(nui_vk *vk, uint32_t width, uint32_t height,
    const nui_vk_shape_v1 *shapes, uint32_t count, VkBool32 force_full,
    const void **pixels, nui_vk_damage_v1 *damage)
{
    return readback(vk, width, height, shapes, count, pixels, 1, force_full, damage);
}
