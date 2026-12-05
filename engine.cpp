#include <memory>
#if defined(__INTELLISENSE__) || !defined(USE_CPP20_MODULES)
#	include <vulkan/vulkan_raii.hpp>
#else
import vulkan_hpp;
#endif
#include <vulkan_profiles.hpp>

#include <GLFW/glfw3.h>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <limits> // Necessary for std::numeric_limits
#include <algorithm> // Necessary for std::clamp
#include <fstream> // File loading
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_DEFAULT_ALIGNED_GENTYPES
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp> // Linear algebra
#include <glm/gtc/matrix_transform.hpp> // Model Transformations
#include <glm/gtx/hash.hpp>
#include <chrono> // Timekeeping
#include <array>
#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <tiny_gltf.h>

const uint32_t WIDTH  = 800;
const uint32_t HEIGHT = 600;
//Temporary
const std::string MODEL_PATH = "models/viking_room.glb";
const std::string TEXTURE_PATH = "textures/viking_room.png";

const std::vector<char const*> validationLayers = {
    "VK_LAYER_KHRONOS_validation"
};

#ifdef NDEBUG
constexpr bool enableValidationLayers = false;
#else
constexpr bool enableValidationLayers = true;
#endif

constexpr int MAX_FRAMES_IN_FLIGHT = 2;
constexpr int MAX_OBJECTS = 3; // we will soon want more than 3 objects

// Application info structure to store profile support flags
struct AppInfo {
	bool profileSupported = false;
	VpProfileProperties profile;
};

struct Vertex {
	glm::vec3 pos;
	glm::vec3 color;
	glm::vec2 texCoord;

	static vk::VertexInputBindingDescription getBindingDescription() {
		return {.binding = 0, .stride = sizeof(Vertex), .inputRate = vk::VertexInputRate::eVertex};
	}

	static std::array<vk::VertexInputAttributeDescription, 3> getAttributeDescriptions() {
		return {{
			{.location = 0, .binding = 0, .format = vk::Format::eR32G32B32Sfloat, .offset = offsetof(Vertex, pos)},
		    {.location = 1, .binding = 0, .format = vk::Format::eR32G32B32Sfloat, .offset = offsetof(Vertex, color)},
		    {.location = 2, .binding = 0, .format = vk::Format::eR32G32Sfloat, .offset = offsetof(Vertex, texCoord)}
		}};
	}

	bool operator==(const Vertex &other) const {
		return pos == other.pos && color == other.color && texCoord == other.texCoord;
	}
};

template <> struct std::hash<Vertex> {
	size_t operator()(Vertex const &vertex) const noexcept {
		return ((hash<glm::vec3>()(vertex.pos) ^ (hash<glm::vec3>()(vertex.color) << 1)) >> 1) ^ (hash<glm::vec2>()(vertex.texCoord) << 1);
	}
};


struct UniformBufferObject {
    glm::mat4 model;
    glm::mat4 view;
    glm::mat4 proj;
};

struct GameObject {
    glm::vec3 position = {0.0f, 0.0f, 0.0f};
    glm::vec3 rotation = {0.0f, 0.0f, 0.0f};
    glm::vec3 scale = {1.0f, 1.0f, 1.0f};

	// one per frame in flight
    std::vector<vk::raii::Buffer> uniformBuffers;
    std::vector<vk::raii::DeviceMemory> uniformBuffersMemory;
    std::vector<void*> uniformBuffersMapped;

    // one per frame in flight
    std::vector<vk::raii::DescriptorSet> descriptorSets;

