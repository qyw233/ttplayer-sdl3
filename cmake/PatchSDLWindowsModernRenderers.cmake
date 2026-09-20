# Application-scoped Windows additions for SDL 3.2.10. Linux paths are unchanged.
if(NOT DEFINED SDL_SOURCE_DIR)
  message(FATAL_ERROR "Set SDL_SOURCE_DIR")
endif()
function(replace_checked variable before after)
  string(FIND "${${variable}}" "${before}" found)
  if(found EQUAL -1)
    message(FATAL_ERROR "SDL 3.2.10 patch context missing: ${before}")
  endif()
  string(REPLACE "${before}" "${after}" changed "${${variable}}")
  set(${variable} "${changed}" PARENT_SCOPE)
endfunction()

set(path "${SDL_SOURCE_DIR}/src/render/direct3d12/SDL_render_d3d12.c")
file(READ "${path}" source)
if(NOT source MATCHES "TTPLAYER_D3D12_COMPOSITION_PATCH")
  replace_checked(source "static void D3D12_ReleaseAll(SDL_Renderer *renderer)"
    "/* TTPLAYER_D3D12_COMPOSITION_PATCH: composition lifetime stays in the application. */
typedef bool (SDLCALL *TTPlayerCompositionAttach)(void *, void *);
typedef void (SDLCALL *TTPlayerCompositionDetach)(void *);

static void D3D12_ReleaseAll(SDL_Renderer *renderer)")
  replace_checked(source "    // Release all textures\n"
    "#if defined(SDL_PLATFORM_WINDOWS)
    TTPlayerCompositionDetach detach = (TTPlayerCompositionDetach)SDL_GetPointerProperty(
        SDL_GetWindowProperties(renderer->window), \"ttplayer.windows.composition_detach\", NULL);
    if (detach) detach(SDL_GetPointerProperty(SDL_GetWindowProperties(renderer->window),
        \"ttplayer.windows.composition_state\", NULL));
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_D3D12_SWAPCHAIN_POINTER, NULL);
#endif

    // Release all textures\n")
  replace_checked(source "    if (SDL_GetWindowFlags(window) & SDL_WINDOW_TRANSPARENT) {"
    "    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_TRANSPARENT) &&
        !SDL_GetPointerProperty(SDL_GetWindowProperties(window),
            \"ttplayer.windows.composition_attach\", NULL)) {")
  set(old [=[    result = IDXGIFactory2_CreateSwapChainForHwnd(data->dxgiFactory,
                      (IUnknown *)data->commandQueue,
                      hwnd,
                      &swapChainDesc,
                      NULL,
                      NULL, // Allow on all displays.
                      &swapChain);]=])
  set(new [=[    if (SDL_GetWindowFlags(renderer->window) & SDL_WINDOW_TRANSPARENT) {
        swapChainDesc.Scaling = DXGI_SCALING_STRETCH;
        swapChainDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        swapChainDesc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        result = IDXGIFactory2_CreateSwapChainForComposition(data->dxgiFactory,
            (IUnknown *)data->commandQueue, &swapChainDesc, NULL, &swapChain);
        if (SUCCEEDED(result)) {
            TTPlayerCompositionAttach attach = (TTPlayerCompositionAttach)SDL_GetPointerProperty(
                SDL_GetWindowProperties(renderer->window), "ttplayer.windows.composition_attach", NULL);
            void *state = SDL_GetPointerProperty(SDL_GetWindowProperties(renderer->window),
                "ttplayer.windows.composition_state", NULL);
            if (!attach || !attach(state, swapChain)) result = E_FAIL;
        }
    } else {
]=])
  string(APPEND new "${old}\n    }")
  replace_checked(source "${old}" "${new}")
  # Composition is controlled by DWM; tearing is only legal on the HWND chain.
  replace_checked(source "data->presentFlags = DXGI_PRESENT_ALLOW_TEARING;"
    "data->presentFlags = (SDL_GetWindowFlags(renderer->window) & SDL_WINDOW_TRANSPARENT) ? 0 : DXGI_PRESENT_ALLOW_TEARING;")
  # At initialization renderer->window is assigned a few lines later.
  replace_checked(source "    data->syncInterval = 0;\n    data->presentFlags = (SDL_GetWindowFlags(renderer->window)"
    "    data->syncInterval = 0;\n    data->presentFlags = (SDL_GetWindowFlags(window)")
  foreach(stage D3D12_CreateDeviceResources D3D12_CreateWindowSizeDependentResources)
    replace_checked(source "    if (FAILED(${stage}(renderer))) {\n        return false;\n    }"
      "    if (FAILED(${stage}(renderer))) {
        SDL_SetStringProperty(SDL_GetWindowProperties(window), \"ttplayer.windows.d3d12_error\", SDL_GetError());
        return false;
    }")
  endforeach()
  file(WRITE "${path}" "${source}")
endif()

set(path "${SDL_SOURCE_DIR}/src/render/vulkan/SDL_render_vulkan.c")
file(READ "${path}" source)
if(NOT source MATCHES "TTPLAYER_VULKAN_WINDOWS_PATCH")
  set(old "    // clean up previous swapchain resources")
  set(new [=[#ifdef SDL_PLATFORM_WINDOWS
    /* TTPLAYER_VULKAN_WINDOWS_PATCH: honor the advertised alpha modes. Never
       turn a transparent skin into an opaque rectangle to make creation pass. */
    const bool ttplayer_low_latency = SDL_GetBooleanProperty(SDL_GetWindowProperties(renderer->window),
        "ttplayer.windows.vulkan_low_latency", false);
    VkCompositeAlphaFlagBitsKHR ttplayer_alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (ttplayer_low_latency && (renderer->window->flags & SDL_WINDOW_TRANSPARENT)) {
        const VkCompositeAlphaFlagsKHR supported = rendererData->surfaceCapabilities.supportedCompositeAlpha;
        if (supported & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) {
            ttplayer_alpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
        } else if (supported & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) {
            ttplayer_alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        } else {
            SDL_SetStringProperty(SDL_GetWindowProperties(renderer->window),
                "ttplayer.windows.vulkan_error", "driver exposes no premultiplied/inherited window alpha");
            SDL_SetError("Vulkan driver cannot preserve this transparent window (alpha mask 0x%x)", supported);
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }
    }
#endif

    // clean up previous swapchain resources]=])
  replace_checked(source "${old}" "${new}")
  set(old "    rendererData->swapchainDesiredImageCount = rendererData->surfaceCapabilities.minImageCount + SDL_VULKAN_FRAME_QUEUE_DEPTH;")
  replace_checked(source "${old}" "#ifdef SDL_PLATFORM_WINDOWS
    rendererData->swapchainDesiredImageCount = rendererData->surfaceCapabilities.minImageCount +
        (ttplayer_low_latency ? 1 : SDL_VULKAN_FRAME_QUEUE_DEPTH);
#else
${old}
#endif")
  set(old "            SDL_free(presentModes);\n        }\n    }\n\n    VkSwapchainCreateInfoKHR")
  replace_checked(source "${old}" "#ifdef SDL_PLATFORM_WINDOWS
            // Favor the newest complete frame without tearing, if advertised.
            if (ttplayer_low_latency && rendererData->vsync == 0) {
                for (uint32_t i = 0; i < presentModeCount; ++i) {
                    if (presentModes[i] == VK_PRESENT_MODE_MAILBOX_KHR) {
                        presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
                        break;
                    }
                }
            }
#endif
${old}")
  set(old "    swapchainCreateInfo.compositeAlpha = (renderer->window->flags & SDL_WINDOW_TRANSPARENT) ? (VkCompositeAlphaFlagBitsKHR)0 : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;")
  replace_checked(source "${old}" "#ifdef SDL_PLATFORM_WINDOWS
    if (ttplayer_low_latency) swapchainCreateInfo.compositeAlpha = ttplayer_alpha;
    else
#endif
${old}")
  file(WRITE "${path}" "${source}")
endif()
message(STATUS "SDL Windows DX12 composition and Vulkan capability/latency patches ready")
