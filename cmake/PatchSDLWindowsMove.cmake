# Apply before building/installing SDL 3.2.10 on Windows:
# cmake -DSDL_SOURCE_DIR=<SDL-release-3.2.10> -P cmake/PatchSDLWindowsMove.cmake
# No effect on Linux sources. Stock SDL remains supported (without this gain).
if(NOT DEFINED SDL_SOURCE_DIR)
  message(FATAL_ERROR "Set SDL_SOURCE_DIR to the SDL 3.2.10 source directory")
endif()
set(path "${SDL_SOURCE_DIR}/src/video/windows/SDL_windowsevents.c")
file(READ "${path}" source)
if(source MATCHES "TTPLAYER_RETAIN_MOVE_PATCH")
  message(STATUS "SDL Windows retained-move patch already applied")
  return()
endif()
set(old_start "        const SDL_DisplayID original_displayID = data->last_displayID;")
set(new_start "${old_start}
        /* TTPLAYER_RETAIN_MOVE_PATCH: explicit per-window, per-move opt-in. */
        const int original_w = data->window->w;
        const int original_h = data->window->h;
        const bool originally_visible_normal = !(data->window->flags &
            (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED));")
set(old_paint "        // Forces a WM_PAINT event\n        InvalidateRect(hwnd, NULL, FALSE);")
set(new_paint "        /* A DWM-composited pure translation retains the displayed image.
         * Skip only SDL's synthetic invalidation, never validate an existing
         * update region: real WM_PAINT damage must still reach the app.
         * Geometry, display, cursor and child notifications above stay intact.
         */
        const UINT move_flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
        const bool retained_move = originally_visible_normal && !zoomed &&
            (windowpos->flags & move_flags) == move_flags &&
            !(windowpos->flags & (SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_HIDEWINDOW)) &&
            original_w == data->window->w && original_h == data->window->h &&
            original_displayID == data->last_displayID &&
            SDL_GetBooleanProperty(SDL_GetWindowProperties(data->window),
                \"ttplayer.windows.retain_during_move\", false);
        SDL_SetBooleanProperty(SDL_GetWindowProperties(data->window),
            \"ttplayer.windows.retained_move_supported\", true);
        if (!retained_move) {
            InvalidateRect(hwnd, NULL, FALSE);
        }")
foreach(fragment IN ITEMS old_start old_paint)
  string(FIND "${source}" "${${fragment}}" found)
  if(found EQUAL -1)
    message(FATAL_ERROR "SDL source differs from 3.2.10; review the Windows move patch before updating")
  endif()
endforeach()
string(REPLACE "${old_start}" "${new_start}" source "${source}")
string(REPLACE "${old_paint}" "${new_paint}" source "${source}")
file(WRITE "${path}" "${source}")
message(STATUS "Applied SDL Windows retained-move patch")
