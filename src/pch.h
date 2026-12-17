#pragma once

// Windows
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <GL/gl.h>

// Resolve this DLL's own module handle by address. The DLL may be built as
// draxo.dll, draxo_fabric.dll or draxo_forge.dll; looking up the name
// "draxo.dll" only would resolve the wrong directory for flavor builds.
inline HMODULE draxoModuleHandle() {
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&draxoModuleHandle), &self) && self)
        return self;
    self = GetModuleHandleW(L"draxo.dll");
    if (!self) self = GetModuleHandleW(L"null.dll");
    return self;
}

// STL
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include <functional>
#include <mutex>
#include <atomic>
#include <cstdio>
#include <cmath>

// JNI
#include <jni.h>

// MinHook
#include <MinHook.h>

// ImGui
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_win32.h>

// Log: Alle printf-Ausgaben landen zusaetzlich im Debug-Ringpuffer
#include "core/log.h"
#define printf Log::write
