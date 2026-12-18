#include "scene.hpp"
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
using namespace cg;
namespace fs = std::filesystem;
constexpr auto invalid = std::numeric_limits<uint32_t>::max();
std::atomic<int> validationErrors{0};

void vkcheck(VkResult r) {
    if (r < 0) {
        throw std::runtime_error("Vulkan error: " + std::to_string(int(r)));
    }
}

// Обратный вызов слоя валидации - вывод сообщений и счётчик ошибок
VKAPI_ATTR VkBool32 VKAPI_CALL debug_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        ++validationErrors;
    }
    std::cerr << "[Vulkan] " << data->pMessage << '\n';
    return VK_FALSE;
}

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
    void* data{};
};

struct GpuMesh {
    Buffer vertices{}, indices{};
    uint32_t count{}, vertexCount{};
};

struct alignas(16) Uniform {
    Mat mvp, normal;
};

static_assert(sizeof(Uniform) == 128);

struct FrameImage {
    VkImage color{};
    VkImageView view{};
    VkFramebuffer framebuffer{};
    VkSemaphore rendered{};
};

struct App {
    GLFWwindow* window{};
    bool glfwStarted{}, imguiContext{}, imguiGlfw{}, imguiVulkan{}, resized{}, canCapture{}, validation{};

    // Экземпляр Vulkan, поверхность окна, физическое и логическое устройства
    VkInstance instance{};
    VkDebugUtilsMessengerEXT messenger{};
    VkSurfaceKHR surface{};
    VkPhysicalDevice gpu{};
    VkDevice device{};
    VkQueue graphicsQueue{}, presentQueue{};
    uint32_t graphics = invalid, present = invalid;

    // Цепочка изображений, буфер глубины и графический конвейер
    VkSwapchainKHR swap{};
    VkExtent2D extent{};
    VkFormat colorFormat{}, depthFormat{};
    VkImage depth{};
    VkImageView depthView{};
    VkDeviceMemory depthMemory{};
    VkRenderPass renderPass{};
    VkPipeline pipeline{};
    VkPipelineLayout pipelineLayout{};

    // Один набор дескрипторов и один uniform-буфер для октаэдра
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool descriptorPool{}, imguiPool{};
    VkDescriptorSet objectSet{};
    Buffer objectUbo{};
    GpuMesh mesh{};

    // Командные буферы, средства синхронизации и память для снимка экрана
    std::vector<FrameImage> images;
    VkCommandPool commandPool{};
    VkCommandBuffer command{};
    VkSemaphore acquired{};
    VkFence fence{};
    Buffer screenshot{};
    fs::path shaderDir;
    uint32_t minImages = 2;

    // Проекция и базовые преобразования управляются клавиатурой
    int projection = 0, shot = 0;
    Vec position{0, 0, 0}, angles{24, 37, -12}, stretch{1, 1, 1};
    float fov = 47, ortho = 2.90f;
    bool captureRequest = false;
    std::string info;

    // Масштаб интерфейса и исходный стиль ImGui для повторного масштабирования
    float uiScale = 1.f, panelWidth = 350.f;
    ImGuiStyle uiBase{};

    ~App();
    void start();
    void create_instance();
    void create_device();
    void create_resources();
    void create_swap();
    void clear_swap();
    void create_pipeline();
    void init_imgui_vulkan();
    uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags flags);
    VkImageView view(VkImage image, VkFormat format, VkImageAspectFlags aspect);
    void create_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage);
    void clear_buffer(Buffer& b);
    VkShaderModule shader(const char* name);
    void ui(float dt);
    bool frame(float dt, const fs::path& automatic = {});
    void save_bmp(const fs::path& path);
    void rebuild();
};

