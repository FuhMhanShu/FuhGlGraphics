#pragma once

// Shared capture policy for both WebGL example pages. Rendering is normally
// unlimited. The browser smoke opts in to a fixed, fully rendered frame so
// SwiftShader is not continuously submitting work while Chromium captures it.
namespace fuhglgraphics::examples {

class WebCapture {
public:
    static constexpr int frameNumber = 25;

    explicit WebCapture(bool enabled = false) : enabled_(enabled) {}

    bool shouldRender(int completedFrames) const {
        return !enabled_ || completedFrames < frameNumber;
    }

    bool isCaptureFrame(int completedFrames) const {
        return enabled_ && completedFrames == frameNumber;
    }

private:
    bool enabled_;
};

} // namespace fuhglgraphics::examples
