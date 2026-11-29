// Private fixed-frame fixture only. Process sent native notifications at frame
// boundaries without dispatching queued input/timers or advancing simulation.
// See Microsoft PeekMessage PM_QS_SENDMESSAGE/nonqueued-message contract.
inline void serviceFrameDiagnosticWindow() {
    MSG pending{};
    PeekMessageW(&pending,nullptr,0,0,PM_NOREMOVE | PM_QS_SENDMESSAGE);
}

inline bool mapMainFrameClientVisible(HWND window, bool prepare=false, bool explain=false) {
    if (prepare) {
        serviceFrameDiagnosticWindow();
        if (!SetWindowPos(window,HWND_TOPMOST,0,0,0,0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
            if(explain)std::cerr<<"Native frame topmost placement error="<<GetLastError()<<'\n';
            return false;
        }
    }
    if (!IsWindowVisible(window) || IsIconic(window)) return false;
    RECT client{};
    if (!GetClientRect(window,&client) || IsRectEmpty(&client)) return false;
    for (const int fraction : {25,50,75}) {
        POINT sample{client.left+(client.right-client.left)*fraction/100,
            client.top+(client.bottom-client.top)/2};
        if (!ClientToScreen(window,&sample)) return false;
        DWORD owner=0;
        const auto hit=WindowFromPoint(sample);
        GetWindowThreadProcessId(hit,&owner);
        if (owner!=GetCurrentProcessId()) {
            if(explain){
                std::array<wchar_t,128> className{};
                if(hit)GetClassNameW(hit,className.data(),static_cast<int>(className.size()));
                std::cerr<<"Native frame client point x="<<sample.x<<" y="<<sample.y
                    <<" expectedPid="<<GetCurrentProcessId()<<" actualPid="<<owner<<'\n';
                std::wcerr<<L"Native frame hit class="<<className.data()<<L'\n';
            }
            return false;
        }
    }
    return true;
}
