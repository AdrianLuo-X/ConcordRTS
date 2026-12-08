// Non-Windows build of the private D3D11 presenter seam: Direct3D 11 does not
// exist there, so create() always declines and the runtime keeps its software
// (GDI-compatible) frame presenter, exactly like a Windows device failure.
#include "runtime/presentation/win32/D3D11FramePresenterWin32.h"

namespace concord::presentation::win32 {
struct D3D11FramePresenterWin32::Impl {
    D3D11FrameReport report;
};

std::unique_ptr<D3D11FramePresenterWin32> D3D11FramePresenterWin32::create(HWND,
    FrameBackendOptions, FramePresentStatistics&, D3D11FrameProbeWin32*) noexcept {
    return nullptr;
}
D3D11FramePresenterWin32::D3D11FramePresenterWin32(FramePresentStatistics& statistics,
    std::unique_ptr<Impl> impl) noexcept
    : FramePresenter(statistics), impl_(std::move(impl)) {}
D3D11FramePresenterWin32::~D3D11FramePresenterWin32() = default;
bool D3D11FramePresenterWin32::active() const noexcept { return false; }
bool D3D11FramePresenterWin32::presentMenu(const concord::ui::MenuDrawFrame&, std::uint64_t) noexcept { return false; }
bool D3D11FramePresenterWin32::presentMap(const concord::render::MapDrawFrame&, std::uint64_t) noexcept { return false; }
bool D3D11FramePresenterWin32::tryRecoverDevice() noexcept { return false; }
bool D3D11FramePresenterWin32::resetResources() noexcept { return false; }
void D3D11FramePresenterWin32::fallbackToSoftware(const char*, long) noexcept {}
bool D3D11FramePresenterWin32::composeDeviceOverlay(const concord::ui::win32::MainBackBufferWin32&,
    concord::ui::win32::MainBackBufferWin32&, RuntimeInputPixelRect, DrawWindowOverlay, void*) noexcept { return false; }
void D3D11FramePresenterWin32::recordCpuWork(double, double) noexcept {}
const D3D11FrameReport& D3D11FramePresenterWin32::report() const noexcept { return impl_->report; }
const D3D11FrameTiming* D3D11FramePresenterWin32::timings() const noexcept { return nullptr; }
std::size_t D3D11FramePresenterWin32::timingCount() const noexcept { return 0; }
void D3D11FramePresenterWin32::printReport() noexcept {}
void D3D11FramePresenterWin32::enableTimingOutput() noexcept {}
bool D3D11FramePresenterWin32::onOwningThread() const noexcept { return true; }
bool D3D11FramePresenterWin32::submitCompleteFrame(const SoftwareFrameView&) noexcept { return false; }
} // namespace concord::presentation::win32
