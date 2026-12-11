// Sphorex Viewer — where the opaque part of the 3D view is drawn, smoothed,
// before it gets to the window.
#pragma once

namespace sphorex::viewer {

/// A buffer as large as the window with several samples per pixel, which
/// smooth the edges of what is drawn. The window itself has only one: the
/// clouds are blended over it in many layers, each of which would cost as many
/// times more.
/// Must be created after InitWindow() and destroyed before CloseWindow().
class SmoothTarget {
public:
    SmoothTarget() = default;
    ~SmoothTarget() { release(); }
    SmoothTarget(const SmoothTarget&) = delete;
    SmoothTarget& operator=(const SmoothTarget&) = delete;

    /// What is drawn from now on goes here. To be called before the background
    /// is cleared.
    void begin();
    /// Puts it in the window, where the drawing goes on. The depths are not
    /// copied, which would take longer than to draw them again: the window's
    /// are left clear.
    void show();

private:
    /// Makes it as large as the window.
    void fit_window();
    void release();

    static constexpr int kSamples = 4;
    unsigned int framebuffer_ = 0;
    unsigned int color_ = 0;
    unsigned int depth_ = 0;
    bool usable_ = false;  ///< else all is drawn on the window
    int width_ = 0, height_ = 0;
};

}  // namespace sphorex::viewer
