#include "InputMulti.h"

#include "Hell/Logging.h"
#include "Hell/Backend/Integration/GLFW.h"
#include "Hell/Input/keycodes.h"

#include <cstring>
#include <iostream>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#ifdef _MSC_VER
#undef GetObject
#endif
#else
#include <GLFW/glfw3.h>
#include <cmath>
#endif

namespace Hell::InputMulti {
    MouseState g_mouseStates[4];
    KeyboardState g_keyboardStates[4];

#ifndef _WIN32
    // Without Raw Input there is one mouse and one keyboard, read through GLFW.
    // Key states are indexed by Windows virtual key codes, same as the Raw Input path.
    int g_previousCursorMode = 0;
    double g_previousCursorX = 0.0;
    double g_previousCursorY = 0.0;
    double g_cursorRemainderX = 0.0;
    double g_cursorRemainderY = 0.0;
    bool g_ignoreNextMouseDelta = true;

    int GLFWKeyToVirtualKey(int key) {
        if ((key >= GLFW_KEY_0 && key <= GLFW_KEY_9) || (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)) return key;
        if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F24) return 112 + key - GLFW_KEY_F1;
        if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9) return 96 + key - GLFW_KEY_KP_0;

        switch (key) {
            case GLFW_KEY_BACKSPACE:     return 8;
            case GLFW_KEY_TAB:           return 9;
            case GLFW_KEY_ENTER:
            case GLFW_KEY_KP_ENTER:      return 13;
            case GLFW_KEY_LEFT_SHIFT:
            case GLFW_KEY_RIGHT_SHIFT:   return 16;
            case GLFW_KEY_LEFT_CONTROL:
            case GLFW_KEY_RIGHT_CONTROL: return 17;
            case GLFW_KEY_LEFT_ALT:
            case GLFW_KEY_RIGHT_ALT:     return 18;
            case GLFW_KEY_PAUSE:         return 19;
            case GLFW_KEY_CAPS_LOCK:     return 20;
            case GLFW_KEY_ESCAPE:        return 27;
            case GLFW_KEY_SPACE:         return 32;
            case GLFW_KEY_PAGE_UP:       return 33;
            case GLFW_KEY_PAGE_DOWN:     return 34;
            case GLFW_KEY_END:           return 35;
            case GLFW_KEY_HOME:          return 36;
            case GLFW_KEY_LEFT:          return 37;
            case GLFW_KEY_UP:            return 38;
            case GLFW_KEY_RIGHT:         return 39;
            case GLFW_KEY_DOWN:          return 40;
            case GLFW_KEY_PRINT_SCREEN:  return 44;
            case GLFW_KEY_INSERT:        return 45;
            case GLFW_KEY_DELETE:        return 46;
            case GLFW_KEY_KP_MULTIPLY:   return 106;
            case GLFW_KEY_KP_ADD:        return 107;
            case GLFW_KEY_KP_SUBTRACT:   return 109;
            case GLFW_KEY_KP_DECIMAL:    return 110;
            case GLFW_KEY_KP_DIVIDE:     return 111;
            case GLFW_KEY_NUM_LOCK:      return 144;
            case GLFW_KEY_SCROLL_LOCK:   return 145;
            case GLFW_KEY_SEMICOLON:     return 186;
            case GLFW_KEY_EQUAL:         return 187;
            case GLFW_KEY_COMMA:         return 188;
            case GLFW_KEY_MINUS:         return 189;
            case GLFW_KEY_PERIOD:        return 190;
            case GLFW_KEY_SLASH:         return 191;
            case GLFW_KEY_GRAVE_ACCENT:  return 192;
            case GLFW_KEY_LEFT_BRACKET:  return 219;
            case GLFW_KEY_BACKSLASH:     return 220;
            case GLFW_KEY_RIGHT_BRACKET: return 221;
            case GLFW_KEY_APOSTROPHE:    return 222;
            default:                     return -1;
        }
    }

    GLFWwindow* GetGLFWWindow() {
        return static_cast<GLFWwindow*>(Hell::BackEnd::GLFW::GetWindowPointer());
    }

    void Init() {
        Logging::Init() << "Mouse/keyboard support (single device, GLFW)";
    }

    void IgnoreNextMouseDelta() {
        g_ignoreNextMouseDelta = true;
    }

    void PollDevices() {
        GLFWwindow* window = GetGLFWWindow();
        if (!window || !Hell::BackEnd::GLFW::WindowHasFocus()) {
            g_ignoreNextMouseDelta = true;
            return;
        }

        KeyboardState& keyboard = g_keyboardStates[0];
        bool down[256] = {};
        for (int key = GLFW_KEY_SPACE; key <= GLFW_KEY_LAST; key++) {
            const int virtualKey = GLFWKeyToVirtualKey(key);
            if (virtualKey >= 0 && glfwGetKey(window, key) == GLFW_PRESS) down[virtualKey] = true;
        }
        for (int i = 0; i < 256; i++) keyboard.keyDown[i] = down[i];

        MouseState& mouse = g_mouseStates[0];
        mouse.leftMouseDown = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        mouse.rightMouseDown = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;

        double x = 0.0, y = 0.0;
        glfwGetCursorPos(window, &x, &y);
        const int cursorMode = glfwGetInputMode(window, GLFW_CURSOR);
        if (cursorMode != g_previousCursorMode) g_ignoreNextMouseDelta = true; // GLFW moves the cursor when the mode changes

        if (!g_ignoreNextMouseDelta) {
            g_cursorRemainderX += x - g_previousCursorX;
            g_cursorRemainderY += y - g_previousCursorY;
            const double wholeX = std::trunc(g_cursorRemainderX);
            const double wholeY = std::trunc(g_cursorRemainderY);
            g_cursorRemainderX -= wholeX;
            g_cursorRemainderY -= wholeY;
            mouse.xoffset -= static_cast<int>(wholeX);
            mouse.yoffset += static_cast<int>(wholeY);
        }

        g_ignoreNextMouseDelta = false;
        g_previousCursorMode = cursorMode;
        g_previousCursorX = x;
        g_previousCursorY = y;
    }