    // Calculate model matrix based on position, rotation, and scale
    glm::mat4 getModelMatrix() const {
        glm::mat4 model = glm::mat4(1.0f);
        model = glm::translate(model, position);
        model = glm::rotate(model, rotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
        model = glm::rotate(model, rotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
        model = glm::rotate(model, rotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
        model = glm::scale(model, scale);
        return model;
    }
};

/*
to refactor:
	cmake currently gets libraries like stb and tinygltf from a folder that contains the .h files, can be changed to fetch in on build
*/

class Engine {
  public:
	void run() {
		initWindow();
		initVulkan();
		mainLoop();
		cleanup();
	}

  private:
	AppInfo appInfo;
	GLFWwindow *window = nullptr;
	vk::raii::Context context;
	vk::raii::Instance instance = nullptr;
	vk::raii::DebugUtilsMessengerEXT debugMessenger = nullptr;
	vk::raii::SurfaceKHR surface = nullptr;
	vk::raii::PhysicalDevice physicalDevice = nullptr;
	vk::raii::Device logicalDevice = nullptr;
	vk::raii::Queue graphicsQueue = nullptr;
	uint32_t queueIndex = ~0;

	vk::raii::SwapchainKHR swapChain = nullptr;
	std::vector<vk::Image> swapChainImages;
	vk::SurfaceFormatKHR swapChainSurfaceFormat;
	vk::Extent2D swapChainExtent;
	std::vector<vk::raii::ImageView> swapChainImageViews;

	// Traditional render pass (fallback for non-dynamic rendering)
	vk::raii::RenderPass renderPass = nullptr;
	std::vector<vk::raii::Framebuffer> swapChainFramebuffers;

	vk::raii::DescriptorSetLayout descriptorSetLayout = nullptr;
	vk::raii::PipelineLayout pipelineLayout = nullptr;
	vk::raii::Pipeline graphicsPipeline = nullptr;

	uint32_t mipLevels = 0;
	vk::SampleCountFlagBits msaaSamples = vk::SampleCountFlagBits::e1;
	vk::raii::Image textureImage = nullptr;
	vk::raii::DeviceMemory textureImageMemory = nullptr;
	vk::raii::ImageView textureImageView = nullptr;
	vk::raii::Sampler textureSampler = nullptr;

	vk::raii::Image depthImage = nullptr;
	vk::raii::DeviceMemory depthImageMemory = nullptr;
	vk::raii::ImageView depthImageView = nullptr;
	vk::ImageAspectFlags   depthImageAspect = vk::ImageAspectFlagBits::eDepth;

	vk::raii::Image colorImage = nullptr;
	vk::raii::DeviceMemory colorImageMemory = nullptr;
	vk::raii::ImageView colorImageView = nullptr;

	std::vector<Vertex> vertices;
	std::vector<uint32_t> indices;
	vk::raii::Buffer vertexBuffer = nullptr;
	vk::raii::DeviceMemory vertexBufferMemory = nullptr;
	vk::raii::Buffer indexBuffer = nullptr;
	vk::raii::DeviceMemory indexBufferMemory  = nullptr;
	std::vector<vk::raii::Buffer> uniformBuffers;
	std::vector<vk::raii::DeviceMemory> uniformBuffersMemory;
	std::vector<void *> uniformBuffersMapped;
	vk::raii::DescriptorPool descriptorPool = nullptr;
	std::vector<vk::raii::DescriptorSet> descriptorSets;
	vk::raii::CommandPool commandPool = nullptr;
	std::vector<vk::raii::CommandBuffer> commandBuffers;

	std::vector<vk::raii::Semaphore> presentCompleteSemaphores;
	std::vector<vk::raii::Semaphore> renderFinishedSemaphores;
	std::vector<vk::raii::Fence> inFlightFences;
	uint32_t frameIndex = 0;
	vk::raii::Semaphore timelineSemaphore = nullptr;
	uint64_t timelineValue     = 0;
	bool framebufferResized = false;

	std::vector<const char*> requiredDeviceExtension = {vk::KHRSwapchainExtensionName};

	std::array<GameObject, MAX_OBJECTS> gameObjects;

	void initWindow() {
		glfwInit();

		glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

		window = glfwCreateWindow(WIDTH, HEIGHT, "Vulkan", nullptr, nullptr);
		glfwSetWindowUserPointer(window, this);
		glfwSetFramebufferSizeCallback(window, framebufferResizeCallback);

		glfwSetKeyCallback(window, [](GLFWwindow *w, int key, int, int action, int) {
			if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
				glfwSetWindowShouldClose(w, GLFW_TRUE);
    	});
	}

	static void framebufferResizeCallback(GLFWwindow* window, int width, int height) {
		auto app = reinterpret_cast<Engine*>(glfwGetWindowUserPointer(window));
		app->framebufferResized = true;
	}

	void initVulkan() {
		createInstance();
		setupDebugMessenger();
		createSurface();
		pickPhysicalDevice();
		checkFeatureSupport();
		createLogicalDevice();
		createSwapChain();
		createImageViews();
		// Create traditional render pass if dynamic rendering is not supported
		if (!appInfo.profileSupported) {
			createRenderPass();
			createFramebuffers();
		}
		createDescriptorSetLayout();
		createGraphicsPipeline();
		createCommandPool();
		createColorResources();
		createDepthResources();
		createTextureImage();
		createTextureImageView();
		createTextureSampler();
		loadModel();
		createVertexBuffer();
		createIndexBuffer();
		setupGameObjects();
		createUniformBuffers();
	    createDescriptorPool();
		createDescriptorSets();
		createCommandBuffers();
		createSyncObjects();
	}

	void createInstance() {
		constexpr vk::ApplicationInfo appInfo{
			.pApplicationName   = "VBGE",
			.applicationVersion = VK_MAKE_VERSION( 1, 0, 0 ),
			.pEngineName        = "No Engine",
			.engineVersion      = VK_MAKE_VERSION( 1, 0, 0 ),
			.apiVersion         = vk::ApiVersion14
		};

		// Get the required layers
		std::vector<char const*> requiredLayers;
		if (enableValidationLayers) {
			requiredLayers.assign(validationLayers.begin(), validationLayers.end());
		}

		// Check if the required layers are supported by the Vulkan implementation.
		auto layerProperties = context.enumerateInstanceLayerProperties();
		auto unsupportedLayerIt = std::ranges::find_if(requiredLayers, [&layerProperties](auto const &requiredLayer) {
			return std::ranges::none_of(layerProperties, [requiredLayer](auto const &layerProperty) { 
			return strcmp(layerProperty.layerName, requiredLayer) == 0; });
		});
		if (unsupportedLayerIt != requiredLayers.end()) {
			throw std::runtime_error("Required layer not supported: " + std::string(*unsupportedLayerIt));
		}

		// Get the required extensions.
		auto requiredExtensions = getRequiredInstanceExtensions();

		// Check if the required extensions are supported by the Vulkan implementation.
		auto extensionProperties = context.enumerateInstanceExtensionProperties();
		auto unsupportedPropertyIt = std::ranges::find_if(requiredExtensions, 
			[&extensionProperties](auto const &requiredExtension) {
			return std::ranges::none_of(extensionProperties, [requiredExtension](auto const &extensionProperty) { 
			return strcmp(extensionProperty.extensionName, requiredExtension) == 0; });
		});
		if (unsupportedPropertyIt != requiredExtensions.end()) {
			throw std::runtime_error("Required extension not supported: " + std::string(*unsupportedPropertyIt));
		}

		vk::InstanceCreateInfo createInfo{
			.pApplicationInfo = &appInfo,
			.enabledLayerCount = static_cast<uint32_t>(requiredLayers.size()),
            .ppEnabledLayerNames = requiredLayers.data(),
			.enabledExtensionCount = static_cast<uint32_t>(requiredExtensions.size()),
			.ppEnabledExtensionNames = requiredExtensions.data()
		};

		instance = vk::raii::Instance(context, createInfo);
		
		// Display available extensions in the terminal output.
		auto extensions = context.enumerateInstanceExtensionProperties();

		std::cout << "available extensions:\n";
		for (const auto& extension : extensions) {
			std::cout << '\t' << extension.extensionName << '\n';
		}
	}

	std::vector<const char*> getRequiredInstanceExtensions() {
		uint32_t glfwExtensionCount = 0;
		auto glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwExtensionCount);
		std::vector extensions(glfwExtensions, glfwExtensions + glfwExtensionCount);
		if (enableValidationLayers) {
        extensions.push_back(vk::EXTDebugUtilsExtensionName);
    	}

		return extensions;
	}

	void setupDebugMessenger() {
    	if (!enableValidationLayers) return;
		vk::DebugUtilsMessageSeverityFlagsEXT severityFlags(vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning |
            vk::DebugUtilsMessageSeverityFlagBitsEXT::eError);
    	vk::DebugUtilsMessageTypeFlagsEXT messageTypeFlags(vk::DebugUtilsMessageTypeFlagBitsEXT::eGeneral | 
			vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance | vk::DebugUtilsMessageTypeFlagBitsEXT::eValidation);
    	vk::DebugUtilsMessengerCreateInfoEXT debugUtilsMessengerCreateInfoEXT{
			.messageSeverity = severityFlags,
            .messageType     = messageTypeFlags,
            .pfnUserCallback = &debugCallback
		};
    	debugMessenger = instance.createDebugUtilsMessengerEXT( debugUtilsMessengerCreateInfoEXT );
	}

	static VKAPI_ATTR vk::Bool32 VKAPI_CALL debugCallback(
		vk::DebugUtilsMessageSeverityFlagBitsEXT severity, vk::DebugUtilsMessageTypeFlagsEXT type,
        const vk::DebugUtilsMessengerCallbackDataEXT *pCallbackData, void *pUserData) {
			
		std::cerr << "validation layer: type " << to_string(type) << " msg: " << pCallbackData->pMessage << std::endl;

		if (severity == vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning ||
			severity == vk::DebugUtilsMessageSeverityFlagBitsEXT::eError) {
			std::cerr << "validation layer: type " << to_string(type) << " msg: " << pCallbackData->pMessage << std::endl;
		}

		return vk::False;
	}

	void createSurface() {
    	VkSurfaceKHR _surface;
    	if (glfwCreateWindowSurface(*instance, window, nullptr, &_surface) != 0) {
    	    throw std::runtime_error("failed to create window surface!");
    	}
    	surface = vk::raii::SurfaceKHR(instance, _surface);
	}

	void pickPhysicalDevice() {
		std::vector<vk::raii::PhysicalDevice> physicalDevices = instance.enumeratePhysicalDevices();
		auto const devIter = std::ranges::find_if(physicalDevices, [&](auto const &physicalDevice) { 
			return isDeviceSuitable(physicalDevice); 
		});
		if (devIter == physicalDevices.end()) {
			throw std::runtime_error("failed to find a suitable GPU!");
		}
  		physicalDevice = *devIter;
		msaaSamples    = getMaxUsableSampleCount();
	}

	bool isDeviceSuitable(vk::raii::PhysicalDevice const &physicalDevice) {
		// Check if the physicalDevice supports the Vulkan 1.3 API version
		bool supportsVulkan1_3 = physicalDevice.getProperties().apiVersion >= VK_API_VERSION_1_3;

		// Check if any of the queue families support both graphics and presentation to our surface
		auto queueFamilies = physicalDevice.getQueueFamilyProperties();
		uint32_t qfpIndex      = 0;
		bool supportsGraphicsAndPresent = std::ranges::any_of(
			queueFamilies,
		    [&physicalDevice, &surface = this->surface, &qfpIndex](auto const &qfp) {
			    bool const suitable = (qfp.queueFlags & vk::QueueFlagBits::eGraphics) && physicalDevice.getSurfaceSupportKHR(qfpIndex, *surface);
			    qfpIndex++;
			    return suitable;
		    }
		);

		// Check if all required physicalDevice extensions are available
		auto availableDeviceExtensions = physicalDevice.enumerateDeviceExtensionProperties();
		bool supportsAllRequiredExtensions =
		    std::ranges::all_of(
				requiredDeviceExtension,
		        [&availableDeviceExtensions](auto const &requiredDeviceExtension) {
			        return std::ranges::any_of(availableDeviceExtensions,
			            [requiredDeviceExtension](auto const &availableDeviceExtension) { 
							return strcmp(availableDeviceExtension.extensionName, requiredDeviceExtension) == 0; 
						}
					);
		        });

		// Return true if the physicalDevice meets all the criteria
		return supportsVulkan1_3 && supportsGraphicsAndPresent && supportsAllRequiredExtensions;
	}

	void checkFeatureSupport() {
		// Define the KHR roadmap 2022 profile - more widely supported than 2024
		appInfo.profile = {
		    VP_KHR_ROADMAP_2022_NAME,
		    VP_KHR_ROADMAP_2022_SPEC_VERSION
		};

		// Check if the profile is supported
		VkBool32 supported = VK_FALSE;
		VkResult result = vpGetPhysicalDeviceProfileSupport(
            *instance,
            *physicalDevice,
            &appInfo.profile,
            &supported
		);

		if (result == VK_SUCCESS && supported == VK_TRUE) {
			appInfo.profileSupported = true;
			std::cout << "Using KHR roadmap 2022 profile" << std::endl;
		} else {
			appInfo.profileSupported = false;
			std::cout << "Falling back to traditional rendering (profile not supported)" << std::endl;

			// If we wanted to implement fallback, we would call detectFeatureSupport() here
			// But for this example, we'll just use traditional rendering if the profile isn't supported
		}
	}

	void createLogicalDevice() {
		std::vector<vk::QueueFamilyProperties> queueFamilyProperties = physicalDevice.getQueueFamilyProperties();
		auto graphicsQueueFamilyProperty = std::ranges::find_if(queueFamilyProperties, [](auto const &qfp) 
			{return (qfp.queueFlags & vk::QueueFlagBits::eGraphics) != static_cast<vk::QueueFlags>(0);});
		auto graphicsIndex = static_cast<uint32_t>(std::distance(queueFamilyProperties.begin(), graphicsQueueFamilyProperty));
		float queuePriority = 0.5f; // Needed even for one queue

		vk::DeviceQueueCreateInfo deviceQueueCreateInfo{.queueFamilyIndex = graphicsIndex, .queueCount = 1, .pQueuePriorities = &queuePriority};
		
		for (uint32_t qfpIndex = 0; qfpIndex < queueFamilyProperties.size(); qfpIndex++) {
			if ((queueFamilyProperties[qfpIndex].queueFlags & vk::QueueFlagBits::eGraphics) &&
				physicalDevice.getSurfaceSupportKHR(qfpIndex, *surface)) {
				// found a queue family that supports both graphics and present
				queueIndex = qfpIndex;
				break;
			}
		}
		if (queueIndex == ~0) {
			throw std::runtime_error("Could not find a queue for graphics and present -> terminating");
		}

		if (appInfo.profileSupported) {
			// Create device with Best Practices profile

			// Enable required features
			vk::PhysicalDeviceFeatures2 features2;
			vk::PhysicalDeviceFeatures deviceFeatures{};
			deviceFeatures.samplerAnisotropy = VK_TRUE;
			deviceFeatures.sampleRateShading = VK_TRUE;
			features2.features = deviceFeatures;

			vk::PhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures;
			dynamicRenderingFeatures.dynamicRendering = VK_TRUE;

			vk::PhysicalDeviceSynchronization2Features synchronization2Features;
			synchronization2Features.synchronization2 = VK_TRUE;

			vk::PhysicalDeviceTimelineSemaphoreFeatures timelineSemaphoreFeatures;
			timelineSemaphoreFeatures.timelineSemaphore = VK_TRUE;

			// link the chain: features2 -> dynamic rendering -> sync2 -> timeline semaphores
			features2.pNext                    = &dynamicRenderingFeatures;
			dynamicRenderingFeatures.pNext     = &synchronization2Features;
			synchronization2Features.pNext     = &timelineSemaphoreFeatures;

			// Create a vk::DeviceCreateInfo with the required features
			vk::DeviceCreateInfo vkDeviceCreateInfo{
			    .pNext = &features2,
			    .queueCreateInfoCount = 1,
			    .pQueueCreateInfos = &deviceQueueCreateInfo,
			    .enabledExtensionCount = static_cast<uint32_t>(requiredDeviceExtension.size()),
			    .ppEnabledExtensionNames = requiredDeviceExtension.data()
			};

			// Create the device with the vk::DeviceCreateInfo
			logicalDevice = vk::raii::Device(physicalDevice, vkDeviceCreateInfo);

			std::cout << "Created logical device using KHR roadmap 2022 profile" << std::endl;
		} else {
			// Fallback to manual device creation
			vk::PhysicalDeviceFeatures deviceFeatures{};
			deviceFeatures.samplerAnisotropy = VK_TRUE;
			deviceFeatures.sampleRateShading = VK_TRUE;

			vk::DeviceCreateInfo createInfo{
			    .queueCreateInfoCount = 1,
			    .pQueueCreateInfos = &deviceQueueCreateInfo,
			    .enabledExtensionCount = static_cast<uint32_t>(requiredDeviceExtension.size()),
			    .ppEnabledExtensionNames = requiredDeviceExtension.data(),
			    .pEnabledFeatures = &deviceFeatures};

			logicalDevice = vk::raii::Device(physicalDevice, createInfo);

			std::cout << "Created logical device using manual feature selection" << std::endl;
		}
		graphicsQueue = logicalDevice.getQueue(queueIndex, 0);
	}

	vk::SurfaceFormatKHR chooseSwapSurfaceFormat(const std::vector<vk::SurfaceFormatKHR>& availableFormats) {
		const auto formatIt = std::ranges::find_if(availableFormats,
			[](const auto &format) {return format.format == vk::Format::eB8G8R8A8Srgb && format.colorSpace == vk::ColorSpaceKHR::eSrgbNonlinear;});
		return formatIt != availableFormats.end() ? *formatIt : availableFormats[0];
	}

	vk::PresentModeKHR chooseSwapPresentMode(std::vector<vk::PresentModeKHR> const &availablePresentModes) {
		// Vsync or Triple Buffering, both avoid screen tearing but TB uses more energy because it render frames as fast as possible.
		assert(std::ranges::any_of(availablePresentModes, [](auto presentMode) {return presentMode == vk::PresentModeKHR::eFifo;}));
		return std::ranges::any_of(availablePresentModes, [](const vk::PresentModeKHR value) {return vk::PresentModeKHR::eMailbox == value;}) ?
			vk::PresentModeKHR::eMailbox : // Triple Buffering
			vk::PresentModeKHR::eFifo; // Vsync (not exactly)
	}

	vk::Extent2D chooseSwapExtent(vk::SurfaceCapabilitiesKHR const &capabilities) {
		// currentExtent is only set to the special "undefined" value described above
		// when the window manager lets us choose the extent ourselves; any other value
		// means the surface already dictates a fixed extent that we must use as-is.
		if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
			return capabilities.currentExtent;
		}
		int width, height;
		glfwGetFramebufferSize(window, &width, &height);

		return {
			std::clamp<uint32_t>(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width),
			std::clamp<uint32_t>(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height)
		};
	}

	uint32_t chooseSwapMinImageCount(vk::SurfaceCapabilitiesKHR const &surfaceCapabilities) {
		auto minImageCount = std::max(3u, surfaceCapabilities.minImageCount);
		if ((0 < surfaceCapabilities.maxImageCount) && (surfaceCapabilities.maxImageCount < minImageCount)) {
			minImageCount = surfaceCapabilities.maxImageCount;
		}
		return minImageCount;
	}

	void createSwapChain() {
		vk::SurfaceCapabilitiesKHR surfaceCapabilities = physicalDevice.getSurfaceCapabilitiesKHR(*surface);
		swapChainExtent = chooseSwapExtent(surfaceCapabilities);
		uint32_t minImageCount = chooseSwapMinImageCount(surfaceCapabilities);

		std::vector<vk::SurfaceFormatKHR> availableFormats = physicalDevice.getSurfaceFormatsKHR(*surface);
		swapChainSurfaceFormat = chooseSwapSurfaceFormat(availableFormats);

		std::vector<vk::PresentModeKHR> availablePresentModes = physicalDevice.getSurfacePresentModesKHR(*surface);
		vk::PresentModeKHR presentMode = chooseSwapPresentMode(availablePresentModes);

		vk::SwapchainCreateInfoKHR swapChainCreateInfo{
			.surface          = *surface,
		    .minImageCount    = minImageCount,
		    .imageFormat      = swapChainSurfaceFormat.format,
		    .imageColorSpace  = swapChainSurfaceFormat.colorSpace,
		    .imageExtent      = swapChainExtent,
		    .imageArrayLayers = 1,
		    .imageUsage       = vk::ImageUsageFlagBits::eColorAttachment, // could be eTransferDst if youre doing post-processing, for example.
		    .imageSharingMode = vk::SharingMode::eExclusive, 
		    .preTransform     = surfaceCapabilities.currentTransform,
		    .compositeAlpha   = vk::CompositeAlphaFlagBitsKHR::eOpaque,
		    .presentMode      = presentMode,
		    .clipped          = true
		};
		swapChain = vk::raii::SwapchainKHR(logicalDevice, swapChainCreateInfo);
		swapChainImages = swapChain.getImages();
	}

	vk::raii::ImageView createImageView(vk::Image const &image, vk::Format format, vk::ImageAspectFlags aspectFlags, uint32_t mipLevels) {
		vk::ImageViewCreateInfo viewInfo{
		    .image            = image,
		    .viewType         = vk::ImageViewType::e2D,
		    .format           = format,
		    .subresourceRange = {.aspectMask = aspectFlags, .baseMipLevel = 0, .levelCount = mipLevels, .baseArrayLayer = 0, .layerCount = 1}};
		return vk::raii::ImageView(logicalDevice, viewInfo);
	}

	void createImageViews() {
		assert(swapChainImageViews.empty());

		swapChainImageViews.reserve(swapChainImages.size());
		for (auto &image: swapChainImages) {
			swapChainImageViews.emplace_back(createImageView(image, swapChainSurfaceFormat.format, vk::ImageAspectFlagBits::eColor, 1));
		}
	}

	void createRenderPass() {
		std::cout << "Creating traditional render pass\n";

		// Color attachment description
		vk::AttachmentDescription colorAttachment{
		    .format         = swapChainSurfaceFormat.format,
		    .samples        = msaaSamples,
		    .loadOp         = vk::AttachmentLoadOp::eClear,
		    .storeOp        = vk::AttachmentStoreOp::eStore,
		    .stencilLoadOp  = vk::AttachmentLoadOp::eDontCare,
		    .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
		    .initialLayout  = vk::ImageLayout::eUndefined,
		    .finalLayout    = vk::ImageLayout::eColorAttachmentOptimal};

		vk::AttachmentDescription depthAttachment{
		    .format         = findDepthFormat(),
		    .samples        = msaaSamples,
		    .loadOp         = vk::AttachmentLoadOp::eClear,
		    .storeOp        = vk::AttachmentStoreOp::eDontCare,
		    .stencilLoadOp  = vk::AttachmentLoadOp::eDontCare,
		    .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
		    .initialLayout  = vk::ImageLayout::eUndefined,
		    .finalLayout    = vk::ImageLayout::eDepthStencilAttachmentOptimal};

		vk::AttachmentDescription colorAttachmentResolve{
		    .format         = swapChainSurfaceFormat.format,
		    .samples        = vk::SampleCountFlagBits::e1,
		    .loadOp         = vk::AttachmentLoadOp::eDontCare,
		    .storeOp        = vk::AttachmentStoreOp::eStore,
		    .stencilLoadOp  = vk::AttachmentLoadOp::eDontCare,
		    .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
		    .initialLayout  = vk::ImageLayout::eUndefined,
		    .finalLayout    = vk::ImageLayout::ePresentSrcKHR};

		// Subpass references
		vk::AttachmentReference colorAttachmentRef{
		    .attachment = 0,
		    .layout     = vk::ImageLayout::eColorAttachmentOptimal};

		vk::AttachmentReference depthAttachmentRef{
		    .attachment = 1,
		    .layout     = vk::ImageLayout::eDepthStencilAttachmentOptimal};

		vk::AttachmentReference colorAttachmentResolveRef{
		    .attachment = 2,
		    .layout     = vk::ImageLayout::eColorAttachmentOptimal};

		// Subpass description
		vk::SubpassDescription subpass{
		    .pipelineBindPoint       = vk::PipelineBindPoint::eGraphics,
		    .colorAttachmentCount    = 1,
		    .pColorAttachments       = &colorAttachmentRef,
		    .pResolveAttachments     = &colorAttachmentResolveRef,
		    .pDepthStencilAttachment = &depthAttachmentRef};

		// Dependency to ensure proper image layout transitions
		vk::SubpassDependency dependency{
		    .srcSubpass    = VK_SUBPASS_EXTERNAL,
		    .dstSubpass    = 0,
		    .srcStageMask  = vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eEarlyFragmentTests,
		    .dstStageMask  = vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eEarlyFragmentTests,
		    .srcAccessMask = vk::AccessFlagBits::eNone,
		    .dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eDepthStencilAttachmentWrite};

		// Create the render pass
		std::array attachments = {colorAttachment, depthAttachment, colorAttachmentResolve};
		vk::RenderPassCreateInfo renderPassInfo{
		    .attachmentCount = static_cast<uint32_t>(attachments.size()),
		    .pAttachments    = attachments.data(),
		    .subpassCount    = 1,
		    .pSubpasses      = &subpass,
		    .dependencyCount = 1,
		    .pDependencies   = &dependency};

		renderPass = vk::raii::RenderPass(logicalDevice, renderPassInfo);
	}

	void createFramebuffers() {
		if (appInfo.profileSupported) {
			// No framebuffers needed with dynamic rendering
			std::cout << "Using dynamic rendering, skipping framebuffer creation\n";
			return;
		}

		std::cout << "Creating traditional framebuffers\n";

		swapChainFramebuffers.clear();

		for (size_t i = 0; i < swapChainImageViews.size(); i++) {
			std::array attachments = {
			    *colorImageView,
			    *depthImageView,
			    *swapChainImageViews[i]};

			vk::FramebufferCreateInfo framebufferInfo{
			    .renderPass      = *renderPass,
			    .attachmentCount = static_cast<uint32_t>(attachments.size()),
			    .pAttachments    = attachments.data(),
			    .width           = swapChainExtent.width,
			    .height          = swapChainExtent.height,
			    .layers          = 1};

			swapChainFramebuffers.emplace_back(logicalDevice, framebufferInfo);
		}
	}

	void createDescriptorSetLayout() {
		std::array<vk::DescriptorSetLayoutBinding, 2> bindings{{
			{.binding = 0, 
			 .descriptorType = vk::DescriptorType::eUniformBuffer, 
			 .descriptorCount = 1, 
			 .stageFlags = vk::ShaderStageFlagBits::eVertex},
		    {.binding = 1, 
			 .descriptorType = vk::DescriptorType::eCombinedImageSampler, 
			 .descriptorCount = 1, 
			 .stageFlags = vk::ShaderStageFlagBits::eFragment}
			}};

		vk::DescriptorSetLayoutCreateInfo layoutInfo{.bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
		descriptorSetLayout = vk::raii::DescriptorSetLayout(logicalDevice, layoutInfo);
	}

	void createGraphicsPipeline() {
    	vk::raii::ShaderModule shaderModule = createShaderModule(readFile("shaders/slang.spv"));

		vk::PipelineShaderStageCreateInfo vertShaderStageInfo{ 
			.stage  = vk::ShaderStageFlagBits::eVertex, 
			.module = shaderModule,  
			.pName  = "vertMain" 
		};
		vk::PipelineShaderStageCreateInfo fragShaderStageInfo{ 
			.stage  = vk::ShaderStageFlagBits::eFragment, 
			.module = shaderModule, 
			.pName  = "fragMain" 
		};
		vk::PipelineShaderStageCreateInfo shaderStages[] = {vertShaderStageInfo, fragShaderStageInfo};

		auto bindingDescription = Vertex::getBindingDescription();
		auto attributeDescriptions = Vertex::getAttributeDescriptions();
		vk::PipelineVertexInputStateCreateInfo vertexInputInfo{
			.vertexBindingDescriptionCount   = 1,
            .pVertexBindingDescriptions      = &bindingDescription,
            .vertexAttributeDescriptionCount = static_cast<uint32_t>(attributeDescriptions.size()),
            .pVertexAttributeDescriptions    = attributeDescriptions.data()
		};
		
		vk::PipelineInputAssemblyStateCreateInfo inputAssembly{.topology = vk::PrimitiveTopology::eTriangleList};
		vk::PipelineViewportStateCreateInfo viewportState{.viewportCount = 1, .scissorCount = 1};

		vk::PipelineRasterizationStateCreateInfo rasterizer{
			.depthClampEnable        = vk::False,
		    .rasterizerDiscardEnable = vk::False,
		    .polygonMode             = vk::PolygonMode::eFill,
		    .cullMode                = vk::CullModeFlagBits::eBack,
		    .frontFace               = vk::FrontFace::eCounterClockwise,
		    .depthBiasEnable         = vk::False,
		    .lineWidth               = 1.0f
		};

		vk::PipelineMultisampleStateCreateInfo multisampling{
			.rasterizationSamples = msaaSamples, 
			.sampleShadingEnable = vk::True,
			.minSampleShading = 0.2f  
		};

		vk::PipelineDepthStencilStateCreateInfo depthStencil{
			.depthTestEnable       = vk::True,
			.depthWriteEnable      = vk::True,
			.depthCompareOp        = vk::CompareOp::eLess,
			.depthBoundsTestEnable = vk::False,
			.stencilTestEnable     = vk::False
		};

		vk::PipelineColorBlendAttachmentState colorBlendAttachment{
		    .blendEnable    = vk::False,
		    .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA
		};

		vk::PipelineColorBlendStateCreateInfo colorBlending{
		    .logicOpEnable = vk::False, 
			.logicOp = vk::LogicOp::eCopy, 
			.attachmentCount = 1, 
			.pAttachments = &colorBlendAttachment
		};

		std::vector<vk::DynamicState> dynamicStates = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
		vk::PipelineDynamicStateCreateInfo dynamicState{
			.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size()), 
			.pDynamicStates = dynamicStates.data()
		};

		vk::PipelineLayoutCreateInfo pipelineLayoutInfo{
			.setLayoutCount = 1,
			.pSetLayouts = &*descriptorSetLayout, 
			.pushConstantRangeCount = 0
		};

		pipelineLayout = vk::raii::PipelineLayout(logicalDevice, pipelineLayoutInfo);

		vk::PipelineRenderingCreateInfo pipelineRenderingCreateInfo{ 
			.colorAttachmentCount = 1, 
			.pColorAttachmentFormats = &swapChainSurfaceFormat.format
		};

		vk::Format depthFormat = findDepthFormat();

		vk::StructureChain<vk::GraphicsPipelineCreateInfo, vk::PipelineRenderingCreateInfo> pipelineCreateInfoChain = {
			{.stageCount          = 2,
			.pStages              = shaderStages,
			.pVertexInputState    = &vertexInputInfo,
			.pInputAssemblyState  = &inputAssembly,
			.pViewportState       = &viewportState,
			.pRasterizationState  = &rasterizer,
			.pMultisampleState    = &multisampling,
			.pDepthStencilState   = &depthStencil,
			.pColorBlendState     = &colorBlending,
			.pDynamicState        = &dynamicState,
			.layout               = pipelineLayout,
			.renderPass           = nullptr},
			{.colorAttachmentCount = 1, .pColorAttachmentFormats = &swapChainSurfaceFormat.format, .depthAttachmentFormat = depthFormat}
		};

		if (appInfo.profileSupported) {
			std::cout << "Configuring pipeline for dynamic rendering\n";
		} else {
			std::cout << "Configuring pipeline for traditional render pass\n";
			pipelineCreateInfoChain.unlink<vk::PipelineRenderingCreateInfo>();
			pipelineCreateInfoChain.get<vk::GraphicsPipelineCreateInfo>().renderPass = *renderPass;
		}

		graphicsPipeline = vk::raii::Pipeline(logicalDevice, nullptr, pipelineCreateInfoChain.get<vk::GraphicsPipelineCreateInfo>());
	}

	void createCommandPool() {
		vk::CommandPoolCreateInfo poolInfo{
			.flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
            .queueFamilyIndex = queueIndex
		};

		commandPool = vk::raii::CommandPool(logicalDevice, poolInfo);
	}

	vk::Format findSupportedFormat(const std::vector<vk::Format> &candidates, vk::ImageTiling tiling, vk::FormatFeatureFlags features) {
		for (const auto format : candidates) {
			vk::FormatProperties props = physicalDevice.getFormatProperties(format);
			if (((tiling == vk::ImageTiling::eLinear) && ((props.linearTilingFeatures & features) == features)) ||
			    ((tiling == vk::ImageTiling::eOptimal) && ((props.optimalTilingFeatures & features) == features))) {
				return format;
			}
		}
		throw std::runtime_error("failed to find supported format!");
	}

	vk::Format findDepthFormat() {
		return findSupportedFormat(
			{vk::Format::eD32Sfloat, vk::Format::eD32SfloatS8Uint, vk::Format::eD24UnormS8Uint},
		    vk::ImageTiling::eOptimal,
		    vk::FormatFeatureFlagBits::eDepthStencilAttachment
		);
	}

	void createDepthResources() {
		vk::Format depthFormat = findDepthFormat();

		std::tie(depthImage, depthImageMemory) = createImage(swapChainExtent.width, swapChainExtent.height, 1, msaaSamples, depthFormat, vk::ImageTiling::eOptimal, vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::MemoryPropertyFlagBits::eDeviceLocal);
		depthImageView = createImageView(depthImage, depthFormat, vk::ImageAspectFlagBits::eDepth, 1);
	}

	void createColorResources() {
		vk::Format colorFormat = swapChainSurfaceFormat.format;
		std::tie(colorImage, colorImageMemory) = createImage(
			swapChainExtent.width,
			swapChainExtent.height,
			1,
			msaaSamples,
			colorFormat,
			vk::ImageTiling::eOptimal,
			vk::ImageUsageFlagBits::eTransientAttachment | vk::ImageUsageFlagBits::eColorAttachment,
			vk::MemoryPropertyFlagBits::eDeviceLocal);
		colorImageView = createImageView(colorImage, colorFormat, vk::ImageAspectFlagBits::eColor, 1);
	}

	std::pair<vk::raii::Buffer, vk::raii::DeviceMemory> createBuffer(vk::DeviceSize size, vk::BufferUsageFlags usage, vk::MemoryPropertyFlags properties) {
  		vk::BufferCreateInfo bufferInfo{
			.size 		 = size, 
			.usage 		 = usage, 
			.sharingMode = vk::SharingMode::eExclusive
		};
  		vk::raii::Buffer buffer = vk::raii::Buffer(logicalDevice, bufferInfo);
  		vk::MemoryRequirements memRequirements = buffer.getMemoryRequirements();
  		vk::MemoryAllocateInfo allocInfo{
			.allocationSize  = memRequirements.size, 
			.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, properties)
		};
  		vk::raii::DeviceMemory bufferMemory = vk::raii::DeviceMemory(logicalDevice, allocInfo);
  		buffer.bindMemory(*bufferMemory, 0);
  		return {std::move(buffer), std::move(bufferMemory)};
	}

