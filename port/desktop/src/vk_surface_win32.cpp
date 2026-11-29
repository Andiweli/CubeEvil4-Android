// The Vulkan surface of the desktop shell's window on Windows (vk_api.h CreateDesktopSurface): VK_KHR_win32_surface
// from the window's HWND (SDL3 hands it out). Kept in a file of its own, so that <windows.h> stays out of the renderer.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#endif

#include "vk_api.h"

namespace re4vk {

const char *DesktopSurfaceExtension() {
#ifdef _WIN32
  return VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
#else
  return "VK_KHR_xlib_surface";
#endif
}

bool CreateDesktopSurface(VkInstance instance, void *window, VkSurfaceKHR *surface, std::string *error) {
#ifdef _WIN32
  auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(InstanceProc(instance, "vkCreateWin32SurfaceKHR"));
  if (!create) {
    *error = "no vkCreateWin32SurfaceKHR";
    return false;
  }
  VkWin32SurfaceCreateInfoKHR ci = Make<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
  ci.hinstance = GetModuleHandleW(nullptr);
  ci.hwnd = static_cast<HWND>(window);
  const VkResult r = create(instance, &ci, nullptr, surface);
  if (r != VK_SUCCESS) {
    *error = std::string("vkCreateWin32SurfaceKHR: ") + ResultName(r);
    return false;
  }
  return true;
#else
  (void)instance;
  (void)window;
  (void)surface;
  *error = "no desktop surface on this system yet";
  return false;
#endif
}

} // namespace re4vk