// Создание экземпляра Vulkan и связи с оконной системой
void App::create_instance() {
    uint32_t count = 0;
    const char** required = glfwGetRequiredInstanceExtensions(&count);
    if (!required || count == 0) {
        throw std::runtime_error("GLFW could not find Vulkan instance extensions");
    }
    std::vector<const char*> extensions(required, required + count);
    const char* layer = "VK_LAYER_KHRONOS_validation";
    if (CG_VALIDATION) {
        uint32_t n = 0;
        vkcheck(vkEnumerateInstanceLayerProperties(&n, nullptr));
        std::vector<VkLayerProperties> layers(n);
        vkcheck(vkEnumerateInstanceLayerProperties(&n, layers.data()));
        vkcheck(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
        std::vector<VkExtensionProperties> ex(count);
        vkcheck(vkEnumerateInstanceExtensionProperties(nullptr, &count, ex.data()));
        validation = std::any_of(layers.begin(), layers.end(),
                                 [&](const auto& a) {
                                     return std::strcmp(a.layerName, layer) == 0;
                                 }) &&
                     std::any_of(ex.begin(), ex.end(), [](const auto& a) {
                         return std::strcmp(a.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0;
                     });
        if (validation) {
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        } else {
            std::cerr << "Validation layer/debug utils unavailable; continuing without validation.\n";
        }
    }
    VkDebugUtilsMessengerCreateInfoEXT d{};
    d.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    d.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    d.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                    VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                    VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    d.pfnUserCallback = debug_message;
    VkApplicationInfo a{};
    a.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    a.pApplicationName = "CG Lab 1";
    a.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &a;
    ci.enabledExtensionCount = uint32_t(extensions.size());
    ci.ppEnabledExtensionNames = extensions.data();
    if (validation) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
        ci.pNext = &d;
    }
    vkcheck(vkCreateInstance(&ci, nullptr, &instance));
    if (validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        if (create) {
            vkcheck(create(instance, &d, nullptr, &messenger));
        }
    }
    vkcheck(glfwCreateWindowSurface(instance, window, nullptr, &surface));
}

// Выбор видеокарты и создание логического устройства
void App::create_device() {
    uint32_t count = 0;
    vkcheck(vkEnumeratePhysicalDevices(instance, &count, nullptr));
    std::vector<VkPhysicalDevice> devices(count);
    vkcheck(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
    int best = -1;
    for (auto g : devices) {
        // Ищем семейства очередей для графики и показа изображения в окне
        uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(g, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(g, &n, families.data());
        uint32_t gr = invalid, pr = invalid;
        for (uint32_t i = 0; i < n; ++i) {
            VkBool32 supported = VK_FALSE;
            vkcheck(vkGetPhysicalDeviceSurfaceSupportKHR(g, i, surface, &supported));
            const bool gfx = (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            if (families[i].queueCount == 0) {
                continue;
            }
            if (gfx && supported) {
                gr = pr = i;
                break;
            }
            if (gfx && gr == invalid) {
                gr = i;
            }
            if (supported && pr == invalid) {
                pr = i;
            }
        }
        if (gr == invalid || pr == invalid) {
            continue;
        }
        vkcheck(vkEnumerateDeviceExtensionProperties(g, nullptr, &n, nullptr));
        std::vector<VkExtensionProperties> extensions(n);
        vkcheck(vkEnumerateDeviceExtensionProperties(g, nullptr, &n, extensions.data()));
        if (std::none_of(extensions.begin(), extensions.end(), [](const auto& e) {
                return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
            })) {
            continue;
        }
        vkcheck(vkGetPhysicalDeviceSurfaceFormatsKHR(g, surface, &n, nullptr));
        if (n == 0) {
            continue;
        }
        VkFormat df = VK_FORMAT_UNDEFINED;
        for (auto f : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
            VkFormatProperties p{};
            vkGetPhysicalDeviceFormatProperties(g, f, &p);
            if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                df = f;
                break;
            }
        }
        if (df == VK_FORMAT_UNDEFINED) {
            continue;
        }
        // Предпочитаем дискретную видеокарту и общую очередь графики и показа
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(g, &props);
        const int score =
            (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 10 : 0) + (gr == pr ? 1 : 0);
        if (score > best) {
            best = score;
            gpu = g;
            graphics = gr;
            present = pr;
            depthFormat = df;
        }
    }
    if (!gpu) {
        throw std::runtime_error(
            "No GPU supports Vulkan graphics, presentation and a depth attachment. Check the video driver.");
    }
    const float priority = 1;
    std::array<VkDeviceQueueCreateInfo, 2> queues{};
    for (uint32_t i = 0; i < 2; ++i) {
        queues[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queues[i].queueFamilyIndex = i ? present : graphics;
        queues[i].queueCount = 1;
        queues[i].pQueuePriorities = &priority;
    }
    const char* extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.queueCreateInfoCount = graphics == present ? 1u : 2u;
    ci.pQueueCreateInfos = queues.data();
    ci.enabledExtensionCount = 1;
    ci.ppEnabledExtensionNames = &extension;
    vkcheck(vkCreateDevice(gpu, &ci, nullptr, &device));
    vkGetDeviceQueue(device, graphics, 0, &graphicsQueue);
    vkGetDeviceQueue(device, present, 0, &presentQueue);
}

uint32_t App::memory_type(uint32_t bits, VkMemoryPropertyFlags flags) {
    VkPhysicalDeviceMemoryProperties p{};
    vkGetPhysicalDeviceMemoryProperties(gpu, &p);
    for (uint32_t i = 0; i < p.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags) {
            return i;
        }
    }
    throw std::runtime_error("No compatible Vulkan memory type");
}

// Выделение буфера с памятью, доступной процессору для записи данных
void App::create_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage) {
    VkBufferCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    ci.size = size;
    ci.usage = usage;
    vkcheck(vkCreateBuffer(device, &ci, nullptr, &b.handle));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device, b.handle, &req);
    VkMemoryAllocateInfo a{};
    a.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    a.allocationSize = req.size;
    a.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    vkcheck(vkAllocateMemory(device, &a, nullptr, &b.memory));
    vkcheck(vkBindBufferMemory(device, b.handle, b.memory, 0));
    vkcheck(vkMapMemory(device, b.memory, 0, size, 0, &b.data));
}

void App::clear_buffer(Buffer& b) {
    if (b.data) {
        vkUnmapMemory(device, b.memory);
    }
    if (b.handle) {
        vkDestroyBuffer(device, b.handle, nullptr);
    }
    if (b.memory) {
        vkFreeMemory(device, b.memory, nullptr);
    }
    b = {};
}

VkImageView App::view(VkImage image, VkFormat format, VkImageAspectFlags aspect) {
    VkImageViewCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ci.image = image;
    ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ci.format = format;
    ci.subresourceRange = {aspect, 0, 1, 0, 1};
    VkImageView result{};
    vkcheck(vkCreateImageView(device, &ci, nullptr, &result));
    return result;
}

// Создание постоянных ресурсов приложения, не зависящих от размера окна
void App::create_resources() {
    VkCommandPoolCreateInfo cp{};
    cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cp.queueFamilyIndex = graphics;
    vkcheck(vkCreateCommandPool(device, &cp, nullptr, &commandPool));
    VkCommandBufferAllocateInfo ca{};
    ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ca.commandPool = commandPool;
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    vkcheck(vkAllocateCommandBuffers(device, &ca, &command));
    // Семафор готовности изображения и fence завершения предыдущего кадра
    VkSemaphoreCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    vkcheck(vkCreateSemaphore(device, &si, nullptr, &acquired));
    VkFenceCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    vkcheck(vkCreateFence(device, &fi, nullptr, &fence));

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo dl{};
    dl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dl.bindingCount = 1;
    dl.pBindings = &binding;
    vkcheck(vkCreateDescriptorSetLayout(device, &dl, nullptr, &setLayout));
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &setLayout;
    vkcheck(vkCreatePipelineLayout(device, &pl, nullptr, &pipelineLayout));
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
    VkDescriptorPoolCreateInfo pc{};
    pc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pc.maxSets = 1;
    pc.poolSizeCount = 1;
    pc.pPoolSizes = &ps;
    vkcheck(vkCreateDescriptorPool(device, &pc, nullptr, &descriptorPool));
    VkDescriptorSetAllocateInfo da{};
    da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    da.descriptorPool = descriptorPool;
    da.descriptorSetCount = 1;
    da.pSetLayouts = &setLayout;
    vkcheck(vkAllocateDescriptorSets(device, &da, &objectSet));

    // Создаём UBO и привязываем его к binding 0
    create_buffer(objectUbo, sizeof(Uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    VkDescriptorBufferInfo bi{objectUbo.handle, 0, sizeof(Uniform)};
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = objectSet;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
    ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32};
    pc.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pc.maxSets = 32;
    vkcheck(vkCreateDescriptorPool(device, &pc, nullptr, &imguiPool));
    {
        // Строим геометрию октаэдра и копируем вершины с индексами в буферы GPU
        const auto data = make_octahedron();
        const auto v = data.vertices.size() * sizeof(Vertex), ind = data.indices.size() * sizeof(uint32_t);
        create_buffer(mesh.vertices, v, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        create_buffer(mesh.indices, ind, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        std::memcpy(mesh.vertices.data, data.vertices.data(), v);
        std::memcpy(mesh.indices.data, data.indices.data(), ind);
        mesh.count = uint32_t(data.indices.size());
        mesh.vertexCount = uint32_t(data.vertices.size());
    }
}

// Создание ресурсов цепочки обмена для текущего размера окна
void App::create_swap() {
    VkSurfaceCapabilitiesKHR caps{};
    vkcheck(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
    if (caps.currentExtent.width != invalid) {
        extent = caps.currentExtent;
    } else {
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        extent = {std::clamp(uint32_t(w), caps.minImageExtent.width, caps.maxImageExtent.width),
                  std::clamp(uint32_t(h), caps.minImageExtent.height, caps.maxImageExtent.height)};
    }
    uint32_t n = 0;
    vkcheck(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkcheck(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, formats.data()));
    if (n == 0 || !extent.width || !extent.height) {
        throw std::runtime_error("No usable swapchain extent/format");
    }
    VkSurfaceFormatKHR f = formats.front();
    if (f.format == VK_FORMAT_UNDEFINED) {
        f.format = VK_FORMAT_B8G8R8A8_SRGB;
    }
    for (auto preferred : {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM,
                           VK_FORMAT_R8G8B8A8_UNORM}) {
        const auto i = std::find_if(formats.begin(), formats.end(), [&](const auto& a) {
            return a.format == preferred && a.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
        if (i != formats.end()) {
            f = *i;
            break;
        }
    }
    colorFormat = f.format;
    // Проверяем, допускает ли цепочка обмена копирование пикселей для снимков
    canCapture = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) &&
                 (colorFormat == VK_FORMAT_B8G8R8A8_SRGB || colorFormat == VK_FORMAT_R8G8B8A8_SRGB ||
                  colorFormat == VK_FORMAT_B8G8R8A8_UNORM || colorFormat == VK_FORMAT_R8G8B8A8_UNORM);
    minImages = std::max(2u, caps.minImageCount);
    if (caps.maxImageCount && caps.maxImageCount < minImages) {
        throw std::runtime_error("Swapchain requires at least two images");
    }
    uint32_t count = std::max(3u, minImages);
    if (caps.maxImageCount) {
        count = std::min(count, caps.maxImageCount);
    }
    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = surface;
    ci.minImageCount = count;
    ci.imageFormat = f.format;
    ci.imageColorSpace = f.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (canCapture) {
        ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    // Выбираем режим доступа к изображениям, если семейства очередей различаются
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    const uint32_t families[]{graphics, present};
    if (graphics != present) {
        ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = 2;
        ci.pQueueFamilyIndices = families;
    }
    ci.preTransform = caps.currentTransform;
    for (auto a : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                   VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR}) {
        if (caps.supportedCompositeAlpha & a) {
            ci.compositeAlpha = a;
            break;
        }
    }
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    vkcheck(vkCreateSwapchainKHR(device, &ci, nullptr, &swap));
    vkcheck(vkGetSwapchainImagesKHR(device, swap, &count, nullptr));
    std::vector<VkImage> colors(count);
    vkcheck(vkGetSwapchainImagesKHR(device, swap, &count, colors.data()));
    images.resize(count);
    VkSemaphoreCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (uint32_t i = 0; i < count; ++i) {
        auto& image = images[i];
        image.color = colors[i];
        image.view = view(image.color, colorFormat, VK_IMAGE_ASPECT_COLOR_BIT);
        vkcheck(vkCreateSemaphore(device, &si, nullptr, &image.rendered));
    }

    VkImageCreateInfo di{};
    di.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    di.imageType = VK_IMAGE_TYPE_2D;
    di.format = depthFormat;
    di.extent = {extent.width, extent.height, 1};
    di.mipLevels = 1;
    di.arrayLayers = 1;
    di.samples = VK_SAMPLE_COUNT_1_BIT;
    di.tiling = VK_IMAGE_TILING_OPTIMAL;
    di.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    vkcheck(vkCreateImage(device, &di, nullptr, &depth));
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device, depth, &req);
    VkMemoryAllocateInfo ma{};
    ma.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ma.allocationSize = req.size;
    ma.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkcheck(vkAllocateMemory(device, &ma, nullptr, &depthMemory));
    vkcheck(vkBindImageMemory(device, depth, depthMemory, 0));
    depthView = view(depth, depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);

    std::array<VkAttachmentDescription, 2> attachments{};
    attachments[0].format = colorFormat;
    attachments[1].format = depthFormat;
    for (auto& a : attachments) {
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    // Цвет сохраняем для показа, глубина нужна только во время отрисовки
    attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference c{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        d{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &c;
    sub.pDepthStencilAttachment = &d;
    // Синхронизируем доступ к цвету и глубине между проходами
    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                          VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                          VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo ri{};
    ri.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ri.attachmentCount = 2;
    ri.pAttachments = attachments.data();
    ri.subpassCount = 1;
    ri.pSubpasses = &sub;
    ri.dependencyCount = 1;
    ri.pDependencies = &dep;
    vkcheck(vkCreateRenderPass(device, &ri, nullptr, &renderPass));
    for (auto& image : images) {
        const VkImageView views[]{image.view, depthView};
        VkFramebufferCreateInfo fb{};
        fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fb.renderPass = renderPass;
        fb.attachmentCount = 2;
        fb.pAttachments = views;
        fb.width = extent.width;
        fb.height = extent.height;
        fb.layers = 1;
        vkcheck(vkCreateFramebuffer(device, &fb, nullptr, &image.framebuffer));
    }
    if (canCapture) {
        create_buffer(screenshot, VkDeviceSize(extent.width) * extent.height * 4,
                      VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    }
}

// Освобождение ресурсов swapchain перед пересозданием или завершением
void App::clear_swap() {
    if (imguiVulkan) {
        ImGui_ImplVulkan_Shutdown();
        imguiVulkan = false;
    }
    if (pipeline) {
        vkDestroyPipeline(device, pipeline, nullptr);
        pipeline = {};
    }
    for (auto& i : images) {
        if (i.framebuffer) {
            vkDestroyFramebuffer(device, i.framebuffer, nullptr);
        }
        if (i.view) {
            vkDestroyImageView(device, i.view, nullptr);
        }
        if (i.rendered) {
            vkDestroySemaphore(device, i.rendered, nullptr);
        }
    }
    images.clear();
    if (renderPass) {
        vkDestroyRenderPass(device, renderPass, nullptr);
        renderPass = {};
    }
    if (depthView) {
        vkDestroyImageView(device, depthView, nullptr);
        depthView = {};
    }
    if (depth) {
        vkDestroyImage(device, depth, nullptr);
        depth = {};
    }
    if (depthMemory) {
        vkFreeMemory(device, depthMemory, nullptr);
        depthMemory = {};
    }
    if (swap) {
        vkDestroySwapchainKHR(device, swap, nullptr);
        swap = {};
    }
    clear_buffer(screenshot);
}

// Загрузка предварительно скомпилированного SPIR-V шейдера
VkShaderModule App::shader(const char* name) {
    const auto path = shaderDir / name;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("Shader not found: " + path.string());
    }
    const std::streamoff size = in.tellg();
    if (size < 20 || size % 4) {
        throw std::runtime_error("Bad SPIR-V size: " + path.string());
    }
    std::vector<uint32_t> words(std::size_t(size / 4));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(words.data()), size) || words.front() != 0x07230203u) {
        throw std::runtime_error("Bad SPIR-V data: " + path.string());
    }
    VkShaderModuleCreateInfo m{};
    m.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    m.codeSize = std::size_t(size);
    m.pCode = words.data();
    VkShaderModule result{};
    vkcheck(vkCreateShaderModule(device, &m, nullptr, &result));
    return result;
}

// Создание графического конвейера для отрисовки октаэдра
void App::create_pipeline() {
    struct Modules {
        VkDevice device;
        VkShaderModule vert{}, frag{};

        ~Modules() {
            if (frag) {
                vkDestroyShaderModule(device, frag, nullptr);
            }
            if (vert) {
                vkDestroyShaderModule(device, vert, nullptr);
            }
        }
    } modules{device};

    modules.vert = shader("figure.vert.spv");
    modules.frag = shader("figure.frag.spv");
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (auto& s : stages) {
        s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        s.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = modules.vert;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = modules.frag;
    // Описываем формат вершины: координаты и нормаль
    const VkVertexInputBindingDescription b{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, p)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, n)}};
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &b;
    vi.vertexAttributeDescriptionCount = 2;
    vi.pVertexAttributeDescriptions = attributes;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo ra{};
    ra.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    ra.polygonMode = VK_POLYGON_MODE_FILL;
    ra.cullMode = VK_CULL_MODE_NONE;
    ra.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    ra.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    // Тест глубины оставляет видимой ближайшую к камере поверхность
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                           VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    // Viewport и scissor могут меняться без пересоздания конвейера
    const VkDynamicState modes[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{};
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = modes;
    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &ra;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = pipelineLayout;
    ci.renderPass = renderPass;
    vkcheck(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));
}

void App::init_imgui_vulkan() {
    ImGui_ImplVulkan_InitInfo i{};
    i.ApiVersion = VK_API_VERSION_1_0;
    i.Instance = instance;
    i.PhysicalDevice = gpu;
    i.Device = device;
    i.QueueFamily = graphics;
    i.Queue = graphicsQueue;
    i.DescriptorPool = imguiPool;
    i.RenderPass = renderPass;
    i.MinImageCount = minImages;
    i.ImageCount = uint32_t(images.size());
    i.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    i.CheckVkResultFn = vkcheck;
    if (!ImGui_ImplVulkan_Init(&i)) {
        throw std::runtime_error("Dear ImGui Vulkan initialization failed");
    }
    imguiVulkan = true;
}

// Пересоздание зависимых от размера окна ресурсов при изменении размера
void App::rebuild() {
    int w, h;
    glfwGetFramebufferSize(window, &w, &h);
    if (!w || !h) {
        return;
    }
    vkcheck(vkDeviceWaitIdle(device));
    clear_swap();
    create_swap();
    create_pipeline();
    init_imgui_vulkan();
    resized = false;
}

// Инициализация окна, Vulkan и пользовательского интерфейса
void App::start() {
    glfwSetErrorCallback([](int, const char* text) {
        std::cerr << "[GLFW] " << text << '\n';
    });
    if (!glfwInit()) {
        throw std::runtime_error("GLFW initialization failed");
    }
    glfwStarted = true;
    if (!glfwVulkanSupported()) {
        throw std::runtime_error("Vulkan not found. Install/update your graphics driver.");
    }
    // Учитываем DPI монитора при выборе стартового размера окна
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    float dpi = 1.f;
    int workW = 1180, workH = 720;
    if (auto* monitor = glfwGetPrimaryMonitor()) {
        glfwGetMonitorContentScale(monitor, &dpi, nullptr);
        glfwGetMonitorWorkarea(monitor, nullptr, nullptr, &workW, &workH);
    }
    window =
        glfwCreateWindow(std::max(800, std::min(int(1180 * std::clamp(dpi, 1.f, 3.f)), int(workW * .90f))),
                         std::max(540, std::min(int(720 * std::clamp(dpi, 1.f, 3.f)), int(workH * .90f))),
                         "Computer Graphics | Lab 01 - Regular Octahedron", nullptr, nullptr);
    if (!window) {
        throw std::runtime_error("Window creation failed");
    }
    glfwSetWindowSizeLimits(window, 800, 540, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwSetWindowUserPointer(window, this);
    glfwSetFramebufferSizeCallback(window, [](GLFWwindow* w, int, int) {
        static_cast<App*>(glfwGetWindowUserPointer(w))->resized = true;
    });
    create_instance();
    create_device();
    create_resources();
    create_swap();
    create_pipeline();
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    imguiContext = true;
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImFontConfig font{};
    font.SizePixels = 39.f;
    ImGui::GetIO().Fonts->AddFontDefault(&font);
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {14, 14};
    style.FramePadding = {7, 5};
    style.FrameRounding = 5;
    style.WindowRounding = 0;
    style.ItemSpacing = {8, 7};
    uiBase = style;
    if (!ImGui_ImplGlfw_InitForVulkan(window, true)) {
        throw std::runtime_error("Dear ImGui GLFW initialization failed");
    }
    imguiGlfw = true;
    glfwGetWindowContentScale(window, &uiScale, nullptr);
    uiScale = std::clamp(uiScale, 1.f, 3.f);
    init_imgui_vulkan();
}

// Деструктор: освобождаем ресурсы в обратном порядке после остановки GPU
App::~App() {
    if (device) {
        vkDeviceWaitIdle(device);
    }
    if (device) {
        clear_swap();
    }
    if (imguiGlfw) {
        ImGui_ImplGlfw_Shutdown();
    }
    if (imguiContext) {
        ImGui::DestroyContext();
    }
    if (device) {
        if (imguiPool) {
            vkDestroyDescriptorPool(device, imguiPool, nullptr);
        }
        if (descriptorPool) {
            vkDestroyDescriptorPool(device, descriptorPool, nullptr);
        }
        clear_buffer(objectUbo);
        clear_buffer(mesh.vertices);
        clear_buffer(mesh.indices);
        if (pipelineLayout) {
            vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
        }
        if (setLayout) {
            vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
        }
        if (acquired) {
            vkDestroySemaphore(device, acquired, nullptr);
        }
        if (fence) {
            vkDestroyFence(device, fence, nullptr);
        }
        if (commandPool) {
            vkDestroyCommandPool(device, commandPool, nullptr);
        }
        vkDestroyDevice(device, nullptr);
    }
    if (surface) {
        vkDestroySurfaceKHR(instance, surface, nullptr);
    }
    if (messenger) {
        auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy) {
            destroy(instance, messenger, nullptr);
        }
    }
    if (instance) {
        vkDestroyInstance(instance, nullptr);
    }
    if (window) {
        glfwDestroyWindow(window);
    }
    if (glfwStarted) {
        glfwTerminate();
    }
}

float panel_width(float s) {
    return std::min(350.f * s, ImGui::GetIO().DisplaySize.x * .55f);
}

void App::ui(float dt) {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    const float s = uiScale;
    // Каждый кадр масштабируем исходный стиль, не накапливая масштаб
    ImGui::GetStyle() = uiBase;
    ImGui::GetStyle().ScaleAllSizes(s);
    ImGui::GetIO().FontGlobalScale = s / 3.f;
    ImGui::NewFrame();
    const auto size = ImGui::GetIO().DisplaySize;
    panelWidth = panel_width(s);

    // GLFW читает клавиши напрямую; ввод чисел в ImGui не должен менять сцену
    if (glfwGetWindowAttrib(window, GLFW_FOCUSED) && !ImGui::GetIO().WantTextInput) {
        const auto key = [&](int k) {
            return glfwGetKey(window, k) == GLFW_PRESS ? 1.f : 0.f;
        };
        if (key(GLFW_KEY_P)) {
            projection = 0;
        }
        if (key(GLFW_KEY_O)) {
            projection = 1;
        }
        angles.y += (key(GLFW_KEY_RIGHT) - key(GLFW_KEY_LEFT)) * 75 * dt;
        angles.x += (key(GLFW_KEY_DOWN) - key(GLFW_KEY_UP)) * 75 * dt;
        position.x = std::clamp(position.x + (key(GLFW_KEY_D) - key(GLFW_KEY_A)) * 1.5f * dt, -2.f, 2.f);
        position.y = std::clamp(position.y + (key(GLFW_KEY_W) - key(GLFW_KEY_S)) * 1.5f * dt, -2.f, 2.f);
        position.z = std::clamp(position.z + (key(GLFW_KEY_E) - key(GLFW_KEY_Q)) * 1.5f * dt, -2.f, 2.f);
        const float k = std::clamp(stretch.x + (key(GLFW_KEY_X) - key(GLFW_KEY_Z)) * dt, .4f, 2.0f);
        stretch = {k, k, k};
        if (key(GLFW_KEY_R)) {
            projection = 0;
            position = {};
            angles = {24, 37, -12};
            stretch = {1, 1, 1};
        }
    }

    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({panelWidth, size.y});
    ImGui::Begin("Controls", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextColored({.52f, .83f, .99f, 1}, "COMPUTER GRAPHICS / LAB 01");
    ImGui::TextWrapped("Variant 02 | Regular octahedron");
    ImGui::TextDisabled("6 vertices / 8 faces");
    ImGui::SetNextItemWidth(-100 * s);
    ImGui::SliderFloat("UI scale", &uiScale, 1.f, 3.f, "%.2fx");
    ImGui::Separator();
    ImGui::TextUnformatted("KEYBOARD CONTROLS");
    ImGui::TextWrapped("P / O: perspective / orthographic");
    ImGui::TextWrapped("Arrow keys: rotate");
    ImGui::TextWrapped("W A S D / Q E: move");
    ImGui::TextWrapped("Z / X: scale down / up");
    ImGui::TextWrapped("R: reset");
    ImGui::Separator();
    ImGui::Text("Projection: %s", projection == 0 ? "Perspective" : "Orthographic");
    ImGui::Text("Scale: %.2f", stretch.x);
    ImGui::BeginDisabled(!canCapture);
    if (ImGui::Button("Screenshot")) {
        captureRequest = true;
    }
    ImGui::EndDisabled();
    if (!info.empty()) {
        ImGui::TextWrapped("%s", info.c_str());
    }
    ImGui::End();
    ImGui::Render();
}

// Полный цикл формирования и показа одного кадра
bool App::frame(float dt, const fs::path& automatic) {
    if (resized) {
        rebuild();
    }
    if (resized) {
        return false;
    }
    // Ждём GPU, чтобы безопасно обновить uniform-буфер и командный буфер
    vkcheck(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    uint32_t index = 0;
    auto status = vkAcquireNextImageKHR(device, swap, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
    if (status == VK_ERROR_OUT_OF_DATE_KHR) {
        resized = true;
        return false;
    }
    vkcheck(status);
    const bool suboptimal = status == VK_SUBOPTIMAL_KHR;
    // Обновляем интерфейс и вычисляем пропорции именно видимой 3D-области
    ui(dt);
    auto& image = images[index];
    const auto left =
        std::min(extent.width - 1, uint32_t(panelWidth * ImGui::GetIO().DisplayFramebufferScale.x));
    const float aspect = float(extent.width - left) / float(extent.height);
    const Mat proj =
        projection == 0 ? perspective(fov * pi / 180, aspect, .1f, 45) : orthographic(ortho, aspect, .1f, 45);
    const Mat viewMatrix = translate({0, 0, -6.7f}) * rotate(0, .15f);
    // Объединяем проекцию, вид камеры и модельную матрицу в MVP
    // Нормали преобразуем обратной транспонированной линейной частью M
    const Uniform u{proj * viewMatrix * model(position, angles, stretch),
                    rotation(angles) * scale({1 / stretch.x, 1 / stretch.y, 1 / stretch.z})};
    std::memcpy(objectUbo.data, &u, sizeof u);
    const bool capture = canCapture && (captureRequest || !automatic.empty());
    if (!automatic.empty() && !canCapture) {
        throw std::runtime_error("This swapchain does not support automated screenshots");
    }
    captureRequest = false;
    vkcheck(vkResetCommandBuffer(command, 0));
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkcheck(vkBeginCommandBuffer(command, &begin));
    std::array<VkClearValue, 2> clear{};
    clear[0].color = {{.010f, .018f, .035f, 1}};
    clear[1].depthStencil = {1, 0};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = renderPass;
    pass.framebuffer = image.framebuffer;
    pass.renderArea = {{0, 0}, extent};
    pass.clearValueCount = 2;
    pass.pClearValues = clear.data();
    vkCmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
    // Ограничиваем отрисовку геометрии областью справа от панели UI
    const VkViewport vp{float(left), 0, float(extent.width - left), float(extent.height), 0, 1};
    const VkRect2D rect{{int32_t(left), 0}, {extent.width - left, extent.height}};
    vkCmdSetViewport(command, 0, 1, &vp);
    vkCmdSetScissor(command, 0, 1, &rect);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(command, 0, 1, &mesh.vertices.handle, &offset);
    vkCmdBindIndexBuffer(command, mesh.indices.handle, 0, VK_INDEX_TYPE_UINT32);
    // Один набор дескрипторов и одна команда рисования октаэдра
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &objectSet, 0,
                            nullptr);
    vkCmdDrawIndexed(command, mesh.count, 1, 0, 0, 0);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), command);
    vkCmdEndRenderPass(command);
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.image = image.color;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkPipelineStageFlags source = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    // Если нужен снимок, переводим изображение в режим копирования
    if (capture) {
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(command, source, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(command, image.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screenshot.handle,
                               1, &copy);
        // Барьер памяти гарантирует доступность записанных GPU пикселей для CPU
        VkBufferMemoryBarrier host{};
        host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        host.buffer = screenshot.handle;
        host.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0,
                             nullptr, 1, &host, 0, nullptr);
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        source = VK_PIPELINE_STAGE_TRANSFER_BIT;
    }
    // Переводим изображение в режим показа и завершаем запись команд
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.dstAccessMask = 0;
    vkCmdPipelineBarrier(command, source, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);
    vkcheck(vkEndCommandBuffer(command));
    // Отправляем команды в графическую очередь после готовности изображения
    vkcheck(vkResetFences(device, 1, &fence));
    const VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &acquired;
    submit.pWaitDstStageMask = &wait;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &image.rendered;
    vkcheck(vkQueueSubmit(graphicsQueue, 1, &submit, fence));
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &image.rendered;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swap;
    presentInfo.pImageIndices = &index;
    status = vkQueuePresentKHR(presentQueue, &presentInfo);
    if (status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_SUBOPTIMAL_KHR || suboptimal) {
        resized = true;
    }
    if (status != VK_ERROR_OUT_OF_DATE_KHR) {
        vkcheck(status);
    }
    if (capture) {
        vkcheck(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
        auto file = automatic;
        if (file.empty()) {
            do {
                file = fs::path("screenshots") / ("octahedron_" + std::to_string(++shot) + ".bmp");
            } while (fs::exists(file));
        }
        try {
            save_bmp(file);
            info = "Saved: " + file.generic_string();
        } catch (const std::exception& e) {
            if (!automatic.empty()) {
                throw;
            }
            info = e.what();
        }
    }
    return true;
}

// Сохранение изображения в простом 32-битном BMP без внешних библиотек
void App::save_bmp(const fs::path& path) {
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        throw std::runtime_error("Cannot write screenshot: " + path.string());
    }
    const auto n = extent.width * extent.height * 4u;
    auto little = [&](uint32_t x, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            out.put(char((x >> (8 * i)) & 255u));
        }
    };
    out.put('B');
    out.put('M');
    little(54 + n, 4);
    little(0, 4);
    little(54, 4);
    little(40, 4);
    little(extent.width, 4);
    little(extent.height, 4);
    little(1, 2);
    little(32, 2);
    little(0, 4);
    little(n, 4);
    for (int i = 0; i < 4; ++i) {
        little(0, 4);
    }
    // Преобразуем порядок цветовых каналов в BGRA и переворачиваем строки
    const bool rgba = colorFormat == VK_FORMAT_R8G8B8A8_SRGB || colorFormat == VK_FORMAT_R8G8B8A8_UNORM;
    const auto* data = static_cast<const unsigned char*>(screenshot.data);
    std::vector<char> row(std::size_t(extent.width) * 4);
    for (uint32_t y = extent.height; y > 0; --y) {
        const auto* in = data + std::size_t(y - 1) * row.size();
        for (uint32_t x = 0; x < extent.width; ++x) {
            const auto o = std::size_t(x) * 4;
            row[o + 0] = char(in[o + (rgba ? 2 : 0)]);
            row[o + 1] = char(in[o + 1]);
            row[o + 2] = char(in[o + (rgba ? 0 : 2)]);
            row[o + 3] = char(255);
        }
        out.write(row.data(), std::streamsize(row.size()));
    }
    if (!out) {
        throw std::runtime_error("Could not finish screenshot: " + path.string());
    }
}
}

int main(int argc, char** argv) {
    try {
        const bool smoke = argc == 2 && std::string(argv[1]) == "--smoke";
        if (argc > 1 && !smoke) {
            std::cerr << "Usage: CG_Lab1 [--smoke]\n";
            return 2;
        }
        bool usedValidation = false;
        {
            // Загружаем шейдеры из соседнего каталога и запускаем приложение
            App app;
            app.shaderDir = fs::absolute(argv[0]).parent_path() / "shaders";
            app.start();
            usedValidation = app.validation;
            // Автоматическая проверка сцен, проекций и максимального масштаба UI
            if (smoke) {
                const char* files[]{"01_perspective.bmp", "02_orthographic.bmp", "03_transformed.bmp",
                                    "04_ui_scale_max.bmp"};
                for (int state = 0; state < 4; ++state) {
                    app.projection = state == 0 ? 0 : 1;
                    if (state == 2) {
                        app.angles = {40, 65, 10};
                        app.stretch = {1.3f, 1.3f, 1.3f};
                        app.position.y = .32f;
                    }
                    if (state == 3) {
                        app.uiScale = 3.f;
                    }
                    bool drawn = false;
                    for (int retry = 0; retry < 30 && !drawn && !glfwWindowShouldClose(app.window); ++retry) {
                        glfwPollEvents();
                        drawn = app.frame(0, fs::path("screenshots") / files[state]);
                        if (!drawn) {
                            glfwWaitEventsTimeout(.05);
                        }
                    }
                    if (!drawn) {
                        throw std::runtime_error("Could not render smoke-test frame");
                    }
                }
            } else {
                // Интерактивный цикл: события окна, время кадра и отрисовка
                double last = glfwGetTime();
                while (!glfwWindowShouldClose(app.window)) {
                    glfwPollEvents();
                    const double now = glfwGetTime();
                    if (!app.frame(float(std::min(now - last, .05)))) {
                        glfwWaitEventsTimeout(.05);
                    }
                    last = now;
                }
            }
        }
        if (smoke) {
            std::cout
                << "Rendered four frames (including maximum UI scale) and saved screenshots. Validation: "
                << (usedValidation ? "enabled" : "unavailable") << "; errors: " << validationErrors.load()
                << '\n';
        }
        return validationErrors.load() ? 1 : 0;
    } catch (const std::exception& e) {
        std::cerr << "CG Lab 1: " << e.what() << '\n';
        return 1;
    }
}