#else
    std::vector<HANDLE> g_mouseHandles;
    std::vector<HANDLE> g_keyboardHandles;
    const USHORT HID_USAGE_GENERIC_MOUSE = 0x02;
    const USHORT HID_USAGE_GENERIC_KEYBOARD = 0x06;

    int GetHandleIndex(std::vector<HANDLE>* handleVector, HANDLE handle) {
        for (int i = 0; i < handleVector->size(); i++) {
            if ((*handleVector)[i] == handle) {
                return i;
            }
        }
        handleVector->push_back(handle);
        return (int)handleVector->size() - 1;
    }

    LRESULT CALLBACK targetWindowProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
        if (uMsg == WM_INPUT) {
            UINT dataSize = 0;
            // First call to get data size
            GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, NULL, &dataSize, sizeof(RAWINPUTHEADER));

            if (dataSize > 0)
            {
                RAWINPUT raw = RAWINPUT();
                // Second call to get the actual data
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &dataSize, sizeof(RAWINPUTHEADER)) == dataSize)
                {
                    // Mice
                    if (raw.header.dwType == RIM_TYPEMOUSE)
                    {
                        int mouseID = GetHandleIndex(&g_mouseHandles, raw.header.hDevice);
                        if (mouseID >= 4) return 0;

                        switch (raw.data.mouse.ulButtons) {
                        case RI_MOUSE_LEFT_BUTTON_DOWN: g_mouseStates[mouseID].leftMouseDown = true;	break;
                        case RI_MOUSE_LEFT_BUTTON_UP: g_mouseStates[mouseID].leftMouseDown = false; break;
                        case RI_MOUSE_RIGHT_BUTTON_DOWN: g_mouseStates[mouseID].rightMouseDown = true; break;
                        case RI_MOUSE_RIGHT_BUTTON_UP: g_mouseStates[mouseID].rightMouseDown = false; break;
                        }

                        // Wheel change values are device-dependent. Check RAWMOUSE docs for details.
                        if (raw.data.mouse.usButtonData != 0) {
                            //	cout << "MOUSE " << mouseID << ": WHEEL CHANGE " << raw.data.mouse.usButtonData << endl;
                        }

                        g_mouseStates[mouseID].xoffset -= raw.data.mouse.lLastX;
                        g_mouseStates[mouseID].yoffset += raw.data.mouse.lLastY;
                    }
                    // Keyboard
                    else if (raw.header.dwType == RIM_TYPEKEYBOARD)
                    {
                        int keyboardID = GetHandleIndex(&g_keyboardHandles, raw.header.hDevice);
                        auto keycode = raw.data.keyboard.VKey;
                        if (keyboardID >= 4) return 0;

                        //std::cout << keycode << "\n";

                        switch (raw.data.keyboard.Flags) {
                        case RI_KEY_MAKE: g_keyboardStates[keyboardID].keyDown[keycode] = true; break;
                        case RI_KEY_BREAK: g_keyboardStates[keyboardID].keyDown[keycode] = false; break;
                        }
                    }
                }
            }
            return 0;
        }

        return DefWindowProc(hWnd, uMsg, wParam, lParam);
    }

    bool RegisterDeviceOfType(USHORT type, HWND eventWindow) {
        RAWINPUTDEVICE rid = {};
        rid.usUsagePage = 0x01;
        rid.usUsage = type;
        rid.dwFlags = 0;
        rid.hwndTarget = eventWindow;
        return RegisterRawInputDevices(&rid, 1, sizeof(rid));
    }

    void Init() {
        HINSTANCE hInstance = GetModuleHandle(NULL);
        WNDCLASS windowClass = {};
        windowClass.lpfnWndProc = targetWindowProc;
        windowClass.hInstance = hInstance;
        windowClass.lpszClassName = TEXT("InputWindow");

        if (!RegisterClass(&windowClass)) {
            Logging::Fatal() << "Failed to register InputMulti window class";
            return;
        }

        HWND eventWindow = CreateWindowEx(0, windowClass.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hInstance, NULL);
        if (!eventWindow) {
            Logging::Fatal() << "Failed to register InputMulti window class";
            return;
        }
        else {
            Logging::Init() << "Multi mouse/keyboard support";
        }

        RegisterDeviceOfType(HID_USAGE_GENERIC_MOUSE, eventWindow);
        RegisterDeviceOfType(HID_USAGE_GENERIC_KEYBOARD, eventWindow);
    }
