#include "lighting.hpp"
#include "texture.hpp"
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

struct Texture {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    uint32_t width{}, height{};
};

struct ShadowMap {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    VkFormat format{};
};

// Структура Uniform объявлена в lighting.hpp и совпадает с GLSL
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

    // Один набор дескрипторов: динамический UBO, альбедо и карта теней
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool descriptorPool{}, imguiPool{};
    VkDescriptorSet objectSet{};
    Buffer objectUbo{};

    // Октаэдр и пол используют один динамический UBO (два элемента)
    static constexpr uint32_t modelCount = 2, shadowSize = 2048;
    VkDeviceSize uniformStride{};
    std::array<GpuMesh, modelCount> meshes{};
    Texture texture{};
    ShadowMap shadow{};
    VkPipeline shadowPipeline{};
    bool shadowReady = false; // отслеживаем layout карты между кадрами
    fs::path texturePath;

    // Командные буферы, средства синхронизации и память для снимка экрана
    std::vector<FrameImage> images;
    VkCommandPool commandPool{};
    VkCommandBuffer command{};
    VkSemaphore acquired{};
    VkFence fence{};
    Buffer screenshot{};
    fs::path shaderDir;
    uint32_t minImages = 2;

    // Камера, направленный свет, рассеянное освещение и материал одной модели
    Camera camera{};
    Material material{};
    Vec ambientTint{.63f, .73f, 1.f}, dirTint{1, .93f, .81f};
    float ambientStrength = .33f, dirYaw = 100, dirPitch = -43, dirStrength = 1.65f;

    // halfExtent - половина стороны ортографической области солнца; bias - поправка глубины
    float shadowHalfExtent = 5.f, depthBias = .0012f;
    bool shadowsEnabled = true, dirEnabled = true, captureRequest = false;
    int shot = 0;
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
    void create_shadow_resources();
    void create_shadow_pipeline();
    void render_shadow();
    void draw_models();
    void clear_shadow();
    void init_imgui_vulkan();
    uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags flags);
    VkImageView view(VkImage image, VkFormat format, VkImageAspectFlags aspect);
    void create_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags memory = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void begin_upload();
    void end_upload();
    void upload_buffer(Buffer& target, const void* data, VkDeviceSize size, VkBufferUsageFlags usage);
    void create_texture();
    void clear_texture();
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
    a.pApplicationName = "CG Lab 4";
    a.apiVersion = VK_API_VERSION_1_3;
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
        // Dynamic Rendering входит в основное API Vulkan 1.3
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(g, &props);
        if (props.apiVersion < VK_API_VERSION_1_3 || props.limits.maxImageDimension2D < shadowSize) {
            continue;
        }
        VkPhysicalDeviceDynamicRenderingFeatures dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
        VkPhysicalDeviceFeatures2 features{};
        features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features.pNext = &dynamic;
        vkGetPhysicalDeviceFeatures2(g, &features);
        if (!dynamic.dynamicRendering) {
            continue;
        }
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
        // Для карты теней формат должен поддерживать и depth attachment, и sampled image со сравнением
        VkFormat sf = VK_FORMAT_UNDEFINED;
        for (auto f : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
            VkFormatProperties3 p3{};
            p3.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3;
            VkFormatProperties2 p2{};
            p2.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
            p2.pNext = &p3;
            vkGetPhysicalDeviceFormatProperties2(g, f, &p2);
            constexpr VkFormatFeatureFlags2 required = VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT |
                                                       VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT |
                                                       VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
            if ((p3.optimalTilingFeatures & required) == required) {
                sf = f;
                break;
            }
        }
        if (sf == VK_FORMAT_UNDEFINED) {
            continue;
        }
        // Предпочитаем дискретную видеокарту и общую очередь графики и показа
        const int score =
            (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 10 : 0) + (gr == pr ? 1 : 0);
        if (score > best) {
            best = score;
            gpu = g;
            graphics = gr;
            present = pr;
            depthFormat = df;
            shadow.format = sf;
        }
    }
    if (!gpu) {
        throw std::runtime_error(
            "No GPU supports Vulkan 1.3 Dynamic Rendering and sampled depth comparison. Check the video driver.");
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
    // Явно включаем dynamicRendering при создании логического устройства
    VkPhysicalDeviceDynamicRenderingFeatures dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynamic.dynamicRendering = VK_TRUE;
    VkDeviceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.pNext = &dynamic;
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

// Выделение буфера: для staging/UBO - память CPU, для постоянной геометрии - VRAM
void App::create_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage,
                        VkMemoryPropertyFlags memory) {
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
    a.memoryTypeIndex = memory_type(req.memoryTypeBits, memory);
    vkcheck(vkAllocateMemory(device, &a, nullptr, &b.memory));
    // Привязываем память; отображаем в CPU только host-visible буферы
    vkcheck(vkBindBufferMemory(device, b.handle, b.memory, 0));
    if (memory & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        vkcheck(vkMapMemory(device, b.memory, 0, size, 0, &b.data));
    }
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

#include "texture_upload.inc"
#include "shadow.inc"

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

    // Binding 0 - динамический UBO, 1 - PNG-альбедо, 2 - карта теней
    VkDescriptorSetLayoutBinding bindings[3]{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dl{};
    dl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dl.bindingCount = 3;
    dl.pBindings = bindings;
    vkcheck(vkCreateDescriptorSetLayout(device, &dl, nullptr, &setLayout));
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &setLayout;
    vkcheck(vkCreatePipelineLayout(device, &pl, nullptr, &pipelineLayout));
    VkDescriptorPoolSize ps[]{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1},
                              {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}};
    VkDescriptorPoolCreateInfo pc{};
    pc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pc.maxSets = 1;
    pc.poolSizeCount = 2;
    pc.pPoolSizes = ps;
    vkcheck(vkCreateDescriptorPool(device, &pc, nullptr, &descriptorPool));
    VkDescriptorSetAllocateInfo da{};
    da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    da.descriptorPool = descriptorPool;
    da.descriptorSetCount = 1;
    da.pSetLayouts = &setLayout;
    vkcheck(vkAllocateDescriptorSets(device, &da, &objectSet));

    // Рассчитываем выровненный размер элемента массива динамического UBO
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(gpu, &props);
    uniformStride = aligned_size(sizeof(Uniform), props.limits.minUniformBufferOffsetAlignment);
    create_buffer(objectUbo, uniformStride * modelCount, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    // Декодируем PNG с диска, загружаем в VRAM и создаём сэмплер
    create_texture();
    create_shadow_resources();
    VkDescriptorBufferInfo bi{objectUbo.handle, 0, sizeof(Uniform)};
    VkDescriptorImageInfo ii{texture.sampler, texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo siShadow{shadow.sampler, shadow.view,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[3]{};
    for (auto& w : writes) {
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = objectSet;
        w.descriptorCount = 1;
    }
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    writes[0].pBufferInfo = &bi;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &ii;
    writes[2].dstBinding = 2;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo = &siShadow;
    vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
    VkDescriptorPoolSize uiPool{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32};
    pc.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pc.maxSets = 32;
    pc.poolSizeCount = 1;
    pc.pPoolSizes = &uiPool;
    vkcheck(vkCreateDescriptorPool(device, &pc, nullptr, &imguiPool));
    const std::array<Mesh, modelCount> data{make_octahedron(), make_floor()};
    for (uint32_t i = 0; i < modelCount; ++i) {
        const auto& obj = data[i];
        auto& mesh = meshes[i];
        const auto v = obj.vertices.size() * sizeof(Vertex), ind = obj.indices.size() * sizeof(uint32_t);
        // Как и в ЛР №3, обе копии выполняются через staging
        upload_buffer(mesh.vertices, obj.vertices.data(), v, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        upload_buffer(mesh.indices, obj.indices.data(), ind, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        mesh.count = uint32_t(obj.indices.size());
        mesh.vertexCount = uint32_t(obj.vertices.size());
    }
    create_shadow_pipeline();
    std::cout << "GPU: " << props.deviceName << "; model UBO size " << sizeof(Uniform) << ", dynamic stride "
              << uniformStride << ", alignment " << props.limits.minUniformBufferOffsetAlignment
              << "; device-local vertex and index buffers via staging\n";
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
    // Описываем формат вершины: позиция, нормаль и текстурные UV
    const VkVertexInputBindingDescription b{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, p)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, n)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)}};
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &b;
    vi.vertexAttributeDescriptionCount = 3;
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
    i.ApiVersion = VK_API_VERSION_1_3;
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
                         "Computer Graphics | Lab 04 - Shadow Mapping", nullptr, nullptr);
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
        clear_texture();
        clear_shadow();
        for (auto& mesh : meshes) {
            clear_buffer(mesh.vertices);
            clear_buffer(mesh.indices);
        }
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

#include "controls.inc"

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
    // Вычисляем проекцию обычной камеры и ортографическую проекцию солнца
    const Mat viewProjection = perspective(radians(camera.fov), aspect, .1f, 65.f) *
                               camera_view(camera.eye, camera.yaw, camera.pitch, camera.roll);
    const Vec ray = forward(dirYaw, dirPitch);
    const Mat sunVP = sun_view_projection(ray, shadowHalfExtent);
    // Формируем общий UBO каждой модели, включая матрицу света и depth bias
    const auto object = [&](Mat transform, Mat normals, Vec4 surface, Vec4 specular) {
        return Uniform{viewProjection,
                       transform,
                       normals,
                       sunVP,
                       pack(camera.eye, 1),
                       pack(ambientTint, ambientStrength),
                       pack(ray, 0),
                       pack(dirTint, dirEnabled ? dirStrength : 0),
                       specular,
                       surface,
                       {depthBias, shadowsEnabled ? 1.f : 0.f, 0, 0}};
    };
    // Октаэдр слегка приподнят над полом, чтобы было видно отбрасываемую тень
    const std::array<Uniform, modelCount> models{
        object(model({0, 1.18f, 0}, {15, 27, 9}, {1, 1, 1}), rotation({15, 27, 9}), {1, 1, 1, 1},
               pack(material.specular, material.gloss)),
        object(identity(), identity(), {.38f, .43f, .48f, 0.f}, {.025f, .025f, .025f, 24.f})};
    auto* mapped = static_cast<unsigned char*>(objectUbo.data);
    for (uint32_t i = 0; i < modelCount; ++i) {
        std::memcpy(mapped + i * uniformStride, &models[i], sizeof(Uniform));
    }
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
    // Первый проход каждого кадра: динамический рендеринг карты теней
    render_shadow();
    // Второй проход: основной цвет и глубина с точки зрения обычной камеры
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
    // Рисуем ту же сцену основным конвейером; фрагментный шейдер читает готовую карту теней
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    draw_models();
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
            std::cerr << "Usage: CG_Lab4 [--smoke]\n";
            return 2;
        }
        bool usedValidation = false;
        {
            // Разрешаем пути относительно EXE, поэтому запуск не зависит от текущей директории
            const auto executableDir = fs::absolute(argv[0]).parent_path();
            App app;
            app.shaderDir = executableDir / "shaders";
            app.texturePath = executableDir / "assets" / "albedo.png";
            app.start();
            usedValidation = app.validation;
            if (smoke) {
                const char* files[]{"01_shadow.bmp", "02_no_shadow.bmp", "03_rotated_sun.bmp",
                                    "04_bias_ui.bmp"};
                for (int state = 0; state < 4; ++state) {
                    if (state == 1) {
                        app.shadowsEnabled = false;
                    }
                    if (state == 2) {
                        app.shadowsEnabled = true;
                        app.dirYaw = -65;
                        app.dirPitch = -48;
                    }
                    if (state == 3) {
                        app.shadowHalfExtent = 6.f;
                        app.depthBias = .003f;
                        app.uiScale = 3.f;
                    }
                    bool drawn = false;
                    for (int retry = 0; retry < 30 && !drawn && !glfwWindowShouldClose(app.window); ++retry) {
                        glfwPollEvents();
                        drawn = app.frame(0, executableDir / "smoke" / files[state]);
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
            std::cout << "Rendered four shadow-mapping frames and saved screenshots. Validation: "
                      << (usedValidation ? "enabled" : "unavailable")
                      << "; errors: " << validationErrors.load() << '\n';
        }
        return validationErrors.load() ? 1 : 0;
    } catch (const std::exception& e) {
        std::cerr << "CG Lab 4: " << e.what() << '\n';
        return 1;
    }
}