	void copyBuffer(vk::raii::Buffer &srcBuffer, vk::raii::Buffer &dstBuffer, vk::DeviceSize size) {
		vk::raii::CommandBuffer commandCopyBuffer = beginSingleTimeCommands();
		commandCopyBuffer.copyBuffer(*srcBuffer, *dstBuffer, vk::BufferCopy{.size = size});
		endSingleTimeCommands(std::move(commandCopyBuffer));
	}

	void createTextureImage() {
		int texWidth, texHeight, texChannels;
		stbi_uc *pixels = stbi_load(TEXTURE_PATH.c_str(), &texWidth, &texHeight, &texChannels, STBI_rgb_alpha);
		vk::DeviceSize imageSize = texWidth * texHeight * 4;
		mipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(texWidth, texHeight)))) + 1;

		if (!pixels) {
			throw std::runtime_error("failed to load texture image!");
		}

		auto [stagingBuffer, stagingBufferMemory] =
		    createBuffer(imageSize, vk::BufferUsageFlagBits::eTransferSrc, vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);

		void *data = stagingBufferMemory.mapMemory(0, imageSize);
		memcpy(data, pixels, imageSize);
		stagingBufferMemory.unmapMemory();

		stbi_image_free(pixels);

		std::tie(textureImage, textureImageMemory) = createImage(
			texWidth, texHeight, mipLevels, vk::SampleCountFlagBits::e1,
			vk::Format::eR8G8B8A8Srgb,
			vk::ImageTiling::eOptimal,
			vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferSrc,
			vk::MemoryPropertyFlagBits::eDeviceLocal
		);

		vk::raii::CommandBuffer commandBuffer = beginSingleTimeCommands();
		transitionImageLayout(
			commandBuffer, textureImage, 
			vk::ImageLayout::eUndefined, 
			vk::ImageLayout::eTransferDstOptimal, 
			{}, 
			vk::AccessFlagBits2::eTransferWrite,
			vk::PipelineStageFlagBits2::eTopOfPipe,
			vk::PipelineStageFlagBits2::eTransfer,
			vk::ImageAspectFlagBits::eColor,
			mipLevels);
		copyBufferToImage(commandBuffer, stagingBuffer, textureImage, static_cast<uint32_t>(texWidth), static_cast<uint32_t>(texHeight));
		generateMipmaps(commandBuffer, textureImage, vk::Format::eR8G8B8A8Srgb, texWidth, texHeight, mipLevels);
		endSingleTimeCommands(std::move(commandBuffer));
	}

	void generateMipmaps(
		vk::raii::CommandBuffer &commandBuffer,
		vk::raii::Image &image,
		vk::Format imageFormat,
		int32_t texWidth,
		int32_t texHeight,
		uint32_t mipLevels) {
		// Check if image format supports linear blitting
		vk::FormatProperties formatProperties = physicalDevice.getFormatProperties(imageFormat);
		if (!(formatProperties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImageFilterLinear)) {
			throw std::runtime_error("texture image format does not support linear blitting!");
		}

		vk::ImageMemoryBarrier barrier = {
			.srcAccessMask       = vk::AccessFlagBits::eTransferWrite,
		    .dstAccessMask       = vk::AccessFlagBits::eTransferRead,
		    .oldLayout           = vk::ImageLayout::eTransferDstOptimal,
		    .newLayout           = vk::ImageLayout::eTransferSrcOptimal,
		    .srcQueueFamilyIndex = vk::QueueFamilyIgnored,
		    .dstQueueFamilyIndex = vk::QueueFamilyIgnored,
		    .image               = image,
		    .subresourceRange    = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1}};

		int32_t mipWidth  = texWidth;
		int32_t mipHeight = texHeight;

		for (uint32_t i = 1; i < mipLevels; i++) {
			barrier.subresourceRange.baseMipLevel = i - 1;
			barrier.oldLayout                     = vk::ImageLayout::eTransferDstOptimal;
			barrier.newLayout                     = vk::ImageLayout::eTransferSrcOptimal;
			barrier.srcAccessMask                 = vk::AccessFlagBits::eTransferWrite;
			barrier.dstAccessMask                 = vk::AccessFlagBits::eTransferRead;

			commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, barrier);

			vk::ImageBlit blit = {
				.srcSubresource = {.aspectMask = vk::ImageAspectFlagBits::eColor, .mipLevel = i - 1, .layerCount = 1},
			    .srcOffsets     = std::array<vk::Offset3D, 2>({{}, {mipWidth, mipHeight, 1}}),
			    .dstSubresource = {.aspectMask = vk::ImageAspectFlagBits::eColor, .mipLevel = i, .layerCount = 1},
			    .dstOffsets     = std::array<vk::Offset3D, 2>({{}, {1 < mipWidth ? mipWidth / 2 : 1, 1 < mipHeight ? mipHeight / 2 : 1, 1}})};

			commandBuffer.blitImage(image, vk::ImageLayout::eTransferSrcOptimal, image, vk::ImageLayout::eTransferDstOptimal, blit, vk::Filter::eLinear);

			barrier.oldLayout     = vk::ImageLayout::eTransferSrcOptimal;
			barrier.newLayout     = vk::ImageLayout::eShaderReadOnlyOptimal;
			barrier.srcAccessMask = vk::AccessFlagBits::eTransferRead;
			barrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;

			commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {}, barrier);

			if (1 < mipWidth) {
				mipWidth /= 2;
			}
			if (1 < mipHeight) {
				mipHeight /= 2;
			}
		}

		barrier.subresourceRange.baseMipLevel = mipLevels - 1;
		barrier.oldLayout = vk::ImageLayout::eTransferDstOptimal;
		barrier.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
		barrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
		barrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;

		commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {}, barrier);
	}

	vk::SampleCountFlagBits getMaxUsableSampleCount() {
		vk::PhysicalDeviceProperties physicalDeviceProperties = physicalDevice.getProperties();

		vk::SampleCountFlags counts = physicalDeviceProperties.limits.framebufferColorSampleCounts & physicalDeviceProperties.limits.framebufferDepthSampleCounts;
		if (counts & vk::SampleCountFlagBits::e64) { return vk::SampleCountFlagBits::e64; }
		if (counts & vk::SampleCountFlagBits::e32) { return vk::SampleCountFlagBits::e32; }
		if (counts & vk::SampleCountFlagBits::e16) { return vk::SampleCountFlagBits::e16; }
		if (counts & vk::SampleCountFlagBits::e8) { return vk::SampleCountFlagBits::e8; }
		if (counts & vk::SampleCountFlagBits::e4) { return vk::SampleCountFlagBits::e4; }
		if (counts & vk::SampleCountFlagBits::e2) { return vk::SampleCountFlagBits::e2; }

		return vk::SampleCountFlagBits::e1;
	}

	void createTextureImageView() {
		textureImageView = createImageView(*textureImage, vk::Format::eR8G8B8A8Srgb, vk::ImageAspectFlagBits::eColor, mipLevels);
	}

	void createTextureSampler() {
		vk::PhysicalDeviceProperties properties = physicalDevice.getProperties();
		vk::SamplerCreateInfo samplerInfo{
		    .magFilter        = vk::Filter::eLinear,
		    .minFilter        = vk::Filter::eLinear,
		    .mipmapMode       = vk::SamplerMipmapMode::eLinear,
		    .addressModeU     = vk::SamplerAddressMode::eRepeat,
		    .addressModeV     = vk::SamplerAddressMode::eRepeat,
		    .addressModeW     = vk::SamplerAddressMode::eRepeat,
		    .mipLodBias       = 0.0f,
		    .anisotropyEnable = vk::True,
		    .maxAnisotropy    = properties.limits.maxSamplerAnisotropy,
		    .compareEnable    = vk::False,
		    .compareOp        = vk::CompareOp::eAlways,
		    .minLod           = 0.0f,
		    .maxLod           = vk::LodClampNone};
		textureSampler = vk::raii::Sampler(logicalDevice, samplerInfo);
	}

	void copyBufferToImage(vk::raii::CommandBuffer &commandBuffer, const vk::raii::Buffer &buffer, vk::raii::Image &image, uint32_t width, uint32_t height) {
		vk::BufferImageCopy region{
			.bufferOffset      = 0,
		    .bufferRowLength   = 0,
		    .bufferImageHeight = 0,
		    .imageSubresource  = {.aspectMask = vk::ImageAspectFlagBits::eColor, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
		    .imageOffset       = {0, 0, 0},
		    .imageExtent       = {width, height, 1}
		};
		commandBuffer.copyBufferToImage(buffer, image, vk::ImageLayout::eTransferDstOptimal, region);
	}

	std::pair<vk::raii::Image, vk::raii::DeviceMemory> createImage(
		uint32_t width, 
		uint32_t height, 
		uint32_t mipLevels, 
	    vk::SampleCountFlagBits numSamples,
		vk::Format format, 
		vk::ImageTiling tiling, 
		vk::ImageUsageFlags usage, 
		vk::MemoryPropertyFlags properties) {
		vk::ImageCreateInfo imageInfo{
			.imageType   = vk::ImageType::e2D,
		    .format      = format,
		    .extent      = {width, height, 1},
		    .mipLevels   = mipLevels,
		    .arrayLayers = 1,
		    .samples     = numSamples,
		    .tiling      = tiling,
		    .usage       = usage,
		    .sharingMode = vk::SharingMode::eExclusive
		};

		vk::raii::Image image = vk::raii::Image(logicalDevice, imageInfo);

		vk::MemoryRequirements memRequirements = image.getMemoryRequirements();
		vk::MemoryAllocateInfo allocInfo{
			.allocationSize  = memRequirements.size,
		    .memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, properties)
		};
		vk::raii::DeviceMemory imageMemory = vk::raii::DeviceMemory(logicalDevice, allocInfo);
		image.bindMemory(imageMemory, 0);

		return {std::move(image), std::move(imageMemory)};
	}

	void transitionImageLayout(
		vk::raii::CommandBuffer &commandBuffer,
	    vk::Image               image,
	    vk::ImageLayout         old_layout,
	    vk::ImageLayout         new_layout,
	    vk::AccessFlags2        src_access_mask,
	    vk::AccessFlags2        dst_access_mask,
	    vk::PipelineStageFlags2 src_stage_mask,
	    vk::PipelineStageFlags2 dst_stage_mask,
	    vk::ImageAspectFlags    image_aspect_flags,
		uint32_t				mipLevels) {
		vk::ImageMemoryBarrier2 barrier = {
		    .srcStageMask        = src_stage_mask,
		    .srcAccessMask       = src_access_mask,
		    .dstStageMask        = dst_stage_mask,
		    .dstAccessMask       = dst_access_mask,
		    .oldLayout           = old_layout,
		    .newLayout           = new_layout,
		    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		    .image               = image,
		    .subresourceRange    = {
		           .aspectMask     = image_aspect_flags,
		           .baseMipLevel   = 0,
		           .levelCount     = mipLevels,
		           .baseArrayLayer = 0,
		           .layerCount     = 1
			}
		};
		vk::DependencyInfo dependency_info = {
		    .dependencyFlags         = {},
		    .imageMemoryBarrierCount = 1,
		    .pImageMemoryBarriers    = &barrier
		};
		commandBuffer.pipelineBarrier2(dependency_info);
	}

	vk::raii::CommandBuffer beginSingleTimeCommands() {
		vk::CommandBufferAllocateInfo allocInfo{
			.commandPool = commandPool, 
			.level = vk::CommandBufferLevel::ePrimary, 
			.commandBufferCount = 1
		};
		vk::raii::CommandBuffer commandBuffer = std::move(vk::raii::CommandBuffers(logicalDevice, allocInfo).front());

		vk::CommandBufferBeginInfo beginInfo{.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit};
		commandBuffer.begin(beginInfo);
		return std::move(commandBuffer);
	}

	void endSingleTimeCommands(vk::raii::CommandBuffer &&commandBuffer) {
		commandBuffer.end();

		vk::SubmitInfo submitInfo{.commandBufferCount = 1, .pCommandBuffers = &*commandBuffer};
		graphicsQueue.submit(submitInfo, nullptr);
		graphicsQueue.waitIdle();
	}

	void loadModel() {
		// Use tinygltf to load the model instead of tinyobjloader
		tinygltf::Model    model;
		tinygltf::TinyGLTF loader;
		std::string        err;
		std::string        warn;

		bool ret = loader.LoadBinaryFromFile(&model, &err, &warn, MODEL_PATH);

		if (!warn.empty()) {
			std::cout << "glTF warning: " << warn << std::endl;
		}

		if (!err.empty()) {
			std::cout << "glTF error: " << err << std::endl;
		}

		if (!ret) {
			throw std::runtime_error("Failed to load glTF model");
		}

		vertices.clear();
		indices.clear();

		// Process all meshes in the model
		for (const auto &mesh : model.meshes) {
			for (const auto &primitive : mesh.primitives) {
				// Get indices
				const tinygltf::Accessor   &indexAccessor   = model.accessors[primitive.indices];
				const tinygltf::BufferView &indexBufferView = model.bufferViews[indexAccessor.bufferView];
				const tinygltf::Buffer     &indexBuffer     = model.buffers[indexBufferView.buffer];

				// Get vertex positions
				const tinygltf::Accessor   &posAccessor   = model.accessors[primitive.attributes.at("POSITION")];
				const tinygltf::BufferView &posBufferView = model.bufferViews[posAccessor.bufferView];
				const tinygltf::Buffer     &posBuffer     = model.buffers[posBufferView.buffer];

				// Get texture coordinates if available
				bool                        hasTexCoords       = primitive.attributes.find("TEXCOORD_0") != primitive.attributes.end();
				const tinygltf::Accessor   *texCoordAccessor   = nullptr;
				const tinygltf::BufferView *texCoordBufferView = nullptr;
				const tinygltf::Buffer     *texCoordBuffer     = nullptr;

				if (hasTexCoords) {
					texCoordAccessor   = &model.accessors[primitive.attributes.at("TEXCOORD_0")];
					texCoordBufferView = &model.bufferViews[texCoordAccessor->bufferView];
					texCoordBuffer     = &model.buffers[texCoordBufferView->buffer];
				}

				uint32_t baseVertex = static_cast<uint32_t>(vertices.size());

				for (size_t i = 0; i < posAccessor.count; i++) {
					Vertex vertex{};

					const float *pos = reinterpret_cast<const float *>(&posBuffer.data[posBufferView.byteOffset + posAccessor.byteOffset + i * 12]);
					// glTF uses a right-handed, Y-up coordinate system, while this scene is set up
					// Z-up (see the view/rotation setup in updateUniformBuffer). Negating the Y
					// coordinate here would mirror the model instead of reorienting it - Vulkan's
					// clip-space Y convention is already handled separately via proj[1][1] *= -1
					// below, so we keep the position as-is and let initialRotation do the Y-up to
					// Z-up conversion.
					vertex.pos = {pos[0], pos[1], pos[2]};

					if (hasTexCoords) {
						const float *texCoord = reinterpret_cast<const float *>(&texCoordBuffer->data[texCoordBufferView->byteOffset + texCoordAccessor->byteOffset + i * 8]);
						vertex.texCoord       = {texCoord[0], texCoord[1]};
					} else {
						vertex.texCoord = {0.0f, 0.0f};
					}

					vertex.color = {1.0f, 1.0f, 1.0f};

					vertices.push_back(vertex);
				}

				const unsigned char *indexData   = &indexBuffer.data[indexBufferView.byteOffset + indexAccessor.byteOffset];
				size_t               indexCount  = indexAccessor.count;
				size_t               indexStride = 0;

				// Determine index stride based on component type
				if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
					indexStride = sizeof(uint16_t);
				} else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT) {
					indexStride = sizeof(uint32_t);
				} else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
					indexStride = sizeof(uint8_t);
				} else {
					throw std::runtime_error("Unsupported index component type");
				}

				indices.reserve(indices.size() + indexCount);

				for (size_t i = 0; i < indexCount; i++) {
					uint32_t index = 0;

					if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
						index = *reinterpret_cast<const uint16_t *>(indexData + i * indexStride);
					} else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT) {
						index = *reinterpret_cast<const uint32_t *>(indexData + i * indexStride);
					} else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
						index = *reinterpret_cast<const uint8_t *>(indexData + i * indexStride);
					}

					indices.push_back(baseVertex + index);
				}
			}
		}
	}

	void createVertexBuffer() {
		vk::DeviceSize bufferSize = sizeof(vertices[0]) * vertices.size();

		auto [stagingBuffer, stagingBufferMemory] =
			createBuffer(bufferSize, vk::BufferUsageFlagBits::eTransferSrc, vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);

		void *dataStaging = stagingBufferMemory.mapMemory(0, bufferSize);
		memcpy(dataStaging, vertices.data(), bufferSize);
		stagingBufferMemory.unmapMemory();

		std::tie(vertexBuffer, vertexBufferMemory) =
			createBuffer(bufferSize, vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eTransferDst, vk::MemoryPropertyFlagBits::eDeviceLocal);

		copyBuffer(stagingBuffer, vertexBuffer, bufferSize);
	}

	void createIndexBuffer() {
		vk::DeviceSize bufferSize = sizeof(indices[0]) * indices.size();

		auto [stagingBuffer, stagingBufferMemory] =
		    createBuffer(bufferSize, vk::BufferUsageFlagBits::eTransferSrc, vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);

		void *data = stagingBufferMemory.mapMemory(0, bufferSize);
		memcpy(data, indices.data(), (size_t) bufferSize);
		stagingBufferMemory.unmapMemory();

		std::tie(indexBuffer, indexBufferMemory) =
		    createBuffer(bufferSize, vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eTransferDst, vk::MemoryPropertyFlagBits::eDeviceLocal);

		copyBuffer(stagingBuffer, indexBuffer, bufferSize);
	}

	void setupGameObjects() {
		// Object 1 - Center
		gameObjects[0].position = {0.0f, 0.0f, 0.0f};
		gameObjects[0].rotation = {0.0f, 0.0f, 0.0f};
		gameObjects[0].scale = {1.0f, 1.0f, 1.0f};

		// Object 2 - Left
		gameObjects[1].position = {-2.0f, 0.0f, -1.0f};
		gameObjects[1].rotation = {0.0f, glm::radians(45.0f), 0.0f};
		gameObjects[1].scale = {0.75f, 0.75f, 0.75f};

		// Object 3 - Right
		gameObjects[2].position = {2.0f, 0.0f, -1.0f};
		gameObjects[2].rotation = {0.0f, glm::radians(-45.0f), 0.0f};
		gameObjects[2].scale = {0.75f, 0.75f, 0.75f};
	}
	
	void createUniformBuffers() {
		for (auto& gameObject : gameObjects) {
			gameObject.uniformBuffers.clear();
			gameObject.uniformBuffersMemory.clear();
			gameObject.uniformBuffersMapped.clear();

			for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
				vk::DeviceSize bufferSize = sizeof(UniformBufferObject);
				auto [buffer, bufferMem] = createBuffer(bufferSize, vk::BufferUsageFlagBits::eUniformBuffer,
					vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
				gameObject.uniformBuffers.emplace_back(std::move(buffer));
				gameObject.uniformBuffersMemory.emplace_back(std::move(bufferMem));
				gameObject.uniformBuffersMapped.emplace_back(gameObject.uniformBuffersMemory[i].mapMemory(0, bufferSize));
			}
		}
	}

	void updateUniformBuffers() {
		static auto startTime     = std::chrono::high_resolution_clock::now();
		static auto lastFrameTime = startTime;
		auto        currentTime   = std::chrono::high_resolution_clock::now();
		float       time          = std::chrono::duration<float>(currentTime - startTime).count();
		float       deltaTime     = std::chrono::duration<float>(currentTime - lastFrameTime).count();
		lastFrameTime             = currentTime;

		// Camera and projection matrices (shared by all objects)
		glm::mat4 view = glm::lookAt(glm::vec3(2.0f, 2.0f, 6.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		glm::mat4 proj = glm::perspective(glm::radians(45.0f), static_cast<float>(swapChainExtent.width) / static_cast<float>(swapChainExtent.height), 0.1f, 20.0f);

		// Update uniform buffers for each object
		for (auto &gameObject : gameObjects) {
			// Apply continuous rotation to the object based on frame time
			const float rotationSpeed = 0.5f;                          // Rotation speed in radians per second
			gameObject.rotation.y += rotationSpeed * deltaTime;        // Slow rotation around Y axis scaled by frame time

			// Get the model matrix for this object
			glm::mat4 model = gameObject.getModelMatrix();

			// Create and update the UBO
			UniformBufferObject ubo{
			    .model = model,
			    .view  = view,
			    .proj  = proj};

			// Copy the UBO data to the mapped memory
			memcpy(gameObject.uniformBuffersMapped[frameIndex], &ubo, sizeof(ubo));
		}
	}

	void createDescriptorPool() {
		std::array poolSize {
			vk::DescriptorPoolSize(vk::DescriptorType::eUniformBuffer, MAX_OBJECTS * MAX_FRAMES_IN_FLIGHT),
			vk::DescriptorPoolSize(vk::DescriptorType::eCombinedImageSampler, MAX_OBJECTS * MAX_FRAMES_IN_FLIGHT)
		};
		vk::DescriptorPoolCreateInfo poolInfo{
			.flags = vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
			.maxSets = MAX_OBJECTS * MAX_FRAMES_IN_FLIGHT,
			.poolSizeCount = static_cast<uint32_t>(poolSize.size()),
			.pPoolSizes = poolSize.data()
		};
		descriptorPool = vk::raii::DescriptorPool(logicalDevice, poolInfo);
	}

	void createDescriptorSets() {
		for (auto& gameObject : gameObjects) {
			std::vector<vk::DescriptorSetLayout> layouts(MAX_FRAMES_IN_FLIGHT, *descriptorSetLayout);
			vk::DescriptorSetAllocateInfo allocInfo{
				.descriptorPool = *descriptorPool,
				.descriptorSetCount = static_cast<uint32_t>(layouts.size()),
				.pSetLayouts = layouts.data()
			};

			gameObject.descriptorSets.clear();
			gameObject.descriptorSets = logicalDevice.allocateDescriptorSets(allocInfo);

			for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
				vk::DescriptorBufferInfo bufferInfo{
					.buffer = *gameObject.uniformBuffers[i],
					.offset = 0,
					.range = sizeof(UniformBufferObject)
				};
				vk::DescriptorImageInfo imageInfo{
					.sampler = *textureSampler,
					.imageView = *textureImageView,
					.imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal
				};
				std::array descriptorWrites{
					vk::WriteDescriptorSet{
						.dstSet = *gameObject.descriptorSets[i],
						.dstBinding = 0,
						.dstArrayElement = 0,
						.descriptorCount = 1,
						.descriptorType = vk::DescriptorType::eUniformBuffer,
						.pBufferInfo = &bufferInfo
					},
					vk::WriteDescriptorSet{
						.dstSet = *gameObject.descriptorSets[i],
						.dstBinding = 1,
						.dstArrayElement = 0,
						.descriptorCount = 1,
						.descriptorType = vk::DescriptorType::eCombinedImageSampler,
						.pImageInfo = &imageInfo
					}
				};
				logicalDevice.updateDescriptorSets(descriptorWrites, {});
			}
		}
	}

	uint32_t findMemoryType(uint32_t typeFilter, vk::MemoryPropertyFlags properties) {
		vk::PhysicalDeviceMemoryProperties memProperties = physicalDevice.getMemoryProperties();
		for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
    		if ((typeFilter & (1 << i)) && (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
				return i;
			}
		}
		throw std::runtime_error("failed to find suitable memory type!");
	}	

	void createCommandBuffers() {
		vk::CommandBufferAllocateInfo allocInfo{
			.commandPool = commandPool, 
			.level = vk::CommandBufferLevel::ePrimary, 
			.commandBufferCount = MAX_FRAMES_IN_FLIGHT
		};
    	commandBuffers = vk::raii::CommandBuffers(logicalDevice, allocInfo);
	}

	void recordCommandBuffer(uint32_t imageIndex) {
		auto &commandBuffer = commandBuffers[frameIndex];
		commandBuffer.begin({});

		// Transition the attachments to the correct layouts for dynamic rendering

		// Before starting rendering, transition the swapchain image to COLOR_ATTACHMENT_OPTIMAL
		// 1) Multisampled color attachment image -> ColorAttachmentOptimal
		transitionImageLayout(
			commandBuffer, *colorImage,
		    vk::ImageLayout::eUndefined,
		    vk::ImageLayout::eColorAttachmentOptimal,
		    vk::AccessFlagBits2::eColorAttachmentWrite,
		    vk::AccessFlagBits2::eColorAttachmentWrite,
		    vk::PipelineStageFlagBits2::eColorAttachmentOutput,
		    vk::PipelineStageFlagBits2::eColorAttachmentOutput,
		    vk::ImageAspectFlagBits::eColor, 1
		);
		// 2) Depth attachment image -> DepthStencilAttachmentOptimal
		transitionImageLayout(
			commandBuffer, *depthImage,
		    vk::ImageLayout::eUndefined,
		    vk::ImageLayout::eDepthAttachmentOptimal,
		    vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
		    vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
		    vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests,
		    vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests,
		    vk::ImageAspectFlagBits::eDepth, 1
		);
		// 3) Resolve (swapchain) image -> ColorAttachmentOptimal
		transitionImageLayout(
			commandBuffer, swapChainImages[imageIndex],
		    vk::ImageLayout::eUndefined,
		    vk::ImageLayout::eColorAttachmentOptimal,
		    {},                                                        // srcAccessMask (no need to wait for previous operations)
		    vk::AccessFlagBits2::eColorAttachmentWrite,                // dstAccessMask
		    vk::PipelineStageFlagBits2::eColorAttachmentOutput,        // srcStage
		    vk::PipelineStageFlagBits2::eColorAttachmentOutput,        // dstStage
		    vk::ImageAspectFlagBits::eColor, 1
		);

		// Clear values for color and depth
		vk::ClearValue clearColor{};
		clearColor.color = vk::ClearColorValue(std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f});

		vk::ClearValue clearDepth{};
		clearDepth.depthStencil = vk::ClearDepthStencilValue{1.0f, 0};

		std::array<vk::ClearValue, 2> clearValues = {clearColor, clearDepth};

		// Use different rendering approach based on profile support
		if (appInfo.profileSupported) {
			// Use dynamic rendering with the KHR roadmap 2022 profile
			vk::RenderingAttachmentInfo colorAttachment{
			    .imageView          = *colorImageView,
			    .imageLayout        = vk::ImageLayout::eColorAttachmentOptimal,
			    .resolveMode        = vk::ResolveModeFlagBits::eAverage,
			    .resolveImageView   = *swapChainImageViews[imageIndex],
			    .resolveImageLayout = vk::ImageLayout::eColorAttachmentOptimal,
			    .loadOp             = vk::AttachmentLoadOp::eClear,
			    .storeOp            = vk::AttachmentStoreOp::eStore,
			    .clearValue         = clearColor};

			vk::RenderingAttachmentInfo depthAttachment{
			    .imageView   = *depthImageView,
			    .imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
			    .loadOp      = vk::AttachmentLoadOp::eClear,
			    .storeOp     = vk::AttachmentStoreOp::eDontCare,
			    .clearValue  = clearDepth};

			vk::RenderingInfo renderingInfo{
			    .renderArea           = {{0, 0}, swapChainExtent},
			    .layerCount           = 1,
			    .colorAttachmentCount = 1,
			    .pColorAttachments    = &colorAttachment,
			    .pDepthAttachment     = &depthAttachment};

			commandBuffer.beginRendering(renderingInfo);
		} else {
			// Use traditional render pass if not using the KHR roadmap 2022 profile
			vk::RenderPassBeginInfo renderPassInfo{
			    .renderPass      = *renderPass,
			    .framebuffer     = *swapChainFramebuffers[imageIndex],
			    .renderArea      = {{0, 0}, swapChainExtent},
			    .clearValueCount = static_cast<uint32_t>(clearValues.size()),
			    .pClearValues    = clearValues.data()};

			commandBuffer.beginRenderPass(renderPassInfo, vk::SubpassContents::eInline);
		}

		// Common rendering commands
		commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, *graphicsPipeline);
		// Negative height flips Y for Vulkan; see Uniform buffers.
		commandBuffer.setViewport(0, vk::Viewport(0.0f, static_cast<float>(swapChainExtent.height), static_cast<float>(swapChainExtent.width), -static_cast<float>(swapChainExtent.height), 0.0f, 1.0f));
		commandBuffer.setScissor(0, vk::Rect2D(vk::Offset2D(0, 0), swapChainExtent));
		commandBuffer.bindVertexBuffers(0, *vertexBuffer, {0});
		commandBuffer.bindIndexBuffer(*indexBuffer, 0, vk::IndexType::eUint32);
		for (const auto& gameObject : gameObjects) {
			commandBuffer.bindDescriptorSets(
				vk::PipelineBindPoint::eGraphics,
				*pipelineLayout,
				0,
				*gameObject.descriptorSets[frameIndex],
				nullptr
			);
			commandBuffer.drawIndexed(indices.size(), 1, 0, 0, 0);
		}

		if (appInfo.profileSupported) {
			commandBuffer.endRendering();

			// Transition swapchain image to present layout
			vk::ImageMemoryBarrier2 barrier{
			    .srcStageMask     = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
			    .srcAccessMask    = vk::AccessFlagBits2::eColorAttachmentWrite,
			    .dstStageMask     = vk::PipelineStageFlagBits2::eBottomOfPipe,
			    .dstAccessMask    = vk::AccessFlagBits2::eNone,
			    .oldLayout        = vk::ImageLayout::eColorAttachmentOptimal,
			    .newLayout        = vk::ImageLayout::ePresentSrcKHR,
			    .image            = swapChainImages[imageIndex],
			    .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}};
			vk::DependencyInfo dependencyInfo{
			    .imageMemoryBarrierCount = 1,
			    .pImageMemoryBarriers    = &barrier};
			commandBuffer.pipelineBarrier2(dependencyInfo);

		}
		else {
			commandBuffer.endRenderPass();
		}
		commandBuffer.end();
	}

	void createSyncObjects() {
		assert(presentCompleteSemaphores.empty() && renderFinishedSemaphores.empty() && inFlightFences.empty());

		if (appInfo.profileSupported) {
			// Create timeline semaphore
			std::cout << "Creating timeline semaphores\n";
			vk::SemaphoreTypeCreateInfo timelineCreateInfo{
			    .semaphoreType = vk::SemaphoreType::eTimeline,
			    .initialValue  = 0};

			vk::SemaphoreCreateInfo semaphoreInfo{
			    .pNext = &timelineCreateInfo};

			timelineSemaphore = vk::raii::Semaphore(logicalDevice, semaphoreInfo);
		}

		for (size_t i = 0; i < swapChainImages.size(); i++) {
			renderFinishedSemaphores.emplace_back(logicalDevice, vk::SemaphoreCreateInfo());
		}

		for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
			presentCompleteSemaphores.emplace_back(logicalDevice, vk::SemaphoreCreateInfo());
			inFlightFences.emplace_back(logicalDevice, vk::FenceCreateInfo{.flags = vk::FenceCreateFlagBits::eSignaled});
		}
	}

	void drawFrame() {
    	auto fenceResult = logicalDevice.waitForFences(*inFlightFences[frameIndex], vk::True, UINT64_MAX);
		if (fenceResult != vk::Result::eSuccess) {
			throw std::runtime_error("failed to wait for fence!");
		}

		auto [result, imageIndex] = swapChain.acquireNextImage(UINT64_MAX, *presentCompleteSemaphores[frameIndex], nullptr);

		if (result == vk::Result::eErrorOutOfDateKHR) {
			recreateSwapChain();
			return;
		}
		if (result != vk::Result::eSuccess && result != vk::Result::eSuboptimalKHR) {
			assert(result == vk::Result::eTimeout || result == vk::Result::eNotReady);
			throw std::runtime_error("failed to acquire swap chain image!");
		}

		logicalDevice.resetFences(*inFlightFences[frameIndex]);

		updateUniformBuffers();
		commandBuffers[frameIndex].reset();
		recordCommandBuffer(imageIndex);

		vk::PipelineStageFlags waitDestinationStageMask(vk::PipelineStageFlagBits::eColorAttachmentOutput);
		const vk::SubmitInfo   submitInfo{
			.waitSemaphoreCount   = 1,
            .pWaitSemaphores      = &*presentCompleteSemaphores[frameIndex],
            .pWaitDstStageMask    = &waitDestinationStageMask,
            .commandBufferCount   = 1,
            .pCommandBuffers      = &*commandBuffers[frameIndex],
            .signalSemaphoreCount = 1,
            .pSignalSemaphores    = &*renderFinishedSemaphores[imageIndex]
		};

		graphicsQueue.submit(submitInfo, *inFlightFences[frameIndex]);

		const vk::PresentInfoKHR presentInfoKHR{
			.waitSemaphoreCount = 1,
			.pWaitSemaphores    = &*renderFinishedSemaphores[imageIndex],
			.swapchainCount     = 1,
			.pSwapchains        = &*swapChain,
			.pImageIndices      = &imageIndex
		};

		result = graphicsQueue.presentKHR(presentInfoKHR);
		if ((result == vk::Result::eSuboptimalKHR) || (result == vk::Result::eErrorOutOfDateKHR) || framebufferResized) {
			framebufferResized = false;
			recreateSwapChain();
		} else {
			// There are no other success codes than eSuccess; on any error code, presentKHR already threw an exception.
			assert(result == vk::Result::eSuccess);
		}
    	frameIndex = (frameIndex + 1) % MAX_FRAMES_IN_FLIGHT;
	}

	static std::vector<char> readFile(const std::string &filename) {
		std::ifstream file(filename, std::ios::ate | std::ios::binary);
		if (!file.is_open()) {
			throw std::runtime_error("failed to open file!");
		}
		std::vector<char> buffer(file.tellg());
		file.seekg(0, std::ios::beg);
		file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
		file.close();
		return buffer;
	}

	[[nodiscard]] vk::raii::ShaderModule createShaderModule(const std::vector<char>& code) const {
		vk::ShaderModuleCreateInfo createInfo{ 
			.codeSize = code.size() * sizeof(char), 
			.pCode	  = reinterpret_cast<const uint32_t*>(code.data()) 
		};
		vk::raii::ShaderModule shaderModule{logicalDevice, createInfo};
		return shaderModule;
	}

	void cleanupSwapChain() {
    	swapChainImageViews.clear();
    	swapChain = nullptr;
	}

	void recreateSwapChain() {
	    int width = 0, height = 0;
		glfwGetFramebufferSize(window, &width, &height);
		while ((width == 0 || height == 0) && !glfwWindowShouldClose(window)) {
			glfwGetFramebufferSize(window, &width, &height);
			glfwWaitEvents();
		}
		if (glfwWindowShouldClose(window)) {
			return;
		}
		logicalDevice.waitIdle();

		cleanupSwapChain();
		createSwapChain();
		createImageViews();
		// Recreate traditional render pass and framebuffers if dynamic rendering is not supported
		if (!appInfo.profileSupported) {
			createRenderPass();
			createFramebuffers();
		}
		createColorResources();
	    createDepthResources();
	}

	void mainLoop() {
		while (!glfwWindowShouldClose(window)) {
			glfwPollEvents();
			drawFrame();
		}

		logicalDevice.waitIdle();
	}

	void cleanup() {
		for (auto& gameObject : gameObjects) {
			for (size_t i = 0; i < gameObject.uniformBuffersMemory.size(); i++) {
				if (gameObject.uniformBuffersMapped[i] != nullptr) {
					gameObject.uniformBuffersMemory[i].unmapMemory();
				}
			}

			gameObject.uniformBuffers.clear();
			gameObject.uniformBuffersMemory.clear();
			gameObject.uniformBuffersMapped.clear();
			gameObject.descriptorSets.clear();
		}

		glfwDestroyWindow(window);
		glfwTerminate();
	}
};

int main() {
	try {
		Engine app;
		app.run();
	}
	catch (const std::exception &e) {
		std::cerr << e.what() << std::endl;
		return EXIT_FAILURE;
	}

	return EXIT_SUCCESS;
}