#endif

    void ResetState() {
        std::memset(g_keyboardStates, 0, sizeof(g_keyboardStates));
        std::memset(g_mouseStates, 0, sizeof(g_mouseStates));
    }

    void Update() {
        const float deltaTime = 1.0f / 60.0f;

#ifdef _WIN32
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
#else
        PollDevices();
#endif

        for (MouseState& state : g_mouseStates) {
            // Left mouse down/pressed
            if (state.leftMouseDown && !state.leftMouseDownLastFrame) {
                state.leftMousePressed = true;
            }
            else {
                state.leftMousePressed = false;
            }
            state.leftMouseDownLastFrame = state.leftMouseDown;

            // Right mouse down/pressed
            if (state.rightMouseDown && !state.rightMouseDownLastFrame) {
                state.rightMousePressed = true;
            }
            else {
                state.rightMousePressed = false;
            }
            state.rightMouseDownLastFrame = state.rightMouseDown;
        }

        const float initialDelay = 0.36f;
        const float repeatInterval = 0.08f;

        // Key press/down/repeat
        for (KeyboardState& state : g_keyboardStates) {
            for (int i = 0; i < 350; ++i) {
                state.consumed[i] = false;

                if (state.keyDown[i]) {
                    if (!state.keyDownLastFrame[i]) {
                        state.keyPressed[i] = true;
                        state.keyDownTime[i] = 0.0f;
                        state.keyRepeatTime[i] = 0.0f;
                        state.nextRepeatAt[i] = initialDelay;
                    }
                    else {
                        state.keyPressed[i] = false;
                        state.keyDownTime[i] += deltaTime;
                    }

                    // Fire when reached ored pass the scheduled time
                    bool repeatPulse = false;
                    while (state.keyDownTime[i] >= state.nextRepeatAt[i]) {
                        repeatPulse = true;
                        state.nextRepeatAt[i] += repeatInterval; // Catch up if a long frame
                    }

                    state.keyRepeat[i] = state.keyPressed[i] || repeatPulse;
                }
                else {
                    state.keyPressed[i] = false;
                    state.keyRepeat[i] = false;
                    state.keyDownTime[i] = 0.f;
                    state.keyRepeatTime[i] = 0.f;
                }

                state.keyDownLastFrame[i] = state.keyDown[i];
            }
        }

        // Out of window focus? then remove any detected input
#ifdef _WIN32
        HWND activeWindow = GetActiveWindow();
        HWND myWindow = (HWND)Hell::BackEnd::GLFW::GetWin32Window();
        const bool outOfFocus = (void*)myWindow != (void*)activeWindow;
#else
        const bool outOfFocus = !Hell::BackEnd::GLFW::WindowHasFocus();
#endif
        if (outOfFocus) {
            for (KeyboardState& state : g_keyboardStates) {
                for (int i = 0; i < 350; i++) {
                    state.keyPressed[i] = false;
                    state.keyDownLastFrame[i] = false;
                }
            }
            for (MouseState& state : g_mouseStates) {
                state.leftMousePressed = false;
                state.leftMouseDownLastFrame = false;
                state.rightMousePressed = false;
                state.rightMouseDownLastFrame = false;
            }
        }
    }

    void ClearKeyStates() {
        for (KeyboardState& state : g_keyboardStates) {
            for (int i = 0; i < 350; ++i) {
                state.keyPressed[i] = false;
                state.keyDown[i] = false;
                state.keyDownLastFrame[i] = false;
                state.keyDownTime[i] = 0.0f;
                state.keyRepeatTime[i] = 0.0f;
                state.nextRepeatAt[i] = 0.0f;
            }
        }
    }

    void ResetMouseOffsets() {
        for (MouseState& state : g_mouseStates) {
            state.xoffset = 0;
            state.yoffset = 0;
        }
    }

    int GetMouseYOffset(int index) {
        if (index < 0 || index >= 4)
            return 0;
        else
            return g_mouseStates[index].yoffset;
    }

    bool LeftMouseDown(int index) {
        if (index < 0 || index >= 4)
            return false;
        else
            return g_mouseStates[index].leftMouseDown;
    }

    bool RightMouseDown(int index) {
        if (index < 0 || index >= 4)
            return false;
        else
            return g_mouseStates[index].rightMouseDown;
    }

    bool LeftMousePressed(int index) {
        if (index < 0 || index >= 4)
            return false;
        else
            return g_mouseStates[index].leftMousePressed;
    }

    bool RightMousePressed(int index) {
        if (index < 0 || index >= 4)
            return false;
        else
            return g_mouseStates[index].rightMousePressed;
    }

    int GetMouseXOffset(int index) {
        if (index < 0 || index >= 4)
            return 0;
        else
            return g_mouseStates[index].xoffset;
    }

    bool KeyDown(int keyboardIndex, int mouseIndex, unsigned int keyCode) {
        // Mouse
        if (keyCode == HELL_MOUSE_LEFT && mouseIndex >= 0 && mouseIndex < 4 && !g_mouseStates[mouseIndex].leftMouseConsumed)
            return g_mouseStates[mouseIndex].leftMouseDown;
        else if (keyCode == HELL_MOUSE_RIGHT && mouseIndex >= 0 && mouseIndex < 4 && !g_mouseStates[mouseIndex].rightMouseConsumed)
            return g_mouseStates[mouseIndex].rightMouseDown;

        // Keyboard
        if (keyboardIndex >= 0 && keyboardIndex < 4 && keyCode >= 0 && keyCode < 350) {
            return g_keyboardStates[keyboardIndex].keyDown[keyCode] && !g_keyboardStates[keyboardIndex].consumed[keyCode];
        }

        return false;
    }

    void ConsumeKey(int keyboardIndex, int mouseIndex, unsigned int keyCode) {
        // Mouse
        if (keyCode == HELL_MOUSE_LEFT && mouseIndex >= 0 && mouseIndex < 4) {
            g_mouseStates[mouseIndex].leftMouseConsumed = true;
            return;
        }
        else if (keyCode == HELL_MOUSE_RIGHT && mouseIndex >= 0 && mouseIndex < 4) {
            g_mouseStates[mouseIndex].rightMouseConsumed = true;
            return;
        }

        // Keyboard
        if (keyboardIndex >= 0 && keyboardIndex < 4 && keyCode >= 0 && keyCode < 350) {
            g_keyboardStates[keyboardIndex].consumed[keyCode] = true;
            return;
        }
    }

    bool KeyPressed(int keyboardIndex, int mouseIndex, unsigned int keyCode, bool allowKeyRepeat) {
        // Mouse
        if (keyCode == HELL_MOUSE_LEFT && mouseIndex >= 0 && mouseIndex < 4)
            return g_mouseStates[mouseIndex].leftMousePressed && !g_mouseStates[mouseIndex].leftMouseConsumed;
        if (keyCode == HELL_MOUSE_RIGHT && mouseIndex >= 0 && mouseIndex < 4)
            return g_mouseStates[mouseIndex].rightMousePressed && !g_mouseStates[mouseIndex].rightMouseConsumed;

        // Keyboard
        if (keyboardIndex >= 0 && keyboardIndex < 4 && keyCode >= 0 && keyCode < 350) {
            const KeyboardState& state = g_keyboardStates[keyboardIndex];
            if (state.consumed[keyCode]) {
                return false;
            }
            return allowKeyRepeat ? state.keyRepeat[keyCode] : state.keyPressed[keyCode];
        }

        return false;
    }
}